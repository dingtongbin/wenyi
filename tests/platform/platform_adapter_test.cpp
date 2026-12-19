// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "adapters/android/android_platform_support.h"
#include "adapters/platform_adapter.h"
#include "adapters/platform_registry.h"
#include "core/internal.h"
#include "platform/system_font.h"
#include "test_harness.h"
#include "wenyi/wenyi.h"

#if defined(WY_HAVE_SDL3)
#include <SDL3/SDL.h>

#include "adapters/sdl3/sdl3_platform_events.h"
#endif
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

class FakePlatformAdapter final : public wenyi::PlatformAdapter {
 public:
  FakePlatformAdapter(std::string id, bool available) : id_(std::move(id)), available_(available) {}

  const char* id() const override { return id_.c_str(); }
  wenyi::PlatformKind kind() const override { return wenyi::PlatformKind::kNone; }
  bool available() const override { return available_; }

  bool initialize() override { return true; }
  void shutdown() override {}

  void* create_window(const wenyi::PlatformWindowDesc& /*desc*/) override { return nullptr; }
  void destroy_window(void* /*window*/) override {}
  void set_window_title(void* /*window*/, const char* /*title*/) override {}
  void show_window(void* /*window*/, bool /*show*/) override {}
  void maximize_window(void* /*window*/) override {}
  void set_fullscreen(void* /*window*/, bool /*fullscreen*/) override {}
  bool window_surface(void* /*window*/, wenyi::PlatformSurface* /*out*/) override { return false; }
  bool window_dpi(void* /*window*/, wenyi::PlatformDpi* /*out*/) override { return false; }
  bool window_minimized(void* /*window*/) override { return false; }
  void minimize_window(void* /*window*/) override {}
  void restore_window(void* /*window*/) override {}
  uint32_t window_count() const override { return 0; }
  void* window_at(uint32_t /*index*/) const override { return nullptr; }
  uint32_t display_count() const override { return 0; }
  bool display_info(uint32_t /*index*/, wenyi::PlatformDisplayInfo* /*out*/) const override {
    return false;
  }
  bool window_display(void* /*window*/, wenyi::PlatformDisplayInfo* /*out*/) const override {
    return false;
  }

  bool poll_event(void* /*window*/, wenyi::PlatformEvent* /*out*/) override { return false; }

  bool start_text_input(void* /*window*/, int32_t /*input_scope*/, bool /*secure*/) override {
    return false;
  }
  void stop_text_input(void* /*window*/) override {}
  bool text_input_active(void* /*window*/) override { return false; }
  bool set_text_input_area(void* /*window*/, const wenyi::PlatformImeRect& /*rect*/,
                           int32_t /*cursor*/) override {
    return false;
  }

 private:
  std::string id_;
  bool available_;
};

std::unique_ptr<wenyi::PlatformAdapter> MakeFakeA() {
  return std::make_unique<FakePlatformAdapter>("fake-a", true);
}

std::unique_ptr<wenyi::PlatformAdapter> MakeFakeB() {
  return std::make_unique<FakePlatformAdapter>("fake-b", true);
}

std::unique_ptr<wenyi::PlatformAdapter> MakeUnavailable() {
  return std::make_unique<FakePlatformAdapter>("unavailable", false);
}

void TestRegistry() {
  {
    wenyi::PlatformAdapterRegistry registry;
    WY_TEST_CHECK(registry.Register("fake", &MakeFakeA));
    WY_TEST_CHECK(registry.Contains("fake"));
    WY_TEST_CHECK(registry.size() == std::size_t{1});
    auto adapter = registry.Create("fake");
    WY_TEST_CHECK(adapter != nullptr);
    WY_TEST_CHECK(std::string_view(adapter->id()) == "fake-a");
  }

  {
    wenyi::PlatformAdapterRegistry registry;
    WY_TEST_CHECK(registry.Register("fake", &MakeFakeA));
    WY_TEST_CHECK(!registry.Register("fake", &MakeFakeB));
    WY_TEST_CHECK(registry.size() == std::size_t{1});
    auto adapter = registry.Create("fake");
    WY_TEST_CHECK(adapter != nullptr);
    WY_TEST_CHECK(std::string_view(adapter->id()) == "fake-a");
  }

  {
    wenyi::PlatformAdapterRegistry registry;
    WY_TEST_CHECK(!registry.Contains("missing"));
    WY_TEST_CHECK(registry.Create("missing") == nullptr);
    WY_TEST_CHECK(!registry.Register("", &MakeFakeA));
    WY_TEST_CHECK(!registry.Register("nullfactory", nullptr));
    WY_TEST_CHECK(registry.Create("") == nullptr);
    WY_TEST_CHECK(registry.size() == std::size_t{0});
  }

  {
    wenyi::PlatformAdapterRegistry registry;
    WY_TEST_CHECK(registry.Register("unavailable", &MakeUnavailable));
    WY_TEST_CHECK(registry.Register("fake-a", &MakeFakeA));
    WY_TEST_CHECK(registry.Register("fake-b", &MakeFakeB));
    auto adapter = registry.CreateAuto();
    WY_TEST_CHECK(adapter != nullptr);
    WY_TEST_CHECK(std::string_view(adapter->id()) == "fake-a");
  }

  {
    wenyi::PlatformAdapterRegistry registry;
    WY_TEST_CHECK(registry.CreateAuto() == nullptr);
  }

  const wenyi::PlatformAdapterRegistry& builtin = wenyi::BuiltinPlatformAdapterRegistry();
  WY_TEST_CHECK(builtin.Contains("headless"));
#if defined(WY_HAVE_SDL3)
  WY_TEST_CHECK(builtin.Contains("sdl3"));
#endif
  auto headless = wenyi::SelectPlatformAdapter(true);
  WY_TEST_CHECK(headless != nullptr);
  if (headless != nullptr) {
    WY_TEST_CHECK(std::string_view(headless->id()) == "headless");
    WY_TEST_CHECK(headless->kind() == wenyi::PlatformKind::kNone);
  }
  auto desktop = wenyi::SelectPlatformAdapter(false);
  WY_TEST_CHECK(desktop != nullptr);
  if (desktop != nullptr) {
#if defined(WY_HAVE_SDL3)
    WY_TEST_CHECK(std::string_view(desktop->id()) == "sdl3");
#else
    WY_TEST_CHECK(std::string_view(desktop->id()) == "headless");
#endif
  }
}

