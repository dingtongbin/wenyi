// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <oleauto.h>
#include <uiautomationclient.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>
#include <thread>

#include "wenyi/wenyi.h"

namespace {

struct ActionState {
  wy_context* ctx = nullptr;
  wy_node button = 0;
  wy_node checkbox = 0;
  int button_actions = 0;
  int checkbox_actions = 0;
  bool checked = false;
};

ActionState g_state;

int OnA11yAction(void* user, const wy_event* event) {
  auto* state = static_cast<ActionState*>(user);
  if (state == nullptr || event == nullptr || event->type != WY_EVENT_A11Y_ACTION) {
    return 0;
  }
  if (event->a11y_action != WY_A11Y_ACTION_ACTIVATE) {
    return 0;
  }
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  if (event->target == state->button) {
    info.role = WY_A11Y_ROLE_BUTTON;
    info.flags = WY_A11Y_FOCUSABLE;
    info.name = "Invoked Target";
    ++state->button_actions;
    wy_node_set_a11y(state->ctx, state->button, &info);
    return 1;
  }
  if (event->target == state->checkbox) {
    state->checked = !state->checked;
    info.role = WY_A11Y_ROLE_CHECKBOX;
    info.flags =
        WY_A11Y_FOCUSABLE | (state->checked ? static_cast<uint32_t>(WY_A11Y_CHECKED) : uint32_t{0});
    info.name = "Toggle Target";
    ++state->checkbox_actions;
    wy_node_set_a11y(state->ctx, state->checkbox, &info);
    return 1;
  }
  return 0;
}

wy_node CreateTarget(wy_context* ctx, wy_node parent, float y, int32_t role, const char* name,
                     uint32_t flags) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 20.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 180.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 36.0f;
  const wy_node node = wy_box_create(ctx, parent, &style);
  if (node == 0) {
    return 0;
  }
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  info.role = role;
  info.flags = flags;
  info.name = name;
  if (wy_node_set_a11y(ctx, node, &info) != WY_OK) {
    return 0;
  }
  if (wy_node_on_event(ctx, node, WY_EVENT_MASK(WY_EVENT_A11Y_ACTION), OnA11yAction, &g_state) !=
      WY_OK) {
    return 0;
  }
  return node;
}

struct Request {
  int phase = 1;
  std::atomic<bool> done{false};
  HRESULT result = E_FAIL;
  bool uia_unavailable = false;
  std::wstring window_name;
  std::wstring button_name;
  std::wstring checkbox_name;
  bool button_focused = false;
  bool checkbox_focused = false;
  bool checkbox_checked = false;
  double root_width_before = 0.0;
  double root_width_after = 0.0;
};

std::wstring TakeBstr(BSTR value) {
  if (value == nullptr) {
    return std::wstring();
  }
  std::wstring result(value, SysStringLen(value));
  SysFreeString(value);
  return result;
}

IUIAutomationElement* FindByName(IUIAutomation* automation, IUIAutomationElement* root,
                                 const wchar_t* name) {
  VARIANT value;
  VariantInit(&value);
  V_VT(&value) = VT_BSTR;
  V_BSTR(&value) = SysAllocString(name);
  IUIAutomationCondition* condition = nullptr;
  HRESULT result = automation->CreatePropertyCondition(UIA_NamePropertyId, value, &condition);
  VariantClear(&value);
  if (FAILED(result) || condition == nullptr) {
    return nullptr;
  }
  IUIAutomationElement* found = nullptr;
  result = root->FindFirst(TreeScope_Subtree, condition, &found);
  condition->Release();
  return SUCCEEDED(result) ? found : nullptr;
}

IUIAutomationElement* FindProcessWindow(IUIAutomation* automation, IUIAutomationElement* root) {
  VARIANT value;
  VariantInit(&value);
  V_VT(&value) = VT_I4;
  V_I4(&value) = static_cast<int>(GetCurrentProcessId());
  IUIAutomationCondition* condition = nullptr;
  HRESULT result = automation->CreatePropertyCondition(UIA_ProcessIdPropertyId, value, &condition);
  VariantClear(&value);
  if (FAILED(result) || condition == nullptr) {
    return nullptr;
  }
  IUIAutomationElement* found = nullptr;
  result = root->FindFirst(TreeScope_Children, condition, &found);
  condition->Release();
  return SUCCEEDED(result) ? found : nullptr;
}

bool WaitForFocused(IUIAutomationElement* element, bool expected, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    BOOL focused = FALSE;
    if (SUCCEEDED(element->get_CurrentHasKeyboardFocus(&focused)) &&
        (focused != FALSE) == expected) {
      return true;
    }
    Sleep(10);
  }
  return false;
}

