// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "platform/win32/a11y_win32.h"

#include <commctrl.h>
#include <oleauto.h>
#include <uiautomationcoreapi.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wenyi::win32 {
namespace {

constexpr UINT_PTR kBridgeSubclassId = 0x57594131;  // 'WYA1'
constexpr int kRuntimeIdLength = 2;

BSTR Utf8ToBstr(std::string_view text) {
  if (text.empty()) {
    return SysAllocStringLen(nullptr, 0);
  }
  const int size = static_cast<int>(text.size() > 0x7fffffffu ? 0x7fffffffu : text.size());
  int wide_length =
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
  UINT code_page_flags = MB_ERR_INVALID_CHARS;
  if (wide_length <= 0) {
    code_page_flags = 0;
    wide_length = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
  }
  if (wide_length <= 0) {
    return SysAllocStringLen(nullptr, 0);
  }
  BSTR result = SysAllocStringLen(nullptr, static_cast<UINT>(wide_length));
  if (result == nullptr) {
    return nullptr;
  }
  MultiByteToWideChar(CP_UTF8, code_page_flags, text.data(), size, result, wide_length);
  return result;
}

bool SetBstrVariant(VARIANT* value, std::string_view text) {
  BSTR converted = Utf8ToBstr(text);
  if (converted == nullptr) {
    return false;
  }
  VariantInit(value);
  V_VT(value) = VT_BSTR;
  V_BSTR(value) = converted;
  return true;
}

HRESULT RectToVariant(const wy_rect& rect, VARIANT* value) {
  SAFEARRAY* array = SafeArrayCreateVector(VT_R8, 0, 4);
  if (array == nullptr) {
    return E_OUTOFMEMORY;
  }
  double* data = nullptr;
  if (FAILED(SafeArrayAccessData(array, reinterpret_cast<void**>(&data))) || data == nullptr) {
    SafeArrayDestroy(array);
    return E_FAIL;
  }
  data[0] = rect.x;
  data[1] = rect.y;
  data[2] = rect.w;
  data[3] = rect.h;
  SafeArrayUnaccessData(array);
  VariantInit(value);
  V_VT(value) = VT_R8 | VT_ARRAY;
  V_ARRAY(value) = array;
  return S_OK;
}

SAFEARRAY* CreateRuntimeId(wy_node node) {
  SAFEARRAY* array = SafeArrayCreateVector(VT_I4, 0, kRuntimeIdLength);
  if (array == nullptr) {
    return nullptr;
  }
  int* data = nullptr;
  if (FAILED(SafeArrayAccessData(array, reinterpret_cast<void**>(&data))) || data == nullptr) {
    SafeArrayDestroy(array);
    return nullptr;
  }
  data[0] = UiaAppendRuntimeId;
  data[1] = static_cast<int>(node & 0x7fffffffu);
  SafeArrayUnaccessData(array);
  return array;
}

double ClampToRange(double value, double minimum, double maximum) {
  if (maximum < minimum) {
    return value;
  }
  if (value < minimum) {
    return minimum;
  }
  if (value > maximum) {
    return maximum;
  }
  return value;
}

struct PendingAction {
  wy_node node = 0;
  int32_t action = WY_A11Y_ACTION_ACTIVATE;
  float value = 0.0f;
};

class Provider;

}  // namespace

// Bridge state owned by the caller handle, the window subclass and every live
// provider. COM threads only touch the mutex-protected snapshot and queue; the
// wy_context pointer is read exclusively on the UI thread.
struct A11yBridge {
  std::atomic<ULONG> references{1};
  HWND hwnd = nullptr;
  wy_context* ctx = nullptr;
  DWORD ui_thread = 0;
  bool subclassed = false;
  bool com_initialized = false;
  std::atomic<bool> subclass_reference{false};

  mutable std::mutex mutex;
  std::shared_ptr<const A11ySnapshot> snapshot;
  std::deque<PendingAction> pending;
  std::unordered_map<wy_node, Provider*> providers;
  IRawElementProviderSimple* host_provider = nullptr;
  wy_node last_focused = 0;

  void AddRef() { references.fetch_add(1, std::memory_order_relaxed); }
  void Release();
  void Detach();
  void ReleaseSubclassReference();

  bool SnapshotCopy(std::shared_ptr<const A11ySnapshot>* out) const;
  bool Enqueue(const PendingAction& action);
  bool Sync();
  void Drain();
  void RaiseFocusEvent(wy_node node);
  Provider* NewProvider(wy_node node);
};

