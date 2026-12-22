// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "platform/win32/a11y_win32.h"
#include "core/internal.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"

#include <commctrl.h>
#include <oleauto.h>
#include <uiautomationcoreapi.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <string>
#include <thread>

namespace {

constexpr wchar_t kWindowClass[] = L"WenyiA11yTestWindow";

wy_context* CreateTestContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  return wy_context_create(&config);
}

wy_node CreatePositionedBox(wy_context* ctx, wy_node parent, float x, float y, float width,
                            float height) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = width;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = height;
  return wy_box_create(ctx, parent, &style);
}

void SetA11y(wy_context* ctx, wy_node node, int32_t role, uint32_t flags, const char* name,
             const char* description = "", float minimum = 0.0f, float maximum = 0.0f,
             float now = 0.0f) {
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  info.role = role;
  info.flags = flags;
  info.name = name;
  info.description = description;
  info.value_min = minimum;
  info.value_max = maximum;
  info.value_now = now;
  WY_TEST_CHECK(wy_node_set_a11y(ctx, node, &info) == WY_OK);
}

bool SameSnapshot(const wenyi::A11ySnapshot& left, const wenyi::A11ySnapshot& right) {
  if (wenyi::A11ySnapshotRoot(left) != wenyi::A11ySnapshotRoot(right) ||
      wenyi::A11ySnapshotSize(left) != wenyi::A11ySnapshotSize(right)) {
    return false;
  }
  for (size_t index = 0; index < wenyi::A11ySnapshotSize(left); ++index) {
    const wenyi::A11ySnapshotNode* a = wenyi::A11ySnapshotAt(left, index);
    const wenyi::A11ySnapshotNode* b = wenyi::A11ySnapshotAt(right, index);
    if (a == nullptr || b == nullptr) {
      return false;
    }
    const wy_rect bounds_a = wenyi::A11yNodeBounds(*a);
    const wy_rect bounds_b = wenyi::A11yNodeBounds(*b);
    if (wenyi::A11yNodeHandle(*a) != wenyi::A11yNodeHandle(*b) ||
        wenyi::A11yNodeParent(*a) != wenyi::A11yNodeParent(*b) ||
        wenyi::A11yNodeKind(*a) != wenyi::A11yNodeKind(*b) ||
        wenyi::A11yNodeRole(*a) != wenyi::A11yNodeRole(*b) ||
        wenyi::A11yNodeFlags(*a) != wenyi::A11yNodeFlags(*b) ||
        wenyi::A11yNodeName(*a) != wenyi::A11yNodeName(*b) ||
        wenyi::A11yNodeDescription(*a) != wenyi::A11yNodeDescription(*b) ||
        wenyi::A11yNodeValue(*a) != wenyi::A11yNodeValue(*b) ||
        wenyi::A11yNodeMinimum(*a) != wenyi::A11yNodeMinimum(*b) ||
        wenyi::A11yNodeMaximum(*a) != wenyi::A11yNodeMaximum(*b) || bounds_a.x != bounds_b.x ||
        bounds_a.y != bounds_b.y || bounds_a.w != bounds_b.w || bounds_a.h != bounds_b.h ||
        wenyi::A11yNodeEnabled(*a) != wenyi::A11yNodeEnabled(*b) ||
        wenyi::A11yNodeFocused(*a) != wenyi::A11yNodeFocused(*b) ||
        wenyi::A11yNodeFocusable(*a) != wenyi::A11yNodeFocusable(*b) ||
        wenyi::A11yNodeVisible(*a) != wenyi::A11yNodeVisible(*b) ||
        wenyi::A11yNodeChildCount(*a) != wenyi::A11yNodeChildCount(*b)) {
      return false;
    }
    for (size_t child = 0; child < wenyi::A11yNodeChildCount(*a); ++child) {
      const wenyi::A11ySnapshotNode* child_a = wenyi::A11yNodeChild(left, *a, child);
      const wenyi::A11ySnapshotNode* child_b = wenyi::A11yNodeChild(right, *b, child);
      if (child_a == nullptr || child_b == nullptr ||
          wenyi::A11yNodeHandle(*child_a) != wenyi::A11yNodeHandle(*child_b)) {
        return false;
      }
    }
  }
  return true;
}