bool WaitForName(IUIAutomationElement* element, const wchar_t* name, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    BSTR current = nullptr;
    if (SUCCEEDED(element->get_CurrentName(&current))) {
      const std::wstring value = TakeBstr(current);
      if (value == name) {
        return true;
      }
    }
    Sleep(10);
  }
  return false;
}

bool WaitForToggle(IUIAutomationTogglePattern* toggle, ToggleState expected, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    ToggleState state = ToggleState_Off;
    if (SUCCEEDED(toggle->get_CurrentToggleState(&state)) && state == expected) {
      return true;
    }
    Sleep(10);
  }
  return false;
}

void RunClient(Request* request) {
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (FAILED(com)) {
    request->done.store(true, std::memory_order_release);
    return;
  }
  IUIAutomation* automation = nullptr;
  IUIAutomationElement* desktop = nullptr;
  IUIAutomationElement* window = nullptr;
  IUIAutomationElement* root_element = nullptr;
  IUIAutomationElement* button = nullptr;
  IUIAutomationElement* checkbox = nullptr;
  IUIAutomationInvokePattern* invoke = nullptr;
  IUIAutomationTogglePattern* toggle = nullptr;

  request->result = CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                     IID_IUIAutomation, reinterpret_cast<void**>(&automation));
  if (FAILED(request->result) || automation == nullptr) {
    request->uia_unavailable = true;
    goto cleanup;
  }
  request->result = automation->GetRootElement(&desktop);
  if (FAILED(request->result) || desktop == nullptr) {
    request->uia_unavailable = true;
    goto cleanup;
  }

  // The client finds the app window from the desktop root by process identity;
  // it never receives an HWND from the application.
  for (int attempt = 0; attempt < 100 && window == nullptr; ++attempt) {
    window = FindProcessWindow(automation, desktop);
    if (window == nullptr) {
      Sleep(20);
    }
  }
  if (window == nullptr) {
    request->result = E_FAIL;
    goto cleanup;
  }
  {
    BSTR name = nullptr;
    if (SUCCEEDED(window->get_CurrentName(&name))) {
      request->window_name = TakeBstr(name);
    }
    CONTROLTYPEID type = 0;
    if (SUCCEEDED(window->get_CurrentControlType(&type))) {
      if (type != UIA_WindowControlTypeId) {
        request->result = E_FAIL;
        goto cleanup;
      }
    }
  }

  root_element = FindByName(automation, window, L"UIA Gate Root");
  button = FindByName(automation, window, L"Invoke Target");
  if (button == nullptr) {
    button = FindByName(automation, window, L"Invoked Target");
  }
  checkbox = FindByName(automation, window, L"Toggle Target");
  if (root_element == nullptr || button == nullptr || checkbox == nullptr) {
    request->result = E_FAIL;
    goto cleanup;
  }

  {
    BSTR name = nullptr;
    if (SUCCEEDED(button->get_CurrentName(&name))) {
      request->button_name = TakeBstr(name);
    }
    name = nullptr;
    if (SUCCEEDED(checkbox->get_CurrentName(&name))) {
      request->checkbox_name = TakeBstr(name);
    }
    CONTROLTYPEID type = 0;
    if (SUCCEEDED(button->get_CurrentControlType(&type)) && type != UIA_ButtonControlTypeId) {
      request->result = E_FAIL;
      goto cleanup;
    }
    if (SUCCEEDED(checkbox->get_CurrentControlType(&type)) && type != UIA_CheckBoxControlTypeId) {
      request->result = E_FAIL;
      goto cleanup;
    }
    BOOL focused = FALSE;
    if (SUCCEEDED(button->get_CurrentHasKeyboardFocus(&focused))) {
      request->button_focused = focused != FALSE;
    }
    RECT bounds = {};
    if (SUCCEEDED(root_element->get_CurrentBoundingRectangle(&bounds))) {
      request->root_width_before = static_cast<double>(bounds.right - bounds.left);
    }
  }

  if (request->phase == 1) {
    request->result = checkbox->SetFocus();
    if (FAILED(request->result) || !WaitForFocused(checkbox, true, 3000)) {
      request->result = E_FAIL;
      goto cleanup;
    }
    request->checkbox_focused = true;

    request->result = checkbox->GetCurrentPatternAs(
        UIA_TogglePatternId, IID_IUIAutomationTogglePattern, reinterpret_cast<void**>(&toggle));
    if (FAILED(request->result) || toggle == nullptr) {
      goto cleanup;
    }
    ToggleState initial = ToggleState_Off;
    if (FAILED(toggle->get_CurrentToggleState(&initial)) || initial != ToggleState_Off) {
      request->result = E_FAIL;
      goto cleanup;
    }
    request->result = toggle->Toggle();
    if (FAILED(request->result) || !WaitForToggle(toggle, ToggleState_On, 3000)) {
      request->result = E_FAIL;
      goto cleanup;
    }
    request->checkbox_checked = true;

    request->result = button->GetCurrentPatternAs(
        UIA_InvokePatternId, IID_IUIAutomationInvokePattern, reinterpret_cast<void**>(&invoke));
    if (FAILED(request->result) || invoke == nullptr) {
      goto cleanup;
    }
    request->result = invoke->Invoke();
    if (FAILED(request->result) || !WaitForName(button, L"Invoked Target", 3000)) {
      request->result = E_FAIL;
      goto cleanup;
    }
  } else {
    RECT bounds = {};
    request->result = root_element->get_CurrentBoundingRectangle(&bounds);
    if (FAILED(request->result)) {
      goto cleanup;
    }
    request->root_width_after = static_cast<double>(bounds.right - bounds.left);
  }
  request->result = S_OK;