namespace {

class Provider final : public IRawElementProviderSimple,
                       public IRawElementProviderFragment,
                       public IRawElementProviderFragmentRoot,
                       public IInvokeProvider,
                       public IToggleProvider,
                       public IRangeValueProvider {
 public:
  Provider(A11yBridge* bridge, wy_node node);
  Provider(const Provider&) = delete;
  Provider& operator=(const Provider&) = delete;
  ~Provider();

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
  ULONG STDMETHODCALLTYPE AddRef() override;
  ULONG STDMETHODCALLTYPE Release() override;

  HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* ret_val) override;
  HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern_id, IUnknown** ret_val) override;
  HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property_id, VARIANT* ret_val) override;
  HRESULT STDMETHODCALLTYPE
  get_HostRawElementProvider(IRawElementProviderSimple** ret_val) override;

  HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction,
                                     IRawElementProviderFragment** ret_val) override;
  HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** ret_val) override;
  HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* ret_val) override;
  HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** ret_val) override;
  HRESULT STDMETHODCALLTYPE SetFocus() override;
  HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** ret_val) override;

  HRESULT STDMETHODCALLTYPE
  ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** ret_val) override;
  HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** ret_val) override;

  HRESULT STDMETHODCALLTYPE Invoke() override;
  HRESULT STDMETHODCALLTYPE Toggle() override;
  HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* ret_val) override;

  HRESULT STDMETHODCALLTYPE SetValue(double value) override;
  HRESULT STDMETHODCALLTYPE get_Value(double* ret_val) override;
  HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* ret_val) override;
  HRESULT STDMETHODCALLTYPE get_Maximum(double* ret_val) override;
  HRESULT STDMETHODCALLTYPE get_Minimum(double* ret_val) override;
  HRESULT STDMETHODCALLTYPE get_LargeChange(double* ret_val) override;
  HRESULT STDMETHODCALLTYPE get_SmallChange(double* ret_val) override;

 private:
  bool LoadSnapshot(std::shared_ptr<const A11ySnapshot>* snapshot,
                    const A11ySnapshotNode** data) const;
  HRESULT EnqueueAction(int32_t action, float value) noexcept;
  IRawElementProviderFragment* CreateFragment(wy_node node) const;

  A11yBridge* bridge_;
  wy_node node_;
  std::atomic<ULONG> references_{1};
};

}  // namespace

void A11yBridge::Release() {
  if (references.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    delete this;
  }
}

void A11yBridge::Detach() {
  IRawElementProviderSimple* host = nullptr;
  std::vector<Provider*> stale;
  {
    std::lock_guard<std::mutex> lock(mutex);
    ctx = nullptr;
    hwnd = nullptr;
    snapshot.reset();
    pending.clear();
    stale.reserve(providers.size());
    for (const auto& entry : providers) {
      stale.push_back(entry.second);
    }
    providers.clear();
    host = host_provider;
    host_provider = nullptr;
  }
  // Provider destruction takes the bridge mutex, so release outside the lock.
  for (Provider* provider : stale) {
    provider->Release();
  }
  if (host != nullptr) {
    host->Release();
  }
  if (com_initialized && GetCurrentThreadId() == ui_thread) {
    CoUninitialize();
    com_initialized = false;
  }
}

void A11yBridge::ReleaseSubclassReference() {
  if (subclass_reference.exchange(false, std::memory_order_acq_rel)) {
    Release();
  }
}

bool A11yBridge::SnapshotCopy(std::shared_ptr<const A11ySnapshot>* out) const {
  std::lock_guard<std::mutex> lock(mutex);
  if (!snapshot) {
    return false;
  }
  *out = snapshot;
  return true;
}

bool A11yBridge::Enqueue(const PendingAction& action) {
  HWND target = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (hwnd == nullptr) {
      return false;
    }
    pending.push_back(action);
    target = hwnd;
  }
  // The UI thread drains the queue; a failed post leaves the action queued for
  // the next bridge message instead of blocking the calling COM thread.
  PostMessageW(target, kA11yActionMessage, 0, 0);
  return true;
}

bool A11yBridge::Sync() {
  wy_context* context = ctx;
  if (context == nullptr || GetCurrentThreadId() != ui_thread) {
    return false;
  }
  HWND window = hwnd;
  POINT origin = {0, 0};
  if (window != nullptr) {
    ClientToScreen(window, &origin);
  }
  const float origin_x = static_cast<float>(origin.x) + A11yContextContentOffsetX(context);
  const float origin_y = static_cast<float>(origin.y) + A11yContextContentOffsetY(context);
  try {
    std::shared_ptr<const A11ySnapshot> next = BuildA11ySnapshot(context, origin_x, origin_y);
    std::lock_guard<std::mutex> lock(mutex);
    snapshot = std::move(next);
  } catch (...) {
    return false;
  }
  const wy_node focused = A11yContextFocused(context);
  if (focused != last_focused) {
    last_focused = focused;
    RaiseFocusEvent(focused);
  }
  return true;
}