void TestHeadlessContract() {
  auto adapter = wenyi::BuiltinPlatformAdapterRegistry().Create("headless");
  WY_TEST_CHECK(adapter != nullptr);
  if (adapter == nullptr) {
    return;
  }
  WY_TEST_CHECK(adapter->initialize());
  wenyi::PlatformDpi dpi;
  WY_TEST_CHECK(!adapter->window_surface(nullptr, nullptr));
  WY_TEST_CHECK(!adapter->window_dpi(nullptr, &dpi));
  WY_TEST_CHECK(adapter->create_window(wenyi::PlatformWindowDesc{}) == nullptr);
  WY_TEST_CHECK(!adapter->poll_event(nullptr, nullptr));
  adapter->shutdown();
}

void TestAndroidPlatformSupport() {
  // Platform identity/selection: Android is a distinct internal adapter
  // identity so diagnostics report kAndroid while desktop SDL3 keeps kSdl3.
  const wenyi::android::SdlTargetIdentity desktop = wenyi::android::SdlTargetIdentityFor(false);
  WY_TEST_CHECK(std::string_view(desktop.id) == "sdl3");
  WY_TEST_CHECK(desktop.kind == wenyi::PlatformKind::kSdl3);
  const wenyi::android::SdlTargetIdentity mobile = wenyi::android::SdlTargetIdentityFor(true);
  WY_TEST_CHECK(std::string_view(mobile.id) == "android");
  WY_TEST_CHECK(mobile.kind == wenyi::PlatformKind::kAndroid);

  // Android host policy: pixel-coordinate contract, no desktop-only chrome or
  // cursor routes, touch/pen/pressure/multi-pointer/gesture input, clipboard,
  // dialogs, system theme, and explicit no-a11y until the JNI bridge exists.
  const wenyi::android::AndroidPlatformPolicy& policy =
      wenyi::android::AndroidPlatformPolicyForTarget();
  WY_TEST_CHECK(policy.window_coordinates_are_pixels);
  WY_TEST_CHECK(!policy.custom_chrome);
  WY_TEST_CHECK(!policy.window_parenting);
  WY_TEST_CHECK(!policy.window_modal);
  WY_TEST_CHECK(!policy.live_resize);
  WY_TEST_CHECK(!policy.cursor);
  WY_TEST_CHECK(!policy.pointer_capture);
  WY_TEST_CHECK(policy.software_present);
  WY_TEST_CHECK(!policy.a11y_available);
  WY_TEST_CHECK(policy.trap_back_button);
  const uint32_t expected_input = WY_INPUT_CAP_POINTER | WY_INPUT_CAP_MULTI_POINTER |
                                  WY_INPUT_CAP_PRESSURE | WY_INPUT_CAP_TOUCH | WY_INPUT_CAP_PEN |
                                  WY_INPUT_CAP_GESTURE;
  WY_TEST_CHECK(policy.input_capabilities == expected_input);
  const uint32_t expected_services = WY_SERVICE_CAP_CLIPBOARD_TEXT | WY_SERVICE_CAP_DIALOG_OPEN |
                                     WY_SERVICE_CAP_DIALOG_SAVE | WY_SERVICE_CAP_DIALOG_MESSAGE |
                                     WY_SERVICE_CAP_SYSTEM_THEME;
  WY_TEST_CHECK(policy.service_capabilities == expected_services);

  // Accessibility bridge contract explicitly reports not-wired instead of
  // claiming a provider.
  const wenyi::android::AccessibilityBridgeStatus& status =
      wenyi::android::AndroidAccessibilityBridgeStatus();
  WY_TEST_CHECK(status.state == wenyi::android::AccessibilityBridgeState::kNotWired);
  WY_TEST_CHECK(!status.java_bridge_present);
  WY_TEST_CHECK(status.reason != nullptr && status.reason[0] != '\0');
  WY_TEST_CHECK(!wenyi::android::AndroidAccessibilityBridgeAvailable());
  void* bridge = reinterpret_cast<void*>(0x1);
  WY_TEST_CHECK(!wenyi::android::AndroidAccessibilityBridgeAttach(&bridge));
  WY_TEST_CHECK(bridge == nullptr);
  wenyi::android::AndroidAccessibilityBridgeDetach(nullptr);
  WY_TEST_CHECK(!wenyi::android::AndroidAccessibilityBridgeSync(nullptr));

  // Android system font fallback candidates stay under /system/fonts and
  // cover CJK, Arabic and emoji scripts in a deterministic order.
  const std::vector<std::string> fonts = wenyi::platform::AndroidSystemFontFallbackCandidates();
  WY_TEST_CHECK(!fonts.empty());
  bool has_cjk = false;
  bool has_vendor_cjk = false;
  bool has_arabic = false;
  bool has_emoji = false;
  for (const std::string& path : fonts) {
    WY_TEST_CHECK(path.rfind("/system/fonts/", 0) == 0);
    has_cjk =
        has_cjk || path.find("CJK") != std::string::npos || path.find("SC-") != std::string::npos;
    has_vendor_cjk = has_vendor_cjk || path.find("DroidSansFallbackBBK") != std::string::npos;
    has_arabic = has_arabic || path.find("Arabic") != std::string::npos;
    has_emoji = has_emoji || path.find("Emoji") != std::string::npos;
  }
  WY_TEST_CHECK(has_cjk);
  WY_TEST_CHECK(has_vendor_cjk);
  WY_TEST_CHECK(has_arabic);
  WY_TEST_CHECK(has_emoji);

#if defined(WY_HAVE_SDL3)
  // Android maps SDL's AKEYCODE_BACK/SDLK_AC_BACK to Escape so the trapped
  // system back button reaches app navigation; desktop leaves it unmapped.
  WY_TEST_CHECK(wenyi::sdl3::NormalizeSdlKeycode(SDLK_AC_BACK, true) == WY_KEY_ESCAPE);
  WY_TEST_CHECK(wenyi::sdl3::NormalizeSdlKeycode(SDLK_AC_BACK, false) == WY_KEY_UNKNOWN);
  WY_TEST_CHECK(wenyi::sdl3::NormalizeSdlKeycode(SDLK_ESCAPE, true) == WY_KEY_ESCAPE);
  WY_TEST_CHECK(wenyi::sdl3::NormalizeSdlKeycode(SDLK_RETURN, true) == WY_KEY_ENTER);
  WY_TEST_CHECK(wenyi::sdl3::NormalizeSdlKeycode(static_cast<SDL_Keycode>('a'), true) == 'a');

#endif
}