void TestSnapshotAndMapping() {
  wy_context* ctx = CreateTestContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);

  SetA11y(ctx, root, WY_A11Y_ROLE_GENERIC, WY_A11Y_FOCUSABLE, "Root", "Root window");
  const wy_node button = CreatePositionedBox(ctx, root, 10.0f, 20.0f, 80.0f, 30.0f);
  SetA11y(ctx, button, WY_A11Y_ROLE_BUTTON, WY_A11Y_FOCUSABLE, "OK", "Confirms the dialog");

  const wy_node checkbox = CreatePositionedBox(ctx, root, 10.0f, 60.0f, 40.0f, 20.0f);
  SetA11y(ctx, checkbox, WY_A11Y_ROLE_CHECKBOX, WY_A11Y_CHECKED | WY_A11Y_FOCUSABLE, "Enable");

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  const wy_node label = wy_text_create(ctx, root, "Hello", 5, &text_style);
  WY_TEST_CHECK(label != 0);
  SetA11y(ctx, label, WY_A11Y_ROLE_LABEL, 0, nullptr);

  // Decorative nodes stay out of the accessibility tree; a container without
  // metadata is included only because it owns an accessible descendant.
  const wy_node decorative = CreatePositionedBox(ctx, root, 200.0f, 10.0f, 20.0f, 20.0f);
  const wy_node container = CreatePositionedBox(ctx, root, 120.0f, 80.0f, 120.0f, 60.0f);
  const wy_node nested = CreatePositionedBox(ctx, container, 10.0f, 10.0f, 60.0f, 24.0f);
  SetA11y(ctx, nested, WY_A11Y_ROLE_BUTTON, WY_A11Y_FOCUSABLE, "Nested");

  const wy_node hidden = CreatePositionedBox(ctx, root, 0.0f, 150.0f, 20.0f, 20.0f);
  SetA11y(ctx, hidden, WY_A11Y_ROLE_BUTTON, WY_A11Y_HIDDEN, "Hidden");
  const wy_node invisible = CreatePositionedBox(ctx, root, 30.0f, 150.0f, 20.0f, 20.0f);
  SetA11y(ctx, invisible, WY_A11Y_ROLE_BUTTON, 0, "Invisible");
  WY_TEST_CHECK(wy_node_set_visible(ctx, invisible, 0) == WY_OK);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_node_set_focus(ctx, button, 1) == WY_OK);

  const std::shared_ptr<const wenyi::A11ySnapshot> snapshot =
      wenyi::BuildA11ySnapshot(ctx, 5.0f, 7.0f);
  WY_TEST_CHECK(snapshot != nullptr);
  if (snapshot == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK_EQ(wenyi::A11ySnapshotRoot(*snapshot), root);
  WY_TEST_CHECK_EQ(wenyi::A11ySnapshotSize(*snapshot), size_t{6});

  const wenyi::A11ySnapshotNode* node0 = wenyi::A11ySnapshotAt(*snapshot, 0);
  const wenyi::A11ySnapshotNode* node1 = wenyi::A11ySnapshotAt(*snapshot, 1);
  const wenyi::A11ySnapshotNode* node2 = wenyi::A11ySnapshotAt(*snapshot, 2);
  const wenyi::A11ySnapshotNode* node3 = wenyi::A11ySnapshotAt(*snapshot, 3);
  const wenyi::A11ySnapshotNode* node4 = wenyi::A11ySnapshotAt(*snapshot, 4);
  const wenyi::A11ySnapshotNode* node5 = wenyi::A11ySnapshotAt(*snapshot, 5);
  WY_TEST_CHECK(node0 != nullptr && node1 != nullptr && node2 != nullptr);
  WY_TEST_CHECK(node3 != nullptr && node4 != nullptr && node5 != nullptr);
  if (node5 == nullptr) {
    wy_context_destroy(ctx);
    return;
  }

  WY_TEST_CHECK_EQ(wenyi::A11yNodeHandle(*node0), root);
  WY_TEST_CHECK_EQ(wenyi::A11yNodeHandle(*node1), button);
  WY_TEST_CHECK_EQ(wenyi::A11yNodeHandle(*node2), checkbox);
  WY_TEST_CHECK_EQ(wenyi::A11yNodeHandle(*node3), label);
  WY_TEST_CHECK_EQ(wenyi::A11yNodeHandle(*node4), container);
  WY_TEST_CHECK_EQ(wenyi::A11yNodeHandle(*node5), nested);

  const wy_rect button_bounds = wenyi::A11yNodeBounds(*node1);
  WY_TEST_CHECK(std::fabs(button_bounds.x - 15.0f) < 0.001f);
  WY_TEST_CHECK(std::fabs(button_bounds.y - 27.0f) < 0.001f);
  WY_TEST_CHECK(std::fabs(button_bounds.w - 80.0f) < 0.001f);
  WY_TEST_CHECK(std::fabs(button_bounds.h - 30.0f) < 0.001f);
  WY_TEST_CHECK_EQ(wenyi::A11yNodeParent(*node5), container);
  WY_TEST_CHECK(wenyi::A11yNodeFocused(*node1));
  WY_TEST_CHECK(wenyi::A11yNodeFocusable(*node1));
  WY_TEST_CHECK(wenyi::A11yNodeEnabled(*node1));
  WY_TEST_CHECK(wenyi::A11yNodeName(*node3) == "Hello");
  WY_TEST_CHECK(wenyi::A11yNodeName(*node4).empty());
  WY_TEST_CHECK(wenyi::FindA11ySnapshotNode(*snapshot, decorative) == nullptr);
  WY_TEST_CHECK(wenyi::FindA11ySnapshotNode(*snapshot, hidden) == nullptr);
  WY_TEST_CHECK(wenyi::FindA11ySnapshotNode(*snapshot, invisible) == nullptr);

  const std::shared_ptr<const wenyi::A11ySnapshot> again =
      wenyi::BuildA11ySnapshot(ctx, 5.0f, 7.0f);
  WY_TEST_CHECK(again != nullptr && SameSnapshot(*snapshot, *again));

  // Role and pattern mapping is deterministic and independent of the provider.
  WY_TEST_CHECK_EQ(wenyi::win32::UiaControlTypeForRole(WY_A11Y_ROLE_BUTTON, WY_NODE_BOX),
                   static_cast<int32_t>(UIA_ButtonControlTypeId));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaControlTypeForRole(WY_A11Y_ROLE_CHECKBOX, WY_NODE_BOX),
                   static_cast<int32_t>(UIA_CheckBoxControlTypeId));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaControlTypeForRole(WY_A11Y_ROLE_RADIO, WY_NODE_BOX),
                   static_cast<int32_t>(UIA_RadioButtonControlTypeId));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaControlTypeForRole(WY_A11Y_ROLE_SLIDER, WY_NODE_BOX),
                   static_cast<int32_t>(UIA_SliderControlTypeId));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaControlTypeForRole(WY_A11Y_ROLE_TEXT_INPUT, WY_NODE_BOX),
                   static_cast<int32_t>(UIA_EditControlTypeId));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaControlTypeForRole(WY_A11Y_ROLE_PROGRESS, WY_NODE_BOX),
                   static_cast<int32_t>(UIA_ProgressBarControlTypeId));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaControlTypeForRole(WY_A11Y_ROLE_NONE, WY_NODE_TEXT),
                   static_cast<int32_t>(UIA_TextControlTypeId));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaControlTypeForRole(WY_A11Y_ROLE_NONE, WY_NODE_BOX),
                   static_cast<int32_t>(UIA_PaneControlTypeId));
  WY_TEST_CHECK(wenyi::win32::UiaRoleSupportsInvoke(WY_A11Y_ROLE_BUTTON));
  WY_TEST_CHECK(!wenyi::win32::UiaRoleSupportsInvoke(WY_A11Y_ROLE_LABEL));
  WY_TEST_CHECK(wenyi::win32::UiaRoleSupportsToggle(WY_A11Y_ROLE_CHECKBOX));
  WY_TEST_CHECK(wenyi::win32::UiaRoleSupportsRangeValue(WY_A11Y_ROLE_SLIDER));
  WY_TEST_CHECK(!wenyi::win32::UiaRoleSupportsRangeValue(WY_A11Y_ROLE_BUTTON));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaToggleStateForFlags(WY_A11Y_CHECKED),
                   static_cast<int32_t>(ToggleState_On));
  WY_TEST_CHECK_EQ(wenyi::win32::UiaToggleStateForFlags(0), static_cast<int32_t>(ToggleState_Off));

  wy_context_destroy(ctx);
}