void A11yBridge::Drain() {
  wy_context* context = ctx;
  if (context == nullptr || GetCurrentThreadId() != ui_thread) {
    return;
  }
  std::deque<PendingAction> actions;
  {
    std::lock_guard<std::mutex> lock(mutex);
    actions.swap(pending);
  }
  for (const PendingAction& action : actions) {
    // All actions go through the public C API; the bridge never mutates the
    // retained tree directly and never runs widget internals.
    wy_context_a11y_action(context, action.node, action.action, action.value);
  }
}

void A11yBridge::RaiseFocusEvent(wy_node node) {
  if (node == 0 || !UiaClientsAreListening()) {
    return;
  }
  Provider* provider = NewProvider(node);
  if (provider == nullptr) {
    return;
  }
  UiaRaiseAutomationEvent(static_cast<IRawElementProviderSimple*>(provider),
                          UIA_AutomationFocusChangedEventId);
  provider->Release();
}

Provider* A11yBridge::NewProvider(wy_node node) {
  if (!subclass_reference.load(std::memory_order_relaxed)) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(mutex);
  if (hwnd == nullptr) {
    return nullptr;
  }
  const auto found = providers.find(node);
  if (found != providers.end()) {
    found->second->AddRef();
    return found->second;
  }
  Provider* provider = new (std::nothrow) Provider(this, node);
  if (provider != nullptr) {
    // The registry owns one reference so a concurrent Release from a UIA
    // thread cannot destroy the object between lookup and AddRef.
    provider->AddRef();
    providers[node] = provider;
  }
  return provider;
}

namespace {

Provider::Provider(A11yBridge* bridge, wy_node node) : bridge_(bridge), node_(node) {
  bridge_->AddRef();
}

Provider::~Provider() {
  {
    std::lock_guard<std::mutex> lock(bridge_->mutex);
    const auto found = bridge_->providers.find(node_);
    if (found != bridge_->providers.end() && found->second == this) {
      bridge_->providers.erase(found);
    }
  }
  bridge_->Release();
}

HRESULT STDMETHODCALLTYPE Provider::QueryInterface(REFIID riid, void** object) {
  if (object == nullptr) {
    return E_POINTER;
  }
  *object = nullptr;
  if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IRawElementProviderSimple)) {
    *object = static_cast<IRawElementProviderSimple*>(this);
  } else if (IsEqualIID(riid, IID_IRawElementProviderFragment)) {
    *object = static_cast<IRawElementProviderFragment*>(this);
  } else if (IsEqualIID(riid, IID_IRawElementProviderFragmentRoot)) {
    *object = static_cast<IRawElementProviderFragmentRoot*>(this);
  } else if (IsEqualIID(riid, IID_IInvokeProvider)) {
    *object = static_cast<IInvokeProvider*>(this);
  } else if (IsEqualIID(riid, IID_IToggleProvider)) {
    *object = static_cast<IToggleProvider*>(this);
  } else if (IsEqualIID(riid, IID_IRangeValueProvider)) {
    *object = static_cast<IRangeValueProvider*>(this);
  } else {
    return E_NOINTERFACE;
  }
  AddRef();
  return S_OK;
}