cleanup:
  if (toggle != nullptr) {
    toggle->Release();
  }
  if (invoke != nullptr) {
    invoke->Release();
  }
  if (checkbox != nullptr) {
    checkbox->Release();
  }
  if (button != nullptr) {
    button->Release();
  }
  if (root_element != nullptr) {
    root_element->Release();
  }
  if (window != nullptr) {
    window->Release();
  }
  if (desktop != nullptr) {
    desktop->Release();
  }
  if (automation != nullptr) {
    automation->Release();
  }
  CoUninitialize();
  request->done.store(true, std::memory_order_release);
}

bool PumpUntil(wy_window* window, wy_context* ctx, Request* request, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (!request->done.load(std::memory_order_acquire)) {
    wy_window_pump_events(window, nullptr, nullptr);
    wy_context_commit(ctx, WY_COMMIT_NONE);
    if (std::chrono::steady_clock::now() > deadline) {
      return false;
    }
    Sleep(1);
  }
  wy_window_pump_events(window, nullptr, nullptr);
  return true;
}

void PumpFrames(wy_window* window, wy_context* ctx, int frames) {
  for (int index = 0; index < frames; ++index) {
    wy_window_pump_events(window, nullptr, nullptr);
    wy_context_commit(ctx, WY_COMMIT_NONE);
    Sleep(5);
  }
}

void PrintSkip(const char* reason, wy_context* ctx) {
  std::printf("SKIP: %s", reason);
  if (ctx != nullptr) {
    const char* error = wy_context_last_error(ctx);
    if (error != nullptr && error[0] != '\0') {
      std::printf(" (%s)", error);
    }
  }
  std::printf("\n");
}

}  // namespace