struct ActionLog {
  std::atomic<int> count{0};
  std::atomic<int32_t> last_action{-1};
  std::atomic<float> last_value{0.0f};
};

int OnA11yAction(void* user, const wy_event* event) {
  auto* log = static_cast<ActionLog*>(user);
  if (event != nullptr && event->type == WY_EVENT_A11Y_ACTION) {
    log->last_action.store(event->a11y_action, std::memory_order_relaxed);
    log->last_value.store(event->a11y_value, std::memory_order_relaxed);
    log->count.fetch_add(1, std::memory_order_relaxed);
  }
  return 0;
}

bool PumpUntil(HWND hwnd, const std::atomic<bool>& done, std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  MSG message = {};
  while (!done.load(std::memory_order_acquire)) {
    while (PeekMessageW(&message, hwnd, 0, 0, PM_REMOVE)) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    if (std::chrono::steady_clock::now() > deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return true;
}

BSTR NodeIdBstr(wy_node node) {
  wchar_t buffer[32] = {};
  std::swprintf(buffer, 32, L"%llu", static_cast<unsigned long long>(node));
  return SysAllocString(buffer);
}

struct UiAutomationRequest {
  HWND hwnd = nullptr;
  wy_node button = 0;
  wy_node slider = 0;
  std::atomic<bool> done{false};
  HRESULT result = E_FAIL;
  HRESULT invoke_result = E_FAIL;
  HRESULT range_result = E_FAIL;
};

}  // namespace

void RunAutomationWorker(UiAutomationRequest* request) {
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (FAILED(com)) {
    request->done.store(true, std::memory_order_release);
    return;
  }
  IUIAutomation* automation = nullptr;
  IUIAutomationElement* root = nullptr;
  IUIAutomationCondition* button_condition = nullptr;
  IUIAutomationElement* button = nullptr;
  IUIAutomationInvokePattern* invoke = nullptr;
  IUIAutomationCondition* slider_condition = nullptr;
  IUIAutomationElement* slider = nullptr;
  IUIAutomationRangeValuePattern* range = nullptr;

  request->result = CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                     IID_IUIAutomation, reinterpret_cast<void**>(&automation));
  if (SUCCEEDED(request->result) && automation != nullptr) {
    request->result = automation->ElementFromHandle(request->hwnd, &root);
  }
  if (SUCCEEDED(request->result) && automation != nullptr && root != nullptr) {
    VARIANT value;
    VariantInit(&value);
    V_VT(&value) = VT_BSTR;
    V_BSTR(&value) = NodeIdBstr(request->button);
    const HRESULT condition_result =
        automation->CreatePropertyCondition(UIA_AutomationIdPropertyId, value, &button_condition);
    VariantClear(&value);
    if (SUCCEEDED(condition_result)) {
      const HRESULT find_result = root->FindFirst(TreeScope_Subtree, button_condition, &button);
      if (SUCCEEDED(find_result) && button != nullptr) {
        request->invoke_result = button->GetCurrentPatternAs(
            UIA_InvokePatternId, IID_IUIAutomationInvokePattern, reinterpret_cast<void**>(&invoke));
        if (SUCCEEDED(request->invoke_result) && invoke != nullptr) {
          request->invoke_result = invoke->Invoke();
        }
      }
    }
    VariantInit(&value);
    V_VT(&value) = VT_BSTR;
    V_BSTR(&value) = NodeIdBstr(request->slider);
    const HRESULT slider_condition_result =
        automation->CreatePropertyCondition(UIA_AutomationIdPropertyId, value, &slider_condition);
    VariantClear(&value);
    if (SUCCEEDED(slider_condition_result)) {
      const HRESULT find_result = root->FindFirst(TreeScope_Subtree, slider_condition, &slider);
      if (SUCCEEDED(find_result) && slider != nullptr) {
        request->range_result =
            slider->GetCurrentPatternAs(UIA_RangeValuePatternId, IID_IUIAutomationRangeValuePattern,
                                        reinterpret_cast<void**>(&range));
        if (SUCCEEDED(request->range_result) && range != nullptr) {
          request->range_result = range->SetValue(64.0);
        }
      }
    }
  }

  if (range != nullptr) {
    range->Release();
  }
  if (slider != nullptr) {
    slider->Release();
  }
  if (slider_condition != nullptr) {
    slider_condition->Release();
  }
  if (invoke != nullptr) {
    invoke->Release();
  }
  if (button != nullptr) {
    button->Release();
  }
  if (button_condition != nullptr) {
    button_condition->Release();
  }
  if (root != nullptr) {
    root->Release();
  }
  if (automation != nullptr) {
    automation->Release();
  }
  CoUninitialize();
  request->done.store(true, std::memory_order_release);
}