ULONG STDMETHODCALLTYPE Provider::AddRef() {
  return references_.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG STDMETHODCALLTYPE Provider::Release() {
  const ULONG remaining = references_.fetch_sub(1, std::memory_order_acq_rel) - 1;
  if (remaining == 0) {
    delete this;
  }
  return remaining;
}

bool Provider::LoadSnapshot(std::shared_ptr<const A11ySnapshot>* snapshot,
                            const A11ySnapshotNode** data) const {
  if (!bridge_->SnapshotCopy(snapshot)) {
    return false;
  }
  *data = FindA11ySnapshotNode(**snapshot, node_);
  return *data != nullptr;
}

HRESULT Provider::EnqueueAction(int32_t action, float value) noexcept {
  try {
    PendingAction pending;
    pending.node = node_;
    pending.action = action;
    pending.value = value;
    if (!bridge_->Enqueue(pending)) {
      return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
    }
    return S_OK;
  } catch (...) {
    return E_OUTOFMEMORY;
  }
}

IRawElementProviderFragment* Provider::CreateFragment(wy_node node) const {
  Provider* provider = bridge_->NewProvider(node);
  return provider == nullptr ? nullptr : static_cast<IRawElementProviderFragment*>(provider);
}

HRESULT STDMETHODCALLTYPE Provider::get_ProviderOptions(ProviderOptions* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider);
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::GetPatternProvider(PATTERNID pattern_id, IUnknown** ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = nullptr;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  switch (pattern_id) {
    case UIA_InvokePatternId:
      if (UiaRoleSupportsInvoke(A11yNodeRole(*data))) {
        *ret_val = static_cast<IInvokeProvider*>(this);
        AddRef();
      }
      break;
    case UIA_TogglePatternId:
      if (UiaRoleSupportsToggle(A11yNodeRole(*data))) {
        *ret_val = static_cast<IToggleProvider*>(this);
        AddRef();
      }
      break;
    case UIA_RangeValuePatternId:
      if (UiaRoleSupportsRangeValue(A11yNodeRole(*data))) {
        *ret_val = static_cast<IRangeValueProvider*>(this);
        AddRef();
      }
      break;
    default:
      break;
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::GetPropertyValue(PROPERTYID property_id, VARIANT* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  VariantInit(ret_val);
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  try {
    if (!LoadSnapshot(&snapshot, &data)) {
      return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
    }
    switch (property_id) {
      case UIA_ControlTypePropertyId:
        V_VT(ret_val) = VT_I4;
        V_I4(ret_val) = UiaControlTypeForRole(A11yNodeRole(*data), A11yNodeKind(*data));
        return S_OK;
      case UIA_NamePropertyId:
        return SetBstrVariant(ret_val, A11yNodeName(*data)) ? S_OK : E_OUTOFMEMORY;
      case UIA_HelpTextPropertyId:
        return SetBstrVariant(ret_val, A11yNodeDescription(*data)) ? S_OK : E_OUTOFMEMORY;
      case UIA_AutomationIdPropertyId: {
        char buffer[32] = {};
        std::snprintf(buffer, sizeof(buffer), "%llu", static_cast<unsigned long long>(node_));
        return SetBstrVariant(ret_val, buffer) ? S_OK : E_OUTOFMEMORY;
      }
      case UIA_ClassNamePropertyId:
        return SetBstrVariant(ret_val, "wenyi") ? S_OK : E_OUTOFMEMORY;
      case UIA_ProviderDescriptionPropertyId:
        return SetBstrVariant(ret_val, "wenyi UIA bridge") ? S_OK : E_OUTOFMEMORY;
      case UIA_BoundingRectanglePropertyId:
        return RectToVariant(A11yNodeBounds(*data), ret_val);
      case UIA_IsEnabledPropertyId:
        V_VT(ret_val) = VT_BOOL;
        V_BOOL(ret_val) = A11yNodeEnabled(*data) ? VARIANT_TRUE : VARIANT_FALSE;
        return S_OK;
      case UIA_HasKeyboardFocusPropertyId:
        V_VT(ret_val) = VT_BOOL;
        V_BOOL(ret_val) = A11yNodeFocused(*data) ? VARIANT_TRUE : VARIANT_FALSE;
        return S_OK;
      case UIA_IsKeyboardFocusablePropertyId:
        V_VT(ret_val) = VT_BOOL;
        V_BOOL(ret_val) = A11yNodeFocusable(*data) ? VARIANT_TRUE : VARIANT_FALSE;
        return S_OK;
      case UIA_IsOffscreenPropertyId:
        V_VT(ret_val) = VT_BOOL;
        V_BOOL(ret_val) = A11yNodeVisible(*data) ? VARIANT_FALSE : VARIANT_TRUE;
        return S_OK;
      case UIA_IsControlElementPropertyId:
      case UIA_IsContentElementPropertyId:
        V_VT(ret_val) = VT_BOOL;
        V_BOOL(ret_val) = VARIANT_TRUE;
        return S_OK;
      case UIA_ToggleToggleStatePropertyId:
        if (UiaRoleSupportsToggle(A11yNodeRole(*data))) {
          V_VT(ret_val) = VT_I4;
          V_I4(ret_val) = UiaToggleStateForFlags(A11yNodeFlags(*data));
        }
        return S_OK;
      case UIA_RangeValueValuePropertyId:
        if (UiaRoleSupportsRangeValue(A11yNodeRole(*data))) {
          V_VT(ret_val) = VT_R8;
          V_R8(ret_val) = A11yNodeValue(*data);
        }
        return S_OK;
      case UIA_RangeValueMinimumPropertyId:
        if (UiaRoleSupportsRangeValue(A11yNodeRole(*data))) {
          V_VT(ret_val) = VT_R8;
          V_R8(ret_val) = A11yNodeMinimum(*data);
        }
        return S_OK;
      case UIA_RangeValueMaximumPropertyId:
        if (UiaRoleSupportsRangeValue(A11yNodeRole(*data))) {
          V_VT(ret_val) = VT_R8;
          V_R8(ret_val) = A11yNodeMaximum(*data);
        }
        return S_OK;
      case UIA_ValueIsReadOnlyPropertyId:
        if (UiaRoleSupportsRangeValue(A11yNodeRole(*data))) {
          V_VT(ret_val) = VT_BOOL;
          V_BOOL(ret_val) =
              A11yNodeRole(*data) == WY_A11Y_ROLE_PROGRESS ? VARIANT_TRUE : VARIANT_FALSE;
        }
        return S_OK;
      case UIA_IsInvokePatternAvailablePropertyId:
        V_VT(ret_val) = VT_BOOL;
        V_BOOL(ret_val) = UiaRoleSupportsInvoke(A11yNodeRole(*data)) ? VARIANT_TRUE : VARIANT_FALSE;
        return S_OK;
      default:
        return S_OK;
    }
  } catch (...) {
    VariantClear(ret_val);
    return E_OUTOFMEMORY;
  }
}

HRESULT STDMETHODCALLTYPE
Provider::get_HostRawElementProvider(IRawElementProviderSimple** ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = nullptr;
  std::shared_ptr<const A11ySnapshot> snapshot;
  if (!bridge_->SnapshotCopy(&snapshot) || node_ != A11ySnapshotRoot(*snapshot)) {
    return S_OK;
  }
  std::lock_guard<std::mutex> lock(bridge_->mutex);
  if (bridge_->host_provider != nullptr) {
    *ret_val = bridge_->host_provider;
    (*ret_val)->AddRef();
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::Navigate(NavigateDirection direction,
                                             IRawElementProviderFragment** ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = nullptr;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  wy_node target = 0;
  switch (direction) {
    case NavigateDirection_Parent:
      target = A11yNodeParent(*data);
      break;
    case NavigateDirection_FirstChild:
      if (A11yNodeChildCount(*data) > 0) {
        const A11ySnapshotNode* child = A11yNodeChild(*snapshot, *data, 0);
        if (child != nullptr) {
          target = A11yNodeHandle(*child);
        }
      }
      break;
    case NavigateDirection_LastChild: {
      const size_t child_count = A11yNodeChildCount(*data);
      if (child_count > 0) {
        const A11ySnapshotNode* child = A11yNodeChild(*snapshot, *data, child_count - 1);
        if (child != nullptr) {
          target = A11yNodeHandle(*child);
        }
      }
      break;
    }
    case NavigateDirection_NextSibling:
    case NavigateDirection_PreviousSibling: {
      const A11ySnapshotNode* parent = FindA11ySnapshotNode(*snapshot, A11yNodeParent(*data));
      if (parent == nullptr) {
        break;
      }
      const size_t sibling_count = A11yNodeChildCount(*parent);
      for (size_t index = 0; index < sibling_count; ++index) {
        const A11ySnapshotNode* sibling = A11yNodeChild(*snapshot, *parent, index);
        if (sibling == nullptr || A11yNodeHandle(*sibling) != node_) {
          continue;
        }
        size_t neighbor = sibling_count;
        if (direction == NavigateDirection_NextSibling && index + 1 < sibling_count) {
          neighbor = index + 1;
        } else if (direction == NavigateDirection_PreviousSibling && index > 0) {
          neighbor = index - 1;
        }
        if (neighbor < sibling_count) {
          const A11ySnapshotNode* adjacent = A11yNodeChild(*snapshot, *parent, neighbor);
          if (adjacent != nullptr) {
            target = A11yNodeHandle(*adjacent);
          }
        }
        break;
      }
      break;
    }
  }
  if (target != 0) {
    *ret_val = CreateFragment(target);
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::GetRuntimeId(SAFEARRAY** ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = CreateRuntimeId(node_);
  return *ret_val == nullptr ? E_OUTOFMEMORY : S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::get_BoundingRectangle(UiaRect* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = UiaRect{0.0, 0.0, 0.0, 0.0};
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  const wy_rect bounds = A11yNodeBounds(*data);
  ret_val->left = bounds.x;
  ret_val->top = bounds.y;
  ret_val->width = bounds.w;
  ret_val->height = bounds.h;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::GetEmbeddedFragmentRoots(SAFEARRAY** ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = nullptr;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::SetFocus() { return EnqueueAction(WY_A11Y_ACTION_FOCUS, 0.0f); }

HRESULT STDMETHODCALLTYPE Provider::get_FragmentRoot(IRawElementProviderFragmentRoot** ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = nullptr;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  if (node_ == A11ySnapshotRoot(*snapshot)) {
    *ret_val = static_cast<IRawElementProviderFragmentRoot*>(this);
    AddRef();
    return S_OK;
  }
  Provider* root = bridge_->NewProvider(A11ySnapshotRoot(*snapshot));
  if (root == nullptr) {
    return E_OUTOFMEMORY;
  }
  *ret_val = static_cast<IRawElementProviderFragmentRoot*>(root);
  return S_OK;
}

HRESULT STDMETHODCALLTYPE
Provider::ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = nullptr;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  wy_node hit = A11ySnapshotRoot(*snapshot);
  double best_area = 0.0;
  const size_t count = A11ySnapshotSize(*snapshot);
  for (size_t index = 0; index < count; ++index) {
    const A11ySnapshotNode* candidate = A11ySnapshotAt(*snapshot, index);
    if (candidate == nullptr || !A11yNodeVisible(*candidate)) {
      continue;
    }
    const wy_rect bounds = A11yNodeBounds(*candidate);
    if (x < bounds.x || y < bounds.y || x >= bounds.x + bounds.w || y >= bounds.y + bounds.h) {
      continue;
    }
    const double area = static_cast<double>(bounds.w) * static_cast<double>(bounds.h);
    if (hit == A11ySnapshotRoot(*snapshot) || area <= best_area) {
      hit = A11yNodeHandle(*candidate);
      best_area = area;
    }
  }
  *ret_val = CreateFragment(hit);
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::GetFocus(IRawElementProviderFragment** ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = nullptr;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  wy_node target = A11ySnapshotRoot(*snapshot);
  const size_t count = A11ySnapshotSize(*snapshot);
  for (size_t index = 0; index < count; ++index) {
    const A11ySnapshotNode* candidate = A11ySnapshotAt(*snapshot, index);
    if (candidate != nullptr && A11yNodeFocused(*candidate)) {
      target = A11yNodeHandle(*candidate);
      break;
    }
  }
  *ret_val = CreateFragment(target);
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::Invoke() {
  return EnqueueAction(WY_A11Y_ACTION_ACTIVATE, 0.0f);
}

HRESULT STDMETHODCALLTYPE Provider::Toggle() {
  return EnqueueAction(WY_A11Y_ACTION_ACTIVATE, 0.0f);
}

HRESULT STDMETHODCALLTYPE Provider::get_ToggleState(ToggleState* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = ToggleState_Off;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  *ret_val = static_cast<ToggleState>(UiaToggleStateForFlags(A11yNodeFlags(*data)));
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::SetValue(double value) {
  if (!std::isfinite(value)) {
    return E_INVALIDARG;
  }
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  if (A11yNodeRole(*data) == WY_A11Y_ROLE_PROGRESS) {
    return static_cast<HRESULT>(UIA_E_INVALIDOPERATION);
  }
  const double clamped = ClampToRange(value, A11yNodeMinimum(*data), A11yNodeMaximum(*data));
  return EnqueueAction(WY_A11Y_ACTION_SET_VALUE, static_cast<float>(clamped));
}

HRESULT STDMETHODCALLTYPE Provider::get_Value(double* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = 0.0;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  *ret_val = A11yNodeValue(*data);
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::get_IsReadOnly(BOOL* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  *ret_val = A11yNodeRole(*data) == WY_A11Y_ROLE_PROGRESS ? TRUE : FALSE;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::get_Maximum(double* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  *ret_val = A11yNodeMaximum(*data);
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::get_Minimum(double* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  *ret_val = A11yNodeMinimum(*data);
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::get_LargeChange(double* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = 0.0;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  if (A11yNodeMaximum(*data) > A11yNodeMinimum(*data)) {
    *ret_val = static_cast<double>(A11yNodeMaximum(*data) - A11yNodeMinimum(*data)) / 10.0;
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE Provider::get_SmallChange(double* ret_val) {
  if (ret_val == nullptr) {
    return E_POINTER;
  }
  *ret_val = 0.0;
  std::shared_ptr<const A11ySnapshot> snapshot;
  const A11ySnapshotNode* data = nullptr;
  if (!LoadSnapshot(&snapshot, &data)) {
    return static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  if (A11yNodeMaximum(*data) > A11yNodeMinimum(*data)) {
    *ret_val = static_cast<double>(A11yNodeMaximum(*data) - A11yNodeMinimum(*data)) / 100.0;
  }
  return S_OK;
}

LRESULT CALLBACK BridgeSubclassProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam,
                                    UINT_PTR subclass_id, DWORD_PTR reference) {
  auto* bridge = reinterpret_cast<A11yBridge*>(reference);
  if (message == WM_NCDESTROY) {
    RemoveWindowSubclass(hwnd, BridgeSubclassProc, subclass_id);
    const LRESULT result = DefSubclassProc(hwnd, message, wparam, lparam);
    bridge->subclassed = false;
    bridge->Detach();
    bridge->ReleaseSubclassReference();
    return result;
  }
  LRESULT result = 0;
  if (A11yBridgeHandleMessage(bridge, hwnd, message, wparam, lparam, &result)) {
    return result;
  }
  return DefSubclassProc(hwnd, message, wparam, lparam);
}

}  // namespace

int32_t UiaControlTypeForRole(int32_t role, wy_node_kind kind) {
  switch (role) {
    case WY_A11Y_ROLE_GENERIC:
      return UIA_PaneControlTypeId;
    case WY_A11Y_ROLE_BUTTON:
      return UIA_ButtonControlTypeId;
    case WY_A11Y_ROLE_CHECKBOX:
      return UIA_CheckBoxControlTypeId;
    case WY_A11Y_ROLE_RADIO:
      return UIA_RadioButtonControlTypeId;
    case WY_A11Y_ROLE_SWITCH:
      return UIA_ButtonControlTypeId;
    case WY_A11Y_ROLE_SLIDER:
      return UIA_SliderControlTypeId;
    case WY_A11Y_ROLE_TEXT_INPUT:
      return UIA_EditControlTypeId;
    case WY_A11Y_ROLE_LABEL:
      return UIA_TextControlTypeId;
    case WY_A11Y_ROLE_IMAGE:
      return UIA_ImageControlTypeId;
    case WY_A11Y_ROLE_LIST:
      return UIA_ListControlTypeId;
    case WY_A11Y_ROLE_LIST_ITEM:
      return UIA_ListItemControlTypeId;
    case WY_A11Y_ROLE_DIALOG:
      return UIA_WindowControlTypeId;
    case WY_A11Y_ROLE_PROGRESS:
      return UIA_ProgressBarControlTypeId;
    case 18: /* WY_A11Y_ROLE_MENU (components-tier role) */
      return UIA_MenuControlTypeId;
    case 19: /* WY_A11Y_ROLE_MENU_ITEM (components-tier role) */
      return UIA_MenuItemControlTypeId;
    default:
      break;
  }
  switch (kind) {
    case WY_NODE_TEXT:
      return UIA_TextControlTypeId;
    case WY_NODE_IMAGE:
      return UIA_ImageControlTypeId;
    default:
      return UIA_PaneControlTypeId;
  }
}

bool UiaRoleSupportsInvoke(int32_t role) { return role == WY_A11Y_ROLE_BUTTON || role == 19; }

bool UiaRoleSupportsToggle(int32_t role) {
  return role == WY_A11Y_ROLE_CHECKBOX || role == WY_A11Y_ROLE_RADIO || role == WY_A11Y_ROLE_SWITCH;
}

bool UiaRoleSupportsRangeValue(int32_t role) {
  return role == WY_A11Y_ROLE_SLIDER || role == WY_A11Y_ROLE_PROGRESS;
}

int32_t UiaToggleStateForFlags(uint32_t flags) {
  return (flags & WY_A11Y_CHECKED) != 0 ? static_cast<int32_t>(ToggleState_On)
                                        : static_cast<int32_t>(ToggleState_Off);
}

A11yBridge* A11yBridgeCreate(HWND hwnd, wy_context* ctx) {
  if (hwnd == nullptr || ctx == nullptr) {
    return nullptr;
  }
  A11yBridge* bridge = new (std::nothrow) A11yBridge();
  if (bridge == nullptr) {
    return nullptr;
  }
  bridge->hwnd = hwnd;
  bridge->ctx = ctx;
  bridge->ui_thread = GetCurrentThreadId();
  const HRESULT com_status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  bridge->com_initialized = SUCCEEDED(com_status);
  if (!bridge->Sync()) {
    bridge->Detach();
    bridge->Release();
    return nullptr;
  }
  if (FAILED(UiaHostProviderFromHwnd(hwnd, &bridge->host_provider)) ||
      bridge->host_provider == nullptr) {
    bridge->host_provider = nullptr;
    bridge->Detach();
    bridge->Release();
    return nullptr;
  }
  bridge->AddRef();
  bridge->subclass_reference.store(true, std::memory_order_release);
  if (!SetWindowSubclass(hwnd, BridgeSubclassProc, kBridgeSubclassId,
                         reinterpret_cast<DWORD_PTR>(bridge))) {
    bridge->ReleaseSubclassReference();
    bridge->Detach();
    bridge->Release();
    return nullptr;
  }
  bridge->subclassed = true;
  return bridge;
}

void A11yBridgeDestroy(A11yBridge* bridge) {
  if (bridge == nullptr) {
    return;
  }
  HWND hwnd = nullptr;
  {
    std::lock_guard<std::mutex> lock(bridge->mutex);
    hwnd = bridge->hwnd;
  }
  if (bridge->subclassed && hwnd != nullptr) {
    RemoveWindowSubclass(hwnd, BridgeSubclassProc, kBridgeSubclassId);
    bridge->subclassed = false;
  }
  bridge->Detach();
  bridge->ReleaseSubclassReference();
  bridge->Release();
}

bool A11yBridgeSync(A11yBridge* bridge) {
  if (bridge == nullptr) {
    return false;
  }
  try {
    return bridge->Sync();
  } catch (...) {
    return false;
  }
}

void A11yBridgeDrainActions(A11yBridge* bridge) {
  if (bridge != nullptr) {
    bridge->Drain();
  }
}

bool A11yBridgeHandleMessage(A11yBridge* bridge, HWND hwnd, UINT message, WPARAM wparam,
                             LPARAM lparam, LRESULT* result) {
  if (bridge == nullptr) {
    return false;
  }
  if (message == WM_GETOBJECT && static_cast<LONG>(lparam) == UiaRootObjectId) {
    if (result != nullptr) {
      *result = 0;
    }
    if (!A11yBridgeSync(bridge)) {
      return true;
    }
    std::shared_ptr<const A11ySnapshot> snapshot;
    if (!bridge->SnapshotCopy(&snapshot)) {
      return true;
    }
    Provider* root = bridge->NewProvider(A11ySnapshotRoot(*snapshot));
    if (root == nullptr) {
      return true;
    }
    const LRESULT provider_result = UiaReturnRawElementProvider(
        hwnd, wparam, lparam, static_cast<IRawElementProviderSimple*>(root));
    root->Release();
    if (result != nullptr) {
      *result = provider_result;
    }
    return true;
  }
  if (message == kA11yActionMessage) {
    A11yBridgeSync(bridge);
    bridge->Drain();
    A11yBridgeSync(bridge);
    if (result != nullptr) {
      *result = 0;
    }
    return true;
  }
  if (message == kA11ySyncMessage) {
    A11yBridgeSync(bridge);
    if (result != nullptr) {
      *result = 0;
    }
    return true;
  }
  return false;
}

void A11yBridgeNotifyFocus(A11yBridge* bridge, wy_node node) {
  if (bridge == nullptr || bridge->ctx == nullptr || GetCurrentThreadId() != bridge->ui_thread) {
    return;
  }
  // Sync first so the focused node's bounds/state are current, then raise only
  // when Sync did not already observe the same transition.
  if (!A11yBridgeSync(bridge) || node == 0 || bridge->last_focused == node) {
    return;
  }
  bridge->last_focused = node;
  try {
    bridge->RaiseFocusEvent(node);
  } catch (...) {
  }
}

void A11yBridgeNotifyStructure(A11yBridge* bridge, wy_node node, int structure_change_type) {
  if (bridge == nullptr || bridge->ctx == nullptr || GetCurrentThreadId() != bridge->ui_thread ||
      !UiaClientsAreListening()) {
    return;
  }
  A11yBridgeSync(bridge);
  std::shared_ptr<const A11ySnapshot> snapshot;
  if (!bridge->SnapshotCopy(&snapshot)) {
    return;
  }
  const wy_node target =
      FindA11ySnapshotNode(*snapshot, node) != nullptr ? node : A11ySnapshotRoot(*snapshot);
  Provider* provider = bridge->NewProvider(target);
  if (provider == nullptr) {
    return;
  }
  try {
    UiaRaiseStructureChangedEvent(static_cast<IRawElementProviderSimple*>(provider),
                                  static_cast<StructureChangeType>(structure_change_type), nullptr,
                                  0);
  } catch (...) {
  }
  provider->Release();
}

void A11yBridgeNotifyProperty(A11yBridge* bridge, wy_node node, PROPERTYID property_id,
                              const VARIANT& old_value, const VARIANT& new_value) {
  if (bridge == nullptr || bridge->ctx == nullptr || GetCurrentThreadId() != bridge->ui_thread ||
      !UiaClientsAreListening()) {
    return;
  }
  Provider* provider = bridge->NewProvider(node);
  if (provider == nullptr) {
    return;
  }
  try {
    UiaRaiseAutomationPropertyChangedEvent(static_cast<IRawElementProviderSimple*>(provider),
                                           property_id, old_value, new_value);
  } catch (...) {
  }
  provider->Release();
}

bool A11yBridgeIsAttached(const A11yBridge* bridge) {
  if (bridge == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(bridge->mutex);
  return bridge->hwnd != nullptr;
}

}  // namespace wenyi::win32