void TestContextSelection() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 64;
  config.height = 64;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    WY_TEST_CHECK(ctx->platform != nullptr);
    WY_TEST_CHECK(ctx->platform_id == "headless");
    wy_context_destroy(ctx);
  }

  config.headless = 0;
  ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    WY_TEST_CHECK(ctx->platform != nullptr);
    WY_TEST_CHECK(!ctx->platform_id.empty());
    wy_context_destroy(ctx);
  }
}

#if defined(WY_HAVE_SDL3)
void CountLiveResizeNotifications(void* user) {
  if (user != nullptr) {
    ++*static_cast<int*>(user);
  }
}

int TestSdl3Lifecycle() {
  auto adapter = wenyi::BuiltinPlatformAdapterRegistry().Create("sdl3");
  if (adapter == nullptr) {
    return 77;
  }
  if (!adapter->initialize()) {
    std::printf("sdl3 platform test skipped: SDL video unavailable\n");
    return 77;
  }

  wenyi::PlatformWindowDesc desc;
  desc.title = "wenyi platform adapter test";
  desc.width = 320;
  desc.height = 200;
  desc.resizable = true;
  desc.high_dpi = true;
  void* window = adapter->create_window(desc);
  if (window == nullptr) {
    adapter->shutdown();
    std::printf("sdl3 platform test skipped: window unavailable\n");
    return 77;
  }

  bool ok = true;
  const char* failed_step = nullptr;
  auto check = [&](bool condition, const char* step) {
    if (!condition && failed_step == nullptr) {
      failed_step = step;
    }
    ok = ok && condition;
    return condition;
  };

  wenyi::PlatformSurface surface;
  check(adapter->window_surface(window, &surface) && surface.window == window &&
            surface.width > 0 && surface.height > 0,
        "window_surface");
  wenyi::PlatformDpi dpi;
  check(adapter->window_dpi(window, &dpi) && dpi.scale > 0.0f && dpi.pixel_width > 0 &&
            dpi.pixel_height > 0,
        "window_dpi");

  check(adapter->start_text_input(window, WY_INPUT_SCOPE_PASSWORD, true), "start_text_input");
  check(adapter->text_input_active(window), "text_input_active");
  wenyi::PlatformImeRect caret;
  caret.x = 10.0f;
  caret.y = 20.0f;
  caret.width = 4.0f;
  caret.height = 24.0f;
  check(adapter->set_text_input_area(window, caret, 0), "set_text_input_area");
  adapter->stop_text_input(window);

  adapter->minimize_window(window);
  check(adapter->window_minimized(window), "window_minimized");
  adapter->restore_window(window);

  SDL_Window* sdl_window = static_cast<SDL_Window*>(window);
  wenyi::PlatformEvent pending;
  while (adapter->poll_event(window, &pending)) {
  }

  SDL_Event text_event = {};
  text_event.type = SDL_EVENT_TEXT_INPUT;
  text_event.text.windowID = SDL_GetWindowID(sdl_window);
  text_event.text.text = "ime";
  check(SDL_PushEvent(&text_event) != 0, "push_text_event");
  bool saw_text = false;
  wenyi::PlatformEvent event;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kTextInput && event.text == "ime") {
      saw_text = true;
      break;
    }
  }
  check(saw_text, "poll_text_event");

  SDL_Event quit_event = {};
  quit_event.type = SDL_EVENT_QUIT;
  check(SDL_PushEvent(&quit_event) != 0, "push_quit_event");
  bool saw_quit = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kQuit) {
      saw_quit = true;
      break;
    }
  }
  check(saw_quit, "poll_quit_event");

  // Lifecycle/display mapping shared by the Android host: SDL's queued window
  // minimized/restored/focus/pixel-size/display-scale events normalize to the
  // background, foreground, suspend, restart, resize and DPI vocabulary.
  auto check_lifecycle_event = [&](Uint32 sdl_type, wenyi::PlatformEventType expected,
                                   const char* step) {
    SDL_Event lifecycle = {};
    lifecycle.type = sdl_type;
    lifecycle.window.windowID = SDL_GetWindowID(sdl_window);
    if (sdl_type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
      lifecycle.window.data1 = 320;
      lifecycle.window.data2 = 200;
    }
    check(SDL_PushEvent(&lifecycle) != 0, step);
    bool saw_event = false;
    wenyi::PlatformEvent normalized;
    while (adapter->poll_event(window, &normalized)) {
      if (normalized.type == expected) {
        saw_event = true;
        break;
      }
    }
    check(saw_event, step);
  };
  check_lifecycle_event(SDL_EVENT_WINDOW_FOCUS_LOST, wenyi::PlatformEventType::kWindowFocusLost,
                        "normalize_focus_lost");
  check_lifecycle_event(SDL_EVENT_WINDOW_MINIMIZED, wenyi::PlatformEventType::kWindowMinimized,
                        "normalize_minimized");
  check_lifecycle_event(SDL_EVENT_WINDOW_FOCUS_GAINED, wenyi::PlatformEventType::kWindowFocusGained,
                        "normalize_focus_gained");
  check_lifecycle_event(SDL_EVENT_WINDOW_RESTORED, wenyi::PlatformEventType::kWindowRestored,
                        "normalize_restored");
  check_lifecycle_event(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED,
                        wenyi::PlatformEventType::kWindowPixelSizeChanged,
                        "normalize_pixel_size_changed");
  check_lifecycle_event(SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED,
                        wenyi::PlatformEventType::kDpiChanged, "normalize_display_scale_changed");

  // Keyboard normalization: SDL special key codes map onto the WY_KEY_*
  // contract, modifier variants collapse onto WY_MOD_*, and repeat is carried.
  SDL_Event left_event = {};
  left_event.type = SDL_EVENT_KEY_DOWN;
  left_event.key.windowID = SDL_GetWindowID(sdl_window);
  left_event.key.key = SDLK_LEFT;
  left_event.key.mod = SDL_KMOD_LSHIFT;
  left_event.key.repeat = true;
  check(SDL_PushEvent(&left_event) != 0, "push_left_event");
  bool saw_left = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kKeyDown && event.key == WY_KEY_LEFT &&
        event.modifiers == WY_MOD_SHIFT && event.repeat) {
      saw_left = true;
    }
  }
  check(saw_left, "normalize_left_key");

  // Function keys have explicit public values above the Unicode range so app
  // shortcuts survive normalization.
  SDL_Event function_event = {};
  function_event.type = SDL_EVENT_KEY_DOWN;
  function_event.key.windowID = SDL_GetWindowID(sdl_window);
  function_event.key.key = SDLK_F5;
  check(SDL_PushEvent(&function_event) != 0, "push_function_key");
  bool saw_function = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kKeyDown && event.key == WY_KEY_F5) {
      saw_function = true;
    }
  }
  check(saw_function, "normalize_function_key");

  // A dead key or unmapped special key has no semantic key code; it must not be
  // forwarded as key 0. Composed text arrives later as a text-input event.
  SDL_Event dead_event = {};
  dead_event.type = SDL_EVENT_KEY_DOWN;
  dead_event.key.windowID = SDL_GetWindowID(sdl_window);
  dead_event.key.key = SDLK_UNKNOWN;
  check(SDL_PushEvent(&dead_event) != 0, "push_dead_key");
  SDL_Event dead_text = {};
  dead_text.type = SDL_EVENT_TEXT_INPUT;
  dead_text.text.windowID = SDL_GetWindowID(sdl_window);
  dead_text.text.text = "e";
  check(SDL_PushEvent(&dead_text) != 0, "push_dead_composed_text");
  bool saw_dead_key = false;
  bool saw_dead_text = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kKeyDown && event.key == WY_KEY_UNKNOWN) {
      saw_dead_key = true;
    }
    if (event.type == wenyi::PlatformEventType::kTextInput && event.text == "e") {
      saw_dead_text = true;
    }
  }
  check(!saw_dead_key, "drop_dead_key");
  check(saw_dead_text, "dead_key_composed_text");

  // Pointer identity/class, pen pressure and touch normalization.
  SDL_Event motion = {};
  motion.type = SDL_EVENT_MOUSE_MOTION;
  motion.motion.windowID = SDL_GetWindowID(sdl_window);
  motion.motion.which = 42;
  motion.motion.x = 12.0f;
  motion.motion.y = 34.0f;
  check(SDL_PushEvent(&motion) != 0, "push_motion");
  bool saw_motion = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kPointerMove && event.pointer_id == 42 &&
        event.pointer_type == wenyi::PlatformPointerType::kMouse) {
      saw_motion = true;
    }
  }
  check(saw_motion, "normalize_mouse_pointer");

  // Wheel normalization: SDL y is positive away from the user while the
  // platform/app convention is browser-like (positive dy scrolls down).
  // One notch becomes one visible logical-pixel step, and precise fractional
  // values survive instead of being rounded to whole ticks.
  SDL_Event wheel_event = {};
  wheel_event.type = SDL_EVENT_MOUSE_WHEEL;
  wheel_event.wheel.windowID = SDL_GetWindowID(sdl_window);
  wheel_event.wheel.which = 7;
  wheel_event.wheel.x = 1.0f;
  wheel_event.wheel.y = 1.0f;
  wheel_event.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
  wheel_event.wheel.mouse_x = 40.0f;
  wheel_event.wheel.mouse_y = 50.0f;
  check(SDL_PushEvent(&wheel_event) != 0, "push_wheel_event");
  bool saw_wheel = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kPointerWheel) {
      saw_wheel = true;
      check(event.dx > 47.99f && event.dx < 48.01f, "normalize_wheel_x");
      check(event.dy < -47.99f && event.dy > -48.01f, "normalize_wheel_y");
      check(event.x > 39.99f && event.x < 40.01f, "normalize_wheel_position_x");
      check(event.y > 49.99f && event.y < 50.01f, "normalize_wheel_position_y");
      break;
    }
  }
  check(saw_wheel, "poll_wheel_event");

  SDL_Event precise_wheel = {};
  precise_wheel.type = SDL_EVENT_MOUSE_WHEEL;
  precise_wheel.wheel.windowID = SDL_GetWindowID(sdl_window);
  precise_wheel.wheel.which = 7;
  precise_wheel.wheel.x = 0.5f;
  precise_wheel.wheel.y = -0.25f;
  precise_wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
  check(SDL_PushEvent(&precise_wheel) != 0, "push_precise_wheel_event");
  bool saw_precise_wheel = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kPointerWheel) {
      saw_precise_wheel = true;
      check(event.dx < -23.99f && event.dx > -24.01f, "normalize_flipped_wheel_x");
      check(event.dy < -11.99f && event.dy > -12.01f, "normalize_precise_wheel_y");
      break;
    }
  }
  check(saw_precise_wheel, "poll_precise_wheel_event");

  SDL_Event pen_axis = {};
  pen_axis.type = SDL_EVENT_PEN_AXIS;
  pen_axis.paxis.windowID = SDL_GetWindowID(sdl_window);
  pen_axis.paxis.which = 9;
  pen_axis.paxis.axis = SDL_PEN_AXIS_PRESSURE;
  pen_axis.paxis.value = 0.6f;
  check(SDL_PushEvent(&pen_axis) != 0, "push_pen_axis");
  SDL_Event pen_down = {};
  pen_down.type = SDL_EVENT_PEN_DOWN;
  pen_down.ptouch.windowID = SDL_GetWindowID(sdl_window);
  pen_down.ptouch.which = 9;
  pen_down.ptouch.x = 8.0f;
  pen_down.ptouch.y = 9.0f;
  pen_down.ptouch.down = true;
  check(SDL_PushEvent(&pen_down) != 0, "push_pen_down");
  bool saw_pen = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kPointerDown &&
        event.pointer_type == wenyi::PlatformPointerType::kPen && event.pointer_id == 9 &&
        event.pressure > 0.59f && event.pressure < 0.61f) {
      saw_pen = true;
    }
  }
  check(saw_pen, "normalize_pen_pressure");

  int logical_width = 0;
  int logical_height = 0;
  check(SDL_GetWindowSize(sdl_window, &logical_width, &logical_height) && logical_width > 0 &&
            logical_height > 0,
        "window_logical_size");
  SDL_Event finger = {};
  finger.type = SDL_EVENT_FINGER_DOWN;
  finger.tfinger.windowID = SDL_GetWindowID(sdl_window);
  finger.tfinger.fingerID = 3;
  finger.tfinger.x = 0.5f;
  finger.tfinger.y = 0.25f;
  finger.tfinger.pressure = 0.8f;
  check(SDL_PushEvent(&finger) != 0, "push_finger");
  bool saw_finger = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kPointerDown &&
        event.pointer_type == wenyi::PlatformPointerType::kTouch && event.pointer_id == 4 &&
        event.pressure > 0.79f && event.pressure < 0.81f &&
        event.x > static_cast<float>(logical_width) * 0.49f &&
        event.x < static_cast<float>(logical_width) * 0.51f &&
        event.y > static_cast<float>(logical_height) * 0.24f &&
        event.y < static_cast<float>(logical_height) * 0.26f) {
      saw_finger = true;
    }
  }
  check(saw_finger, "normalize_touch_pointer");

  // A second finger keeps an independent pointer ID and its own pressure;
  // FINGER_CANCELED maps to pointer-cancel for the same pointer identity.
  SDL_Event second_finger = {};
  second_finger.type = SDL_EVENT_FINGER_MOTION;
  second_finger.tfinger.windowID = SDL_GetWindowID(sdl_window);
  second_finger.tfinger.fingerID = 5;
  second_finger.tfinger.x = 0.25f;
  second_finger.tfinger.y = 0.75f;
  second_finger.tfinger.pressure = 0.35f;
  check(SDL_PushEvent(&second_finger) != 0, "push_second_finger");
  bool saw_second_finger = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kPointerMove &&
        event.pointer_type == wenyi::PlatformPointerType::kTouch && event.pointer_id == 6 &&
        event.pressure > 0.34f && event.pressure < 0.36f) {
      saw_second_finger = true;
    }
  }
  check(saw_second_finger, "normalize_multi_touch_pointer_id");

  SDL_Event canceled_finger = {};
  canceled_finger.type = SDL_EVENT_FINGER_CANCELED;
  canceled_finger.tfinger.windowID = SDL_GetWindowID(sdl_window);
  canceled_finger.tfinger.fingerID = 5;
  canceled_finger.tfinger.x = 0.25f;
  canceled_finger.tfinger.y = 0.75f;
  check(SDL_PushEvent(&canceled_finger) != 0, "push_canceled_finger");
  bool saw_canceled_finger = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kPointerCancel &&
        event.pointer_type == wenyi::PlatformPointerType::kTouch && event.pointer_id == 6) {
      saw_canceled_finger = true;
    }
  }
  check(saw_canceled_finger, "normalize_touch_pointer_cancel");

  SDL_Event pinch = {};
  pinch.type = SDL_EVENT_PINCH_UPDATE;
  pinch.pinch.windowID = SDL_GetWindowID(sdl_window);
  pinch.pinch.scale = 1.5f;
  check(SDL_PushEvent(&pinch) != 0, "push_pinch");
  bool saw_pinch = false;
  while (adapter->poll_event(window, &event)) {
    if (event.type == wenyi::PlatformEventType::kGesture &&
        event.gesture == wenyi::PlatformGesture::kPinch && event.gesture_scale > 1.49f) {
      saw_pinch = true;
    }
  }
  check(saw_pinch, "normalize_pinch_gesture");

  check(adapter->set_cursor(window, WY_CURSOR_IBEAM), "set_cursor");
  check(adapter->set_cursor(window, WY_CURSOR_HAND), "set_cursor_hand");
  check(adapter->set_pointer_capture(window, true), "capture_on");
  check(adapter->set_pointer_capture(window, false), "capture_off");
  const uint32_t input_caps = adapter->input_capabilities();
  check((input_caps & WY_INPUT_CAP_TOUCH) != 0 && (input_caps & WY_INPUT_CAP_PEN) != 0 &&
            (input_caps & WY_INPUT_CAP_GESTURE) != 0 && (input_caps & WY_INPUT_CAP_CURSOR) != 0,
        "input_capabilities");

  // Software present reuses its source-surface wrapper only while the retained
  // buffer pointer, dimensions and pitch stay identical. It must observe new
  // pixels in the same buffer, rebuild on buffer/shape changes and keep the
  // damage-rect path exact across calls.
  SDL_Surface* present_target = SDL_GetWindowSurface(sdl_window);
  check(present_target != nullptr, "present_window_surface");
  if (present_target != nullptr) {
    const int target_width = present_target->w;
    const int target_height = present_target->h;
    const int target_stride = target_width * 4;
    std::vector<uint8_t> present_pixels(
        static_cast<size_t>(target_stride) * static_cast<size_t>(target_height), 0);
    auto set_present_pixel = [](std::vector<uint8_t>& buffer, int buffer_stride, int x, int y,
                                uint8_t r, uint8_t g, uint8_t b) {
      uint8_t* pixel = buffer.data() + static_cast<size_t>(y) * static_cast<size_t>(buffer_stride) +
                       static_cast<size_t>(x) * 4;
      pixel[0] = r;
      pixel[1] = g;
      pixel[2] = b;
      pixel[3] = 255;
    };
    auto fill_present_pixels = [](std::vector<uint8_t>& buffer, uint8_t r, uint8_t g, uint8_t b) {
      for (size_t index = 0; index + 3 < buffer.size(); index += 4) {
        buffer[index] = r;
        buffer[index + 1] = g;
        buffer[index + 2] = b;
        buffer[index + 3] = 255;
      }
    };
    auto read_present_pixel = [&](int x, int y, uint8_t* r, uint8_t* g, uint8_t* b) {
      uint8_t a = 0;
      SDL_Surface* surface = SDL_GetWindowSurface(sdl_window);
      return surface != nullptr && SDL_ReadSurfacePixel(surface, x, y, r, g, b, &a);
    };
    set_present_pixel(present_pixels, target_stride, 0, 0, 11, 22, 33);
    set_present_pixel(present_pixels, target_stride, target_width - 1, target_height - 1, 44, 55,
                      66);
    check(adapter->present_software(window, present_pixels.data(), target_width, target_height,
                                    target_stride),
          "present_software_first");
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    check(read_present_pixel(0, 0, &r, &g, &b) && r == 11 && g == 22 && b == 33,
          "present_software_pixel_first");
    set_present_pixel(present_pixels, target_stride, 0, 0, 77, 88, 99);
    check(adapter->present_software(window, present_pixels.data(), target_width, target_height,
                                    target_stride),
          "present_software_reuse");
    check(read_present_pixel(0, 0, &r, &g, &b) && r == 77 && g == 88 && b == 99,
          "present_software_pixel_reuse");
    std::vector<uint8_t> other_pixels(present_pixels.size(), 0);
    set_present_pixel(other_pixels, target_stride, 0, 0, 101, 102, 103);
    check(adapter->present_software(window, other_pixels.data(), target_width, target_height,
                                    target_stride),
          "present_software_new_buffer");
    check(read_present_pixel(0, 0, &r, &g, &b) && r == 101 && g == 102 && b == 103,
          "present_software_pixel_new_buffer");
    const int padded_stride = target_stride + 16;
    std::vector<uint8_t> padded_pixels(
        static_cast<size_t>(padded_stride) * static_cast<size_t>(target_height), 0);
    set_present_pixel(padded_pixels, padded_stride, 1, 1, 120, 121, 122);
    check(adapter->present_software(window, padded_pixels.data(), target_width, target_height,
                                    padded_stride),
          "present_software_padded");
    check(read_present_pixel(1, 1, &r, &g, &b) && r == 120 && g == 121 && b == 122,
          "present_software_pixel_padded");
    const int small_width = std::max(1, target_width / 2);
    const int small_height = std::max(1, target_height / 2);
    const int small_stride = small_width * 4;
    std::vector<uint8_t> small_pixels(
        static_cast<size_t>(small_stride) * static_cast<size_t>(small_height), 0);
    fill_present_pixels(small_pixels, 150, 160, 170);
    check(adapter->present_software(window, small_pixels.data(), small_width, small_height,
                                    small_stride),
          "present_software_scaled");
    fill_present_pixels(present_pixels, 20, 30, 40);
    check(adapter->present_software(window, present_pixels.data(), target_width, target_height,
                                    target_stride),
          "present_rects_base");
    set_present_pixel(present_pixels, target_stride, 0, 0, 201, 202, 203);
    set_present_pixel(present_pixels, target_stride, target_width - 1, target_height - 1, 211, 212,
                      213);
    const wy_rect damage{0.0f, 0.0f, static_cast<float>(std::max(1, target_width / 2)),
                         static_cast<float>(std::max(1, target_height / 2))};
    check(adapter->present_software_rects(window, present_pixels.data(), target_width,
                                          target_height, target_stride, &damage, 1),
          "present_rects_one");
    check(read_present_pixel(0, 0, &r, &g, &b) && r == 201 && g == 202 && b == 203,
          "present_rects_pixel_changed");
    check(read_present_pixel(target_width - 1, target_height - 1, &r, &g, &b) && r == 20 &&
              g == 30 && b == 40,
          "present_rects_outside_unchanged");
    const wy_rect two_rects[2] = {wy_rect{0.0f, 0.0f, 1.0f, 1.0f},
                                  wy_rect{static_cast<float>(target_width - 1),
                                          static_cast<float>(target_height - 1), 1.0f, 1.0f}};
    set_present_pixel(present_pixels, target_stride, 0, 0, 221, 222, 223);
    check(adapter->present_software_rects(window, present_pixels.data(), target_width,
                                          target_height, target_stride, two_rects, 2),
          "present_rects_two");
    check(read_present_pixel(0, 0, &r, &g, &b) && r == 221 && g == 222 && b == 223,
          "present_rects_two_first");
    check(read_present_pixel(target_width - 1, target_height - 1, &r, &g, &b) && r == 211 &&
              g == 212 && b == 213,
          "present_rects_two_second");
    check(adapter->present_software_rects(window, small_pixels.data(), small_width, small_height,
                                          small_stride, &damage, 1),
          "present_rects_scaled");
  }

  // Live-resize notifications: SDL window resize events reach the registered
  // handler through the event watch as they enter the queue, so the handler can
  // run while an OS modal resize owns the UI thread before any poll loop.
  int live_resize_calls = 0;
  adapter->set_live_resize_handler(window, &CountLiveResizeNotifications, &live_resize_calls);
  const int live_before_resize = live_resize_calls;
  SDL_Event live_resize = {};
  live_resize.type = SDL_EVENT_WINDOW_RESIZED;
  live_resize.window.windowID = SDL_GetWindowID(sdl_window);
  live_resize.window.data1 = 360;
  live_resize.window.data2 = 240;
  check(SDL_PushEvent(&live_resize) != 0, "push_live_resize_event");
  check(live_resize_calls > live_before_resize, "live_resize_notify_sync");
  while (adapter->poll_event(window, &pending)) {
  }
  adapter->set_live_resize_handler(window, nullptr, nullptr);
  const int live_after_clear = live_resize_calls;
  live_resize.window.data1 = 320;
  live_resize.window.data2 = 200;
  check(SDL_PushEvent(&live_resize) != 0, "push_live_resize_after_clear");
  check(live_resize_calls == live_after_clear, "live_resize_clear_stops_notify");
  while (adapter->poll_event(window, &pending)) {
  }

  // wait_events blocks the owner thread but wakes immediately for native
  // events, then preserves them for the next poll_event call.
  {
    const auto wait_begin = std::chrono::steady_clock::now();
    bool pushed = false;
    std::thread pusher([&]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      SDL_Event focus = {};
      focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
      focus.window.windowID = SDL_GetWindowID(sdl_window);
      pushed = SDL_PushEvent(&focus) != 0;
    });
    const bool woke = adapter->wait_events(window, 1000);
    const auto waited_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - wait_begin)
                               .count();
    pusher.join();
    check(pushed, "wait_events_push");
    check(woke, "wait_events_wake");
    check(waited_ms < 500, "wait_events_wake_before_timeout");
    bool found_focus = false;
    while (adapter->poll_event(window, &pending)) {
      if (pending.type == wenyi::PlatformEventType::kWindowFocusGained) {
        found_focus = true;
      }
    }
    check(found_focus, "wait_events_preserves_event");
    const auto timeout_begin = std::chrono::steady_clock::now();
    const bool timeout_woke = adapter->wait_events(window, 25);
    const auto timeout_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - timeout_begin)
                                .count();
    check(!timeout_woke, "wait_events_timeout");
    check(timeout_ms >= 10, "wait_events_timeout_waited");
  }

  // The internal wake path interrupts a blocked wait from another thread and
  // does not surface its private wake event as a platform event.
  {
    const auto wait_begin = std::chrono::steady_clock::now();
    std::thread waker([adapter_ptr = adapter.get()]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      adapter_ptr->wake_events();
    });
    const bool woke = adapter->wait_events(window, 1000);
    const auto waited_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - wait_begin)
                               .count();
    waker.join();
    check(woke, "wait_events_wake_events_woke");
    check(waited_ms < 500, "wait_events_wake_events_before_timeout");
    bool saw_wake_event = false;
    while (adapter->poll_event(window, &pending)) {
      if (pending.type == wenyi::PlatformEventType::kUnknown) {
        saw_wake_event = true;
      }
    }
    check(!saw_wake_event, "wake_event_not_delivered");
  }

  // A burst of queued native events must drain in order with a single native
  // pump: queue-first polling returns already-normalized events without
  // re-pumping SDL or re-querying the system theme per event.
  {
    while (adapter->poll_event(window, &pending)) {
    }
    constexpr int kBurstCount = 32;
    const std::string burst_prefix = "burst-";
    std::vector<std::string> burst_texts;
    burst_texts.reserve(kBurstCount);
    for (int index = 0; index < kBurstCount; ++index) {
      burst_texts.push_back(burst_prefix + std::to_string(index));
      SDL_Event burst = {};
      burst.type = SDL_EVENT_TEXT_INPUT;
      burst.text.windowID = SDL_GetWindowID(sdl_window);
      // SDL copies the event struct but keeps the text pointer; the reserved
      // vector keeps every pushed string alive until the queue is drained.
      burst.text.text = burst_texts.back().c_str();
      check(SDL_PushEvent(&burst) != 0, "burst_push_text");
    }
    SDL_Event burst_quit = {};
    burst_quit.type = SDL_EVENT_QUIT;
    check(SDL_PushEvent(&burst_quit) != 0, "burst_push_quit");

    const uint64_t pumps_before = adapter->event_metrics().native_pumps;
    std::vector<int> received;
    bool saw_quit_after_burst = false;
    for (int guard = 0; guard < kBurstCount * 4 + 32; ++guard) {
      wenyi::PlatformEvent queued;
      if (!adapter->poll_event(window, &queued)) {
        break;
      }
      if (queued.type == wenyi::PlatformEventType::kTextInput &&
          queued.text.rfind(burst_prefix, 0) == 0) {
        const int index = std::atoi(queued.text.c_str() + burst_prefix.size());
        received.push_back(index);
      } else if (queued.type == wenyi::PlatformEventType::kQuit) {
        saw_quit_after_burst = received.size() == static_cast<size_t>(kBurstCount);
        break;
      }
    }
    const uint64_t pumps_after = adapter->event_metrics().native_pumps;
    check(pumps_after - pumps_before == 1, "burst_single_native_pump");
    check(saw_quit_after_burst, "burst_preserves_global_order");
    check(received.size() == static_cast<size_t>(kBurstCount), "burst_delivers_all");
    bool ordered = received.size() == static_cast<size_t>(kBurstCount);
    for (int index = 0; ordered && index < kBurstCount; ++index) {
      ordered = received[static_cast<size_t>(index)] == index;
    }
    if (!ordered) {
      std::fprintf(stderr, "burst order mismatch: count=%zu ", received.size());
      for (int value : received) {
        std::fprintf(stderr, "%d,", value);
      }
      std::fprintf(stderr, "\n");
    }
    check(ordered, "burst_preserves_order");
    while (adapter->poll_event(window, &pending)) {
    }
  }

  // SDL's normalized system-theme event still flows through the adapter queue
  // with the same window/global routing as every other event.
  {
    SDL_Event theme_event = {};
    theme_event.type = SDL_EVENT_SYSTEM_THEME_CHANGED;
    check(SDL_PushEvent(&theme_event) != 0, "push_system_theme_event");
    bool saw_theme = false;
    for (int guard = 0; guard < 64; ++guard) {
      if (!adapter->poll_event(window, &event)) {
        break;
      }
      if (event.type == wenyi::PlatformEventType::kSystemThemeChanged) {
        saw_theme = true;
        break;
      }
    }
    check(saw_theme, "poll_system_theme_event");
    while (adapter->poll_event(window, &pending)) {
    }
  }