int TestHwndUiaSmoke() {
  WNDCLASSEXW window_class = {};
  window_class.cbSize = sizeof(window_class);
  window_class.lpfnWndProc = DefWindowProcW;
  window_class.hInstance = GetModuleHandleW(nullptr);
  window_class.lpszClassName = kWindowClass;
  RegisterClassExW(&window_class);

  HWND hwnd = CreateWindowExW(0, kWindowClass, L"wenyi a11y smoke", WS_OVERLAPPEDWINDOW, 80, 80,
                              360, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (hwnd == nullptr) {
    std::printf("SKIP: CreateWindowExW failed (%lu)\n", static_cast<unsigned long>(GetLastError()));
    return 77;
  }
  ShowWindow(hwnd, SW_SHOWNA);
  UpdateWindow(hwnd);
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(com)) {
    std::printf("SKIP: CoInitializeEx failed (0x%08lx)\n", static_cast<unsigned long>(com));
    DestroyWindow(hwnd);
    return 77;
  }

  wy_context* ctx = CreateTestContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    CoUninitialize();
    DestroyWindow(hwnd);
    return 1;
  }
  const wy_node root = wy_context_root(ctx);
  SetA11y(ctx, root, WY_A11Y_ROLE_GENERIC, WY_A11Y_FOCUSABLE, "Root Window");
  const wy_node button = CreatePositionedBox(ctx, root, 10.0f, 10.0f, 80.0f, 30.0f);
  SetA11y(ctx, button, WY_A11Y_ROLE_BUTTON, WY_A11Y_FOCUSABLE, "OK");
  const wy_node slider = CreatePositionedBox(ctx, root, 10.0f, 60.0f, 120.0f, 24.0f);
  SetA11y(ctx, slider, WY_A11Y_ROLE_SLIDER, WY_A11Y_FOCUSABLE, "Volume", "", 0.0f, 100.0f, 20.0f);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_node_set_focus(ctx, button, 1) == WY_OK);

  ActionLog button_log;
  ActionLog slider_log;
  WY_TEST_CHECK(wy_node_on_event(ctx, button, WY_EVENT_MASK(WY_EVENT_A11Y_ACTION), OnA11yAction,
                                 &button_log) == WY_OK);
  WY_TEST_CHECK(wy_node_on_event(ctx, slider, WY_EVENT_MASK(WY_EVENT_A11Y_ACTION), OnA11yAction,
                                 &slider_log) == WY_OK);

  wenyi::win32::A11yBridge* bridge = wenyi::win32::A11yBridgeCreate(hwnd, ctx);
  WY_TEST_CHECK(bridge != nullptr);
  if (bridge == nullptr) {
    wy_context_destroy(ctx);
    CoUninitialize();
    DestroyWindow(hwnd);
    return 1;
  }
  WY_TEST_CHECK(wenyi::win32::A11yBridgeIsAttached(bridge));
  WY_TEST_CHECK(wenyi::win32::A11yBridgeSync(bridge));

  const LRESULT get_object =
      SendMessageW(hwnd, WM_GETOBJECT, 0, static_cast<LPARAM>(UiaRootObjectId));
  std::printf("WM_GETOBJECT/UiaRootObjectId -> 0x%llx\n",
              static_cast<unsigned long long>(get_object));

  IRawElementProviderSimple* host = nullptr;
  const HRESULT host_result = UiaHostProviderFromHwnd(hwnd, &host);
  if (SUCCEEDED(host_result) && host != nullptr) {
    host->Release();
  }

  UiAutomationRequest request;
  request.hwnd = hwnd;
  request.button = button;
  request.slider = slider;
  std::thread worker(RunAutomationWorker, &request);
  const bool completed = PumpUntil(hwnd, request.done, std::chrono::seconds(10));
  worker.join();
  if (!completed) {
    std::printf("FAIL: UIA worker did not complete within 10s\n");
    wenyi::win32::A11yBridgeDestroy(bridge);
    wy_context_destroy(ctx);
    CoUninitialize();
    DestroyWindow(hwnd);
    return 1;
  }

  if (FAILED(request.result)) {
    std::printf("SKIP: IUIAutomation client unavailable (0x%08lx)\n",
                static_cast<unsigned long>(request.result));
    wenyi::win32::A11yBridgeDestroy(bridge);
    wy_context_destroy(ctx);
    CoUninitialize();
    DestroyWindow(hwnd);
    return 77;
  }

  WY_TEST_CHECK_EQ(request.result, static_cast<HRESULT>(S_OK));
  WY_TEST_CHECK_EQ(request.invoke_result, static_cast<HRESULT>(S_OK));
  WY_TEST_CHECK_EQ(request.range_result, static_cast<HRESULT>(S_OK));

  // Flush any action messages posted between the worker's last UIA call and the
  // pump loop exit.
  MSG message = {};
  while (PeekMessageW(&message, hwnd, 0, 0, PM_REMOVE)) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  wenyi::win32::A11yBridgeDrainActions(bridge);
  wenyi::win32::A11yBridgeSync(bridge);

  WY_TEST_CHECK(button_log.count.load() >= 1);
  WY_TEST_CHECK_EQ(button_log.last_action.load(), static_cast<int32_t>(WY_A11Y_ACTION_ACTIVATE));
  WY_TEST_CHECK(slider_log.count.load() >= 1);
  WY_TEST_CHECK_EQ(slider_log.last_action.load(), static_cast<int32_t>(WY_A11Y_ACTION_SET_VALUE));
  WY_TEST_CHECK(std::fabs(slider_log.last_value.load() - 64.0f) < 0.001f);

  VARIANT old_value;
  VARIANT new_value;
  VariantInit(&old_value);
  VariantInit(&new_value);
  V_VT(&old_value) = VT_R8;
  V_R8(&old_value) = 20.0;
  V_VT(&new_value) = VT_R8;
  V_R8(&new_value) = 64.0;
  wenyi::win32::A11yBridgeNotifyProperty(bridge, slider, UIA_RangeValueValuePropertyId, old_value,
                                         new_value);
  wenyi::win32::A11yBridgeNotifyStructure(bridge, button, StructureChangeType_ChildrenInvalidated);
  wenyi::win32::A11yBridgeNotifyFocus(bridge, button);
  VariantClear(&old_value);
  VariantClear(&new_value);

  // Destroying the window must detach the subclass without touching the
  // context; the explicit destroy then releases the handle reference.
  DestroyWindow(hwnd);
  WY_TEST_CHECK(!wenyi::win32::A11yBridgeIsAttached(bridge));
  wenyi::win32::A11yBridgeDestroy(bridge);

  wy_context_destroy(ctx);
  CoUninitialize();
  return 0;
}

int main() {
  TestSnapshotAndMapping();
  const int smoke = TestHwndUiaSmoke();
  if (wenyi_test::Failures() != 0) {
    std::printf("%d check(s) failed\n", wenyi_test::Failures());
    return 1;
  }
  return smoke;
}