int main() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 480;
  config.height = 320;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.allow_software_fallback = 1;
  config.headless = 0;
  config.platform_id = "sdl3";

  wy_context* ctx = nullptr;
  const wy_status create_status = wy_context_create_ex(&config, &ctx);
  if (create_status != WY_OK || ctx == nullptr) {
    PrintSkip("interactive desktop unavailable", ctx);
    return 77;
  }

  const wy_node root = wy_context_root(ctx);
  wy_a11y_info root_info = {};
  wy_a11y_info_init(&root_info);
  root_info.role = WY_A11Y_ROLE_DIALOG;
  root_info.flags = WY_A11Y_FOCUSABLE;
  root_info.name = "UIA Gate Root";
  wy_node_set_a11y(ctx, root, &root_info);

  g_state.ctx = ctx;
  g_state.button =
      CreateTarget(ctx, root, 20.0f, WY_A11Y_ROLE_BUTTON, "Invoke Target", WY_A11Y_FOCUSABLE);
  g_state.checkbox =
      CreateTarget(ctx, root, 80.0f, WY_A11Y_ROLE_CHECKBOX, "Toggle Target", WY_A11Y_FOCUSABLE);
  if (g_state.button == 0 || g_state.checkbox == 0) {
    std::fprintf(stderr, "failed to create accessibility targets\n");
    wy_context_destroy(ctx);
    return 1;
  }
  wy_node_set_focus(ctx, g_state.button, 1);

  wchar_t title[96] = {};
  std::swprintf(title, 96, L"wenyi UIA framework gate %lu",
                static_cast<unsigned long>(GetCurrentProcessId()));
  char title_utf8[96] = {};
  std::snprintf(title_utf8, sizeof(title_utf8), "wenyi UIA framework gate %lu",
                static_cast<unsigned long>(GetCurrentProcessId()));

  wy_window_desc desc = {};
  wy_window_desc_init(&desc, sizeof(desc));
  desc.title = title_utf8;
  desc.width = 480;
  desc.height = 320;
  desc.resizable = 1;
  desc.high_dpi = 1;
  desc.present_mode = WY_PRESENT_MODE_DEFAULT;
  desc.centered = 1;
  wy_window* window = nullptr;
  const wy_status window_status = wy_window_create(ctx, &desc, &window);
  if (window_status != WY_OK || window == nullptr) {
    PrintSkip("interactive window unavailable", ctx);
    wy_context_destroy(ctx);
    return 77;
  }
  const wy_status a11y_status = wy_window_set_a11y_enabled(window, 1);
  if (a11y_status == WY_ERR_UNSUPPORTED) {
    PrintSkip("native accessibility bridge unavailable", ctx);
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 77;
  }
  if (a11y_status != WY_OK) {
    std::fprintf(stderr, "failed to enable accessibility: %d\n", static_cast<int>(a11y_status));
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  wy_context_commit(ctx, WY_COMMIT_FORCE);
  PumpFrames(window, ctx, 4);

  Request first;
  first.phase = 1;
  std::thread client(RunClient, &first);
  const bool completed = PumpUntil(window, ctx, &first, 15000);
  client.join();
  if (!completed) {
    std::fprintf(stderr, "UIA client did not complete\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  if (first.uia_unavailable) {
    PrintSkip("IUIAutomation unavailable", nullptr);
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 77;
  }
  if (FAILED(first.result)) {
    std::fprintf(stderr, "UIA phase 1 failed: 0x%08lx\n", static_cast<unsigned long>(first.result));
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  if (first.window_name.empty() || first.button_name != L"Invoke Target" ||
      first.checkbox_name != L"Toggle Target" || !first.button_focused || !first.checkbox_focused ||
      !first.checkbox_checked) {
    std::fprintf(stderr,
                 "UIA phase 1 assertions failed: window='%ls' button='%ls' checkbox='%ls' "
                 "button_focus=%d checkbox_focus=%d checked=%d\n",
                 first.window_name.c_str(), first.button_name.c_str(), first.checkbox_name.c_str(),
                 first.button_focused ? 1 : 0, first.checkbox_focused ? 1 : 0,
                 first.checkbox_checked ? 1 : 0);
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  if (first.root_width_before <= 0.0) {
    std::fprintf(stderr, "UIA root bounds were empty\n");
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  // Lifecycle: resize, minimize and restore must keep the same provider valid
  // and update screen-space bounds after the next commit.
  wy_window_resize(window, 600, 400);
  PumpFrames(window, ctx, 4);
  wy_window_minimize(window);
  PumpFrames(window, ctx, 2);
  wy_window_restore(window);
  PumpFrames(window, ctx, 2);
  wy_context_commit(ctx, WY_COMMIT_FORCE);

  Request second;
  second.phase = 2;
  std::thread second_client(RunClient, &second);
  const bool second_completed = PumpUntil(window, ctx, &second, 15000);
  second_client.join();
  if (!second_completed || second.uia_unavailable || FAILED(second.result)) {
    std::fprintf(stderr, "UIA phase 2 failed: completed=%d unavailable=%d hr=0x%08lx\n",
                 second_completed ? 1 : 0, second.uia_unavailable ? 1 : 0,
                 static_cast<unsigned long>(second.result));
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  if (!(second.root_width_after > first.root_width_before)) {
    std::fprintf(stderr, "UIA bounds did not grow after resize: before=%.1f after=%.1f\n",
                 first.root_width_before, second.root_width_after);
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }
  if (g_state.button_actions < 1 || g_state.checkbox_actions < 1 || !g_state.checked) {
    std::fprintf(stderr, "UIA actions did not reach core: button=%d checkbox=%d checked=%d\n",
                 g_state.button_actions, g_state.checkbox_actions, g_state.checked ? 1 : 0);
    wy_window_destroy(window);
    wy_context_destroy(ctx);
    return 1;
  }

  std::printf(
      "windows uia ok: window=\"%ls\" button_actions=%d checkbox_actions=%d "
      "focus=checkbox checked=1 bounds=%.1f->%.1f\n",
      first.window_name.c_str(), g_state.button_actions, g_state.checkbox_actions,
      first.root_width_before, second.root_width_after);

  wy_window_destroy(window);
  wy_context_destroy(ctx);
  return 0;
}