#if defined(_WIN32)
  // Native WM_SETTINGCHANGE/SYSCOLORCHANGE notifications replace the periodic
  // theme poll once a window subclass is installed: an idle poll loop past the
  // old 250 ms interval performs no periodic theme snapshot queries.
  {
    SDL_PropertiesID properties = SDL_GetWindowProperties(sdl_window);
    HWND hwnd = properties == 0 ? nullptr
                                : static_cast<HWND>(SDL_GetPointerProperty(
                                      properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    check(hwnd != nullptr, "windows_theme_hwnd_available");
    if (hwnd != nullptr) {
      const wenyi::PlatformAdapter::EventMetrics metrics_before = adapter->event_metrics();
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      while (adapter->poll_event(window, &pending)) {
      }
      const wenyi::PlatformAdapter::EventMetrics idle_metrics = adapter->event_metrics();
      check(idle_metrics.periodic_theme_polls == metrics_before.periodic_theme_polls,
            "windows_theme_hook_skips_polling");
      check(idle_metrics.theme_refreshes == metrics_before.theme_refreshes,
            "windows_theme_hook_skips_refresh");
      // The subclass must not deadlock when SDL_PumpEvents dispatches a native
      // setting-change message while the adapter queue lock is held, and it
      // must trigger one owner-thread snapshot refresh when drained.
      (void)SendMessageW(hwnd, WM_SETTINGCHANGE, 0, 0);
      while (adapter->poll_event(window, &pending)) {
      }
      const wenyi::PlatformAdapter::EventMetrics notified_metrics = adapter->event_metrics();
      check(notified_metrics.periodic_theme_polls == metrics_before.periodic_theme_polls,
            "windows_theme_change_no_periodic_poll");
      check(notified_metrics.theme_refreshes > idle_metrics.theme_refreshes,
            "windows_theme_change_refreshes_snapshot");
    }
  }
#endif

  adapter->destroy_window(window);

  // Surface-loss style recreation: a destroyed window must be replaceable
  // without re-initializing the adapter.
  void* recreated = adapter->create_window(desc);
  check(recreated != nullptr, "recreate_window");
  if (recreated != nullptr) {
    wenyi::PlatformSurface recreated_surface;
    check(adapter->window_surface(recreated, &recreated_surface) &&
              recreated_surface.window == recreated && recreated_surface.width > 0,
          "recreate_surface");
    adapter->destroy_window(recreated);
  }

  adapter->shutdown();
  if (!ok) {
    std::fprintf(stderr, "sdl3 platform lifecycle failed at: %s\n",
                 failed_step != nullptr ? failed_step : "unknown");
  }
  return ok ? 0 : 1;
}
#endif

}  // namespace

int main() {
  TestRegistry();
  TestHeadlessContract();
  TestAndroidPlatformSupport();
  TestContextSelection();

#if defined(WY_HAVE_SDL3)
  const int sdl_status = TestSdl3Lifecycle();
  if (sdl_status != 0) {
    return sdl_status;
  }
#endif

  return wenyi_test::Failures() == 0 ? 0 : 1;
}
