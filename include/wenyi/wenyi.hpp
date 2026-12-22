// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// FROZEN SURFACE: the public C++ API is locked by abi/wenyi.api.lock.json.
// Public declaration changes require an intentional versioned lock update.

#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_diagnostics.h"

#if !defined(WY_CPP20_COMPAT) && defined(__has_include)
#if __has_include(<expected>)
#include <expected>
#endif
#endif

#if !defined(WY_CPP20_COMPAT) && defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
#define WY_HAS_STD_EXPECTED 1
#endif

namespace wy {

struct Error {
  wy_status code = WY_OK;
  std::string_view message;
};

#if defined(WY_HAS_STD_EXPECTED)
template <typename T>
using Result = std::expected<T, Error>;

template <typename T>
Result<T> Fail(wy_status code, std::string_view message) {
  return std::unexpected(Error{code, message});
}
#else
// C++20 compatibility profile. The value is heap-allocated so Result can be
// named while Document/Buffer are still incomplete during class declaration.
template <typename T>
class Result {
 public:
  Result(T value) : value_(std::make_unique<T>(std::move(value))) {}
  Result(Error error) : error_(error) {}
  Result(Result&&) noexcept = default;
  Result& operator=(Result&&) noexcept = default;
  Result(const Result&) = delete;
  Result& operator=(const Result&) = delete;

  bool has_value() const { return value_ != nullptr; }
  explicit operator bool() const { return has_value(); }
  T& operator*() { return *value_; }
  const T& operator*() const { return *value_; }
  T* operator->() { return value_.get(); }
  const T* operator->() const { return value_.get(); }
  const Error& error() const { return error_; }

 private:
  std::unique_ptr<T> value_;
  Error error_;
};

template <typename T>
Result<T> Fail(wy_status code, std::string_view message) {
  return Result<T>(Error{code, message});
}
#endif

inline wy_color Color(uint32_t rgba) {
  return wy_color{static_cast<uint8_t>((rgba >> 24) & 0xff),
                  static_cast<uint8_t>((rgba >> 16) & 0xff),
                  static_cast<uint8_t>((rgba >> 8) & 0xff), static_cast<uint8_t>(rgba & 0xff)};
}

// Maps browser event names to the public event masks used by
// wy_node_on_event. Unknown names return 0 so a typo never installs a hook.
// This is a name-to-mask mapping over the existing event route, not a second
// event system. Only names with a real platform/core producer are mapped:
// widget-level change/select callbacks and ScrollArea offsets are typed
// component APIs, not Element event names.
inline uint32_t EventMask(std::string_view name) {
  if (name == "click") {
    return WY_EVENT_MASK(WY_EVENT_POINTER_UP);
  }
  if (name == "pointerdown" || name == "pointer_down") {
    return WY_EVENT_MASK(WY_EVENT_POINTER_DOWN);
  }
  if (name == "pointerup" || name == "pointer_up") {
    return WY_EVENT_MASK(WY_EVENT_POINTER_UP);
  }
  if (name == "pointermove" || name == "pointer_move") {
    return WY_EVENT_MASK(WY_EVENT_POINTER_MOVE);
  }
  if (name == "pointerenter" || name == "pointer_enter") {
    return WY_EVENT_MASK(WY_EVENT_POINTER_ENTER);
  }
  if (name == "pointerleave" || name == "pointer_leave") {
    return WY_EVENT_MASK(WY_EVENT_POINTER_LEAVE);
  }
  if (name == "pointercancel" || name == "pointer_cancel") {
    return WY_EVENT_MASK(WY_EVENT_POINTER_CANCEL);
  }
  if (name == "wheel") {
    return WY_EVENT_MASK(WY_EVENT_WHEEL);
  }
  if (name == "keydown" || name == "key_down") {
    return WY_EVENT_MASK(WY_EVENT_KEY_DOWN);
  }
  if (name == "keyup" || name == "key_up") {
    return WY_EVENT_MASK(WY_EVENT_KEY_UP);
  }
  if (name == "input" || name == "textinput" || name == "text_input") {
    return WY_EVENT_MASK(WY_EVENT_TEXT_INPUT);
  }
  if (name == "composition" || name == "textediting" || name == "text_editing") {
    return WY_EVENT_MASK(WY_EVENT_TEXT_EDITING);
  }
  if (name == "focus" || name == "focusin" || name == "focus_in") {
    return WY_EVENT_MASK(WY_EVENT_FOCUS_IN);
  }
  if (name == "blur" || name == "focusout" || name == "focus_out") {
    return WY_EVENT_MASK(WY_EVENT_FOCUS_OUT);
  }
  if (name == "resize") {
    return WY_EVENT_MASK(WY_EVENT_RESIZE);
  }
  if (name == "dpichanged" || name == "dpi_changed") {
    return WY_EVENT_MASK(WY_EVENT_DPI_CHANGED);
  }
  if (name == "drop" || name == "filedrop" || name == "file_drop") {
    return WY_EVENT_MASK(WY_EVENT_FILE_DROP);
  }
  if (name == "close") {
    return WY_EVENT_MASK(WY_EVENT_CLOSE);
  }
  if (name == "custom") {
    return WY_EVENT_MASK(WY_EVENT_CUSTOM);
  }
  if (name == "a11yaction" || name == "a11y_action") {
    return WY_EVENT_MASK(WY_EVENT_A11Y_ACTION);
  }
  if (name == "textcandidates" || name == "text_candidates") {
    return WY_EVENT_MASK(WY_EVENT_TEXT_CANDIDATES);
  }
  if (name == "gesture") {
    return WY_EVENT_MASK(WY_EVENT_GESTURE);
  }
  if (name == "dragenter" || name == "drag_enter") {
    return WY_EVENT_MASK(WY_EVENT_DRAG_ENTER);
  }
  if (name == "dragover" || name == "drag_over") {
    return WY_EVENT_MASK(WY_EVENT_DRAG_OVER);
  }
  if (name == "dragleave" || name == "drag_leave") {
    return WY_EVENT_MASK(WY_EVENT_DRAG_LEAVE);
  }
  if (name == "theme" || name == "themechange" || name == "theme_changed") {
    return WY_EVENT_MASK(WY_EVENT_THEME_CHANGED);
  }
  return 0;
}

struct Config {
  int width = 800;
  int height = 600;
  /* AUTO prefers GPU with software fallback for windowed contexts and stays on
   * deterministic software for headless contexts. */
  wy_renderer renderer = WY_RENDERER_AUTO;
  wy_present_mode present_mode = WY_PRESENT_MODE_DEFAULT;
  bool allow_software_fallback = true;
  bool headless = false;
  float content_scale = 0.0f;
  uint32_t max_fps = 0;
  uint32_t raster_threads = 0;
  uint8_t max_frames_in_flight = 2;
  const char* gpu_driver = nullptr;
  const char* font_dir = nullptr;
  const char* platform_id = nullptr; /* NULL/"auto" = AUTO order */
  const char* backend_id = nullptr;  /* NULL/"auto" = AUTO order */
  wy_output_color_space output_color_space = WY_OUTPUT_COLOR_SPACE_AUTO;
};

class Document;
class Canvas;

// Framework-owned top-level window. Destroy it before the owning Document; the Document
// destructor also closes any remaining window.
class Window {
 public:
  Window() = default;
  ~Window() {
    if (window_ != nullptr) {
      wy_window_destroy(window_);
    }
  }
  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;
  Window(Window&& other) noexcept : ctx_(other.ctx_), window_(other.window_) {
    other.ctx_ = nullptr;
    other.window_ = nullptr;
  }
  Window& operator=(Window&& other) noexcept {
    if (this != &other) {
      if (window_ != nullptr) {
        wy_window_destroy(window_);
      }
      ctx_ = other.ctx_;
      window_ = other.window_;
      other.ctx_ = nullptr;
      other.window_ = nullptr;
    }
    return *this;
  }

  static Result<Window> create(wy_context* ctx, const wy_window_desc& desc) {
    wy_window* window = nullptr;
    const wy_status status = wy_window_create(ctx, &desc, &window);
    if (status != WY_OK || window == nullptr) {
      return Fail<Window>(status, "failed to create wenyi window");
    }
    Window result;
    result.ctx_ = ctx;
    result.window_ = window;
    return result;
  }

  wy_status show(bool visible = true) { return wy_window_show(window_, visible ? 1 : 0); }
  wy_status hide() { return wy_window_show(window_, 0); }
  wy_status set_title(const char* title) { return wy_window_set_title(window_, title); }
  wy_status resize(int32_t width, int32_t height) {
    return wy_window_resize(window_, width, height);
  }
  wy_status minimize() { return wy_window_minimize(window_); }
  wy_status restore() { return wy_window_restore(window_); }
  wy_status maximize() { return wy_window_maximize(window_); }
  wy_status set_fullscreen(bool fullscreen) {
    return wy_window_set_fullscreen(window_, fullscreen ? 1 : 0);
  }
  wy_status set_page_zoom(float zoom) { return wy_window_set_page_zoom(window_, zoom); }
  wy_status set_pinch_zoom(float zoom) { return wy_window_set_pinch_zoom(window_, zoom); }
  wy_status set_cursor(wy_cursor_shape shape) {
    return wy_window_set_cursor(window_, static_cast<int32_t>(shape));
  }
  wy_status set_pointer_capture(bool enabled) {
    return wy_window_set_pointer_capture(window_, enabled ? 1 : 0);
  }
  wy_status set_a11y_enabled(bool enabled) {
    return wy_window_set_a11y_enabled(window_, enabled ? 1 : 0);
  }
  wy_status open_file_dialog(const wy_file_dialog_desc& desc, wy_file_dialog_fn fn, void* user) {
    return wy_window_open_file_dialog(window_, &desc, fn, user);
  }
  wy_status save_file_dialog(const wy_file_dialog_desc& desc, wy_file_dialog_fn fn, void* user) {
    return wy_window_save_file_dialog(window_, &desc, fn, user);
  }
  wy_status show_message_dialog(const wy_message_dialog_desc& desc, int32_t* out_button) {
    return wy_window_show_message_dialog(window_, &desc, out_button);
  }
  wy_status metrics(wy_window_metrics* out) const {
    return wy_window_get_metrics(window_, out, static_cast<uint32_t>(sizeof(wy_window_metrics)));
  }
  wy_status display(wy_display_info* out) const { return wy_window_get_display(window_, out); }
  wy_status poll_event(wy_window_event* out) const { return wy_window_poll_event(window_, out); }
  wy_status pump_events(wy_window_event_fn fn, void* user) const {
    return wy_window_pump_events(window_, fn, user);
  }
  // Window-scoped scene. The first window aliases the Document context; later
  // windows return a scene view that shares the application runtime.
  wy_context* context() const { return wy_window_context(window_); }
  wy_node root() const { return wy_window_root(window_); }
  wy_frame_id commit(uint32_t flags = WY_COMMIT_NONE) const {
    return wy_window_commit(window_, flags);
  }
  wy_status run(double dt = 0.0) const { return wy_window_frame(window_, dt); }
  void request_frame() const { wy_window_request_frame(window_); }
  bool needs_frame() const { return wy_window_needs_frame(window_) != 0; }
  wy_status present() const { return wy_window_present(window_); }
  wy_status capture(wy_image** out) const { return wy_window_capture(window_, out); }
  wy_status capture_bmp(const char* path) const { return wy_window_capture_bmp(window_, path); }
  wy_status scale_info(wy_scale_info* out) const { return wy_window_get_scale_info(window_, out); }
  wy_status frame_stats(wy_frame_stats* out) const {
    return wy_window_get_frame_stats(window_, out);
  }
  wy_status present_stats(wy_present_stats* out) const {
    return wy_window_get_present_stats(window_, out);
  }
  uint32_t damage_rects(wy_rect* out, uint32_t capacity) const {
    return wy_window_get_damage_rects(window_, out, capacity);
  }
  wy_status dump_tree(wy_buffer** out) const { return wy_window_dump_tree(window_, out); }
  wy_status dump_tree_ex(const wy_tree_dump_desc& desc, wy_buffer** out) const {
    return wy_window_dump_tree_ex(window_, &desc, out);
  }
  wy_status dump_display_list(wy_buffer** out) const {
    return wy_window_dump_display_list(window_, out);
  }
  wy_status dump_a11y(wy_buffer** out) const { return wy_window_dump_a11y(window_, out); }
  wy_status set_custom_chrome(bool enabled) {
    return wy_window_set_custom_chrome(window_, enabled ? 1 : 0);
  }
  bool custom_chrome() const { return wy_window_get_custom_chrome(window_) != 0; }
  wy_status set_chrome_metrics(const wy_window_chrome_metrics& metrics) {
    return wy_window_set_chrome_metrics(window_, &metrics);
  }
  wy_status hit_test_chrome(float x, float y, wy_window_chrome_region* out) const {
    int32_t region = WY_WINDOW_CHROME_CLIENT;
    const wy_status status = wy_window_hit_test_chrome(window_, x, y, &region);
    if (out != nullptr) {
      *out = static_cast<wy_window_chrome_region>(region);
    }
    return status;
  }
  wy_status begin_drag() { return wy_window_begin_drag(window_); }
  wy_status show_system_menu(int32_t x, int32_t y) {
    return wy_window_show_system_menu(window_, x, y);
  }
  wy_status request_close() { return wy_window_request_close(window_); }
  wy_status focus() { return wy_window_focus(window_); }
  wy_status raise() { return wy_window_raise(window_); }
  wy_status set_parent(Window* parent) {
    return wy_window_set_parent(window_, parent == nullptr ? nullptr : parent->window_);
  }
  wy_status set_modal(bool modal) { return wy_window_set_modal(window_, modal ? 1 : 0); }
  wy_status query_present_mode(wy_present_mode mode, bool* supported) const {
    uint8_t value = 0;
    const wy_status status =
        wy_window_query_present_mode(window_, static_cast<int32_t>(mode), &value);
    if (supported != nullptr) {
      *supported = value != 0;
    }
    return status;
  }
  wy_status present_mode(wy_present_mode* out) const {
    int32_t value = WY_PRESENT_MODE_DEFAULT;
    const wy_status status = wy_window_get_present_mode(window_, &value);
    if (out != nullptr) {
      *out = static_cast<wy_present_mode>(value);
    }
    return status;
  }
  explicit operator bool() const { return window_ != nullptr; }

 private:
  wy_context* ctx_ = nullptr;
  wy_window* window_ = nullptr;
};

class Style {
 public:
  Style() { wy_style_init(&value_, sizeof(value_)); }

  Style& width(float px) {
    SetLength(&value_.width, WY_LENGTH_PX, px);
    return *this;
  }
  Style& height(float px) {
    SetLength(&value_.height, WY_LENGTH_PX, px);
    return *this;
  }
  Style& min_width(float px) {
    SetLength(&value_.min_width, WY_LENGTH_PX, px);
    return *this;
  }
  Style& max_width(float px) {
    SetLength(&value_.max_width, WY_LENGTH_PX, px);
    return *this;
  }
  Style& min_height(float px) {
    SetLength(&value_.min_height, WY_LENGTH_PX, px);
    return *this;
  }
  Style& max_height(float px) {
    SetLength(&value_.max_height, WY_LENGTH_PX, px);
    return *this;
  }
  Style& width_percent(float percent) {
    SetLength(&value_.width, WY_LENGTH_PERCENT, percent);
    return *this;
  }
  Style& height_percent(float percent) {
    SetLength(&value_.height, WY_LENGTH_PERCENT, percent);
    return *this;
  }
  Style& left(float px) {
    SetLength(&value_.left, WY_LENGTH_PX, px);
    return *this;
  }
  Style& top(float px) {
    SetLength(&value_.top, WY_LENGTH_PX, px);
    return *this;
  }
  Style& right(float px) {
    SetLength(&value_.right, WY_LENGTH_PX, px);
    return *this;
  }
  Style& bottom(float px) {
    SetLength(&value_.bottom, WY_LENGTH_PX, px);
    return *this;
  }
  Style& padding(float all) {
    for (float& value : value_.padding) {
      value = all;
    }
    return *this;
  }
  Style& padding(float top, float right, float bottom, float left) {
    value_.padding[0] = top;
    value_.padding[1] = right;
    value_.padding[2] = bottom;
    value_.padding[3] = left;
    return *this;
  }
  Style& margin(float all) {
    for (float& value : value_.margin) {
      value = all;
    }
    return *this;
  }
  Style& margin(float top, float right, float bottom, float left) {
    value_.margin[0] = top;
    value_.margin[1] = right;
    value_.margin[2] = bottom;
    value_.margin[3] = left;
    return *this;
  }
  Style& gap(float value) {
    value_.gap = value;
    return *this;
  }
  Style& background(uint32_t rgba) {
    value_.background = Color(rgba);
    return *this;
  }
  Style& direction(wy_display display) {
    value_.display = display;
    return *this;
  }
  Style& display(wy_display display) {
    value_.display = display;
    return *this;
  }
  Style& flex_grow(float value) {
    value_.flex_grow = value;
    return *this;
  }
  Style& flex_shrink(float value) {
    value_.flex_shrink = value;
    return *this;
  }
  Style& flex_basis(float px) {
    SetLength(&value_.flex_basis, WY_LENGTH_PX, px);
    return *this;
  }
  Style& align_items(wy_align value) {
    value_.align_items = value;
    return *this;
  }
  Style& align_self(wy_align value) {
    value_.align_self = value;
    return *this;
  }
  Style& justify_content(wy_justify value) {
    value_.justify_content = value;
    return *this;
  }
  Style& opacity(float value) {
    value_.opacity = value;
    return *this;
  }
  Style& border_radius(float value) {
    for (float& radius : value_.border_radius) {
      radius = value;
    }
    return *this;
  }
  Style& border_width(float value) {
    for (float& width : value_.border_width) {
      width = value;
    }
    return *this;
  }
  Style& border_color(uint32_t rgba) {
    value_.border_color = Color(rgba);
    return *this;
  }
  Style& border_color_top(uint32_t rgba) {
    value_.border_colors[0] = Color(rgba);
    return *this;
  }
  Style& border_color_right(uint32_t rgba) {
    value_.border_colors[1] = Color(rgba);
    return *this;
  }
  Style& border_color_bottom(uint32_t rgba) {
    value_.border_colors[2] = Color(rgba);
    return *this;
  }
  Style& border_color_left(uint32_t rgba) {
    value_.border_colors[3] = Color(rgba);
    return *this;
  }
  Style& box_sizing(wy_box_sizing value) {
    value_.box_sizing = value;
    return *this;
  }
  Style& position(wy_position value) {
    value_.position = value;
    return *this;
  }
  Style& z_index(int value) {
    value_.z_index = value;
    return *this;
  }
  Style& overflow(wy_overflow value) {
    value_.overflow_x = value;
    value_.overflow_y = value;
    return *this;
  }
  Style& cursor(wy_cursor_shape shape) {
    value_.cursor = static_cast<int32_t>(shape);
    return *this;
  }
  Style& blend_mode(wy_blend_mode value) {
    value_.blend_mode = static_cast<int32_t>(value);
    return *this;
  }
  Style& blur(float radius) {
    value_.blur_radius = radius;
    return *this;
  }
  Style& shadow(float offset_x, float offset_y, float blur, uint32_t rgba) {
    value_.shadow_offset_x = offset_x;
    value_.shadow_offset_y = offset_y;
    value_.shadow_blur = blur;
    value_.shadow_color = Color(rgba);
    return *this;
  }
  Style& ambient_shadow(float offset_x, float offset_y, float blur, uint32_t rgba) {
    value_.shadow_ambient_offset_x = offset_x;
    value_.shadow_ambient_offset_y = offset_y;
    value_.shadow_ambient_blur = blur;
    value_.shadow_ambient_color = Color(rgba);
    return *this;
  }
  Style& transform(const float transform[6]) {
    for (int index = 0; index < 6; ++index) {
      value_.transform[index] = transform[index];
    }
    return *this;
  }
  Style& transition(uint32_t properties, uint32_t duration_ms, int32_t easing = 0) {
    value_.transition_properties = properties;
    value_.transition_duration_ms = duration_ms;
    value_.transition_easing = easing;
    return *this;
  }
  Style& transition_delay(uint32_t delay_ms) {
    value_.transition_delay_ms = delay_ms;
    return *this;
  }
  Style& transition_ignore_reduced_motion(bool ignore = true) {
    if (ignore) {
      value_.transition_flags |= WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION;
    } else {
      value_.transition_flags &= ~WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION;
    }
    return *this;
  }

  const wy_style& raw() const { return value_; }
  wy_style& raw() { return value_; }

 private:
  static void SetLength(wy_length* length, wy_length_kind kind, float value) {
    length->kind = static_cast<int32_t>(kind);
    length->value = value;
  }

  wy_style value_ = {};
};

class TextStyle {
 public:
  TextStyle() { wy_text_style_init(&value_); }

  TextStyle& size(float value) {
    value_.size = value;
    return *this;
  }
  TextStyle& line_height(float value) {
    value_.line_height = value;
    return *this;
  }
  TextStyle& color(uint32_t rgba) {
    value_.color = Color(rgba);
    return *this;
  }
  TextStyle& align(int value) {
    value_.align = value;
    return *this;
  }
  TextStyle& wrap(int value) {
    value_.wrap = value;
    return *this;
  }
  TextStyle& letter_spacing(float value) {
    value_.letter_spacing = value;
    return *this;
  }
  TextStyle& font(wy_font value) {
    value_.font = value;
    return *this;
  }
  TextStyle& family(std::string_view value) {
    const size_t length =
        value.size() < WY_FONT_FAMILY_MAX - 1 ? value.size() : WY_FONT_FAMILY_MAX - 1;
    for (char& slot : value_.font_family) {
      slot = '\0';
    }
    for (size_t index = 0; index < length; ++index) {
      value_.font_family[index] = value.data()[index];
    }
    return *this;
  }
  TextStyle& weight(int32_t value) {
    value_.font_weight = value;
    return *this;
  }
  TextStyle& style(wy_font_style value) {
    value_.font_style = static_cast<int32_t>(value);
    return *this;
  }

  const wy_text_style& raw() const { return value_; }
  wy_text_style& raw() { return value_; }

 private:
  wy_text_style value_ = {};
};

class Element {
 public:
  Element() = default;
  Element(wy_context* ctx, wy_node id) : ctx_(ctx), id_(id) {}

  wy_node id() const { return id_; }
  bool valid() const { return ctx_ != nullptr && id_ != 0; }
  explicit operator bool() const { return valid(); }

  Element& set_style(const Style& style) {
    if (valid()) {
      wy_node_set_style(ctx_, id_, &style.raw());
    }
    return *this;
  }
  Element& set_text(std::string_view text) {
    if (valid()) {
      wy_node_set_text(ctx_, id_, text.data(), static_cast<uint32_t>(text.size()));
    }
    return *this;
  }
  Element& set_text_style(const TextStyle& style) {
    if (valid()) {
      wy_node_set_text_style(ctx_, id_, &style.raw());
    }
    return *this;
  }
  Element& set_visible(bool visible) {
    if (valid()) {
      wy_node_set_visible(ctx_, id_, visible ? 1 : 0);
    }
    return *this;
  }
  Element& set_enabled(bool enabled) {
    if (valid()) {
      wy_node_set_enabled(ctx_, id_, enabled ? 1 : 0);
    }
    return *this;
  }
  Element& set_focus(bool focused) {
    if (valid()) {
      wy_node_set_focus(ctx_, id_, focused ? 1 : 0);
    }
    return *this;
  }
  Element& on(uint32_t event_mask, wy_event_fn fn, void* user = nullptr) {
    if (valid()) {
      wy_node_on_event(ctx_, id_, event_mask, fn, user);
    }
    return *this;
  }
  // Browser-friendly event name route over the same hooks. Unknown names are
  // ignored. "click" maps to the pointer-up mask because the platform emits
  // the release event; use "pointerdown"/"pointerup" for explicit edges.
  Element& on(std::string_view event_name, wy_event_fn fn, void* user = nullptr) {
    const uint32_t event_mask = EventMask(event_name);
    if (valid() && event_mask != 0) {
      wy_node_on_event(ctx_, id_, event_mask, fn, user);
    }
    return *this;
  }
  Element& set_a11y(int32_t role, const char* name = nullptr, const char* description = nullptr,
                    uint32_t flags = 0, float value_now = 0.0f, float value_min = 0.0f,
                    float value_max = 0.0f) {
    if (valid()) {
      wy_a11y_info info = {};
      wy_a11y_info_init(&info);
      info.role = role;
      info.flags = flags;
      info.name = name;
      info.description = description;
      info.value_now = value_now;
      info.value_min = value_min;
      info.value_max = value_max;
      wy_node_set_a11y(ctx_, id_, &info);
    }
    return *this;
  }
  Element& set_debug_name(const char* name) {
    if (valid()) {
      wy_node_set_debug_name(ctx_, id_, name);
    }
    return *this;
  }
  Element& set_lazy(wy_lazy_policy policy, float margin = 0.0f) {
    if (valid()) {
      wy_node_set_lazy(ctx_, id_, policy, margin);
    }
    return *this;
  }
  Element& set_estimated_size(float width, float height) {
    if (valid()) {
      wy_node_set_estimated_size(ctx_, id_, width, height);
    }
    return *this;
  }
  wy_rect layout() const { return valid() ? wy_node_get_layout(ctx_, id_) : wy_rect{}; }
  bool is_visible() const { return valid() && wy_node_is_visible(ctx_, id_) != 0; }
  void destroy() {
    if (valid()) {
      wy_node_destroy(ctx_, id_);
      id_ = 0;
    }
  }

  wy_context* context() const { return ctx_; }

 private:
  wy_context* ctx_ = nullptr;
  wy_node id_ = 0;
};

class Canvas {
 public:
  Canvas() = default;
  Canvas(wy_context* ctx, wy_node node) : ctx_(ctx), node_(node) {}
  ~Canvas() {
    if (canvas_ != nullptr) {
      wy_canvas_end(canvas_);
    }
  }
  Canvas(const Canvas&) = delete;
  Canvas& operator=(const Canvas&) = delete;
  Canvas(Canvas&& other) noexcept : ctx_(other.ctx_), node_(other.node_), canvas_(other.canvas_) {
    other.canvas_ = nullptr;
  }
  Canvas& operator=(Canvas&& other) noexcept {
    if (this != &other) {
      if (canvas_ != nullptr) {
        wy_canvas_end(canvas_);
      }
      ctx_ = other.ctx_;
      node_ = other.node_;
      canvas_ = other.canvas_;
      other.canvas_ = nullptr;
    }
    return *this;
  }

  bool begin() {
    if (canvas_ == nullptr) {
      canvas_ = wy_canvas_begin(ctx_, node_);
    }
    return canvas_ != nullptr;
  }
  wy_status end() {
    if (canvas_ == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    wy_status status = wy_canvas_end(canvas_);
    canvas_ = nullptr;
    return status;
  }

  wy_status save() { return canvas_ == nullptr ? WY_ERR_INVALID_STATE : wy_canvas_save(canvas_); }
  wy_status restore() {
    return canvas_ == nullptr ? WY_ERR_INVALID_STATE : wy_canvas_restore(canvas_);
  }
  Canvas& set_transform(const float transform[6]) {
    if (canvas_ != nullptr) wy_canvas_set_transform(canvas_, transform);
    return *this;
  }
  Canvas& concat_transform(const float transform[6]) {
    if (canvas_ != nullptr) wy_canvas_concat_transform(canvas_, transform);
    return *this;
  }
  Canvas& translate(float x, float y) {
    if (canvas_ != nullptr) wy_canvas_translate(canvas_, x, y);
    return *this;
  }
  Canvas& scale(float sx, float sy) {
    if (canvas_ != nullptr) wy_canvas_scale(canvas_, sx, sy);
    return *this;
  }
  Canvas& rotate(float radians) {
    if (canvas_ != nullptr) wy_canvas_rotate(canvas_, radians);
    return *this;
  }
  Canvas& set_opacity(float opacity) {
    if (canvas_ != nullptr) wy_canvas_set_opacity(canvas_, opacity);
    return *this;
  }
  Canvas& set_blend(wy_blend_mode mode) {
    if (canvas_ != nullptr) wy_canvas_set_blend(canvas_, mode);
    return *this;
  }
  Canvas& set_blur(float radius) {
    if (canvas_ != nullptr) wy_canvas_set_blur(canvas_, radius);
    return *this;
  }
  Canvas& set_shadow(float offset_x, float offset_y, float blur, uint32_t rgba) {
    if (canvas_ != nullptr) {
      wy_canvas_set_shadow(canvas_, offset_x, offset_y, blur, Color(rgba));
    }
    return *this;
  }

  Canvas& begin_path() {
    if (canvas_ != nullptr) wy_canvas_begin_path(canvas_);
    return *this;
  }
  Canvas& move_to(float x, float y) {
    if (canvas_ != nullptr) wy_canvas_move_to(canvas_, x, y);
    return *this;
  }
  Canvas& line_to(float x, float y) {
    if (canvas_ != nullptr) wy_canvas_line_to(canvas_, x, y);
    return *this;
  }
  Canvas& quad_to(float cx, float cy, float x, float y) {
    if (canvas_ != nullptr) wy_canvas_quad_to(canvas_, cx, cy, x, y);
    return *this;
  }
  Canvas& cubic_to(float c1x, float c1y, float c2x, float c2y, float x, float y) {
    if (canvas_ != nullptr) wy_canvas_cubic_to(canvas_, c1x, c1y, c2x, c2y, x, y);
    return *this;
  }
  Canvas& close() {
    if (canvas_ != nullptr) wy_canvas_close(canvas_);
    return *this;
  }
  Canvas& rect(wy_rect rect, float radius = 0.0f) {
    if (canvas_ != nullptr) wy_canvas_rect(canvas_, rect, radius, radius);
    return *this;
  }
  Canvas& rect(wy_rect rect, float radius_x, float radius_y) {
    if (canvas_ != nullptr) wy_canvas_rect(canvas_, rect, radius_x, radius_y);
    return *this;
  }
  Canvas& circle(float cx, float cy, float r) {
    if (canvas_ != nullptr) wy_canvas_circle(canvas_, cx, cy, r);
    return *this;
  }
  Canvas& circle(wy_point center, float r) { return circle(center.x, center.y, r); }
  Canvas& ellipse(float cx, float cy, float rx, float ry) {
    if (canvas_ != nullptr) wy_canvas_ellipse(canvas_, cx, cy, rx, ry);
    return *this;
  }
  Canvas& ellipse(wy_point center, float rx, float ry) {
    return ellipse(center.x, center.y, rx, ry);
  }
  Canvas& fill(uint32_t rgba, wy_fill_rule rule = WY_FILL_NONZERO) {
    if (canvas_ != nullptr) wy_canvas_fill(canvas_, Color(rgba), rule);
    return *this;
  }
  Canvas& fill_gradient(const wy_gradient& gradient, wy_fill_rule rule = WY_FILL_NONZERO) {
    if (canvas_ != nullptr) wy_canvas_fill_gradient(canvas_, &gradient, rule);
    return *this;
  }
  Canvas& draw_image(wy_texture texture, wy_rect dst, wy_rect src, uint32_t tint = 0xffffffff,
                     wy_image_filter filter = WY_IMAGE_LINEAR) {
    if (canvas_ != nullptr) {
      wy_canvas_draw_image(canvas_, texture, dst, src, Color(tint), filter);
    }
    return *this;
  }
  Canvas& draw_image_nine(wy_texture texture, wy_rect dst, wy_rect src, wy_insets insets,
                          uint32_t tint = 0xffffffff, wy_image_filter filter = WY_IMAGE_LINEAR) {
    if (canvas_ != nullptr) {
      wy_canvas_draw_image_nine(canvas_, texture, dst, src, insets, Color(tint), filter);
    }
    return *this;
  }
  Canvas& draw_text(std::string_view text, wy_point position, const TextStyle& style = {}) {
    if (canvas_ != nullptr) {
      wy_canvas_draw_text(canvas_, text.data(), static_cast<uint32_t>(text.size()), position,
                          &style.raw());
    }
    return *this;
  }
  Canvas& stroke(const wy_stroke& stroke) {
    if (canvas_ != nullptr) wy_canvas_stroke(canvas_, &stroke);
    return *this;
  }
  Canvas& stroke(float width, uint32_t rgba, wy_stroke_cap cap = WY_CAP_BUTT,
                 wy_stroke_join join = WY_JOIN_MITER) {
    wy_stroke value = {};
    value.struct_size = sizeof(value);
    value.width = width;
    value.color = Color(rgba);
    value.cap = static_cast<int32_t>(cap);
    value.join = static_cast<int32_t>(join);
    value.miter_limit = 4.0f;
    return stroke(value);
  }
  Canvas& clip(wy_fill_rule rule = WY_FILL_NONZERO) {
    if (canvas_ != nullptr) wy_canvas_clip(canvas_, rule);
    return *this;
  }

 private:
  wy_context* ctx_ = nullptr;
  wy_node node_ = 0;
  wy_canvas* canvas_ = nullptr;
};

// Owns a C ABI output buffer and exposes its UTF-8 bytes.
class Buffer {
 public:
  Buffer() = default;
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
  Buffer(Buffer&& other) noexcept : buffer_(other.buffer_) { other.buffer_ = nullptr; }
  Buffer& operator=(Buffer&& other) noexcept {
    if (this != &other) {
      wy_buffer_release(buffer_);
      buffer_ = other.buffer_;
      other.buffer_ = nullptr;
    }
    return *this;
  }
  ~Buffer() { wy_buffer_release(buffer_); }

  std::string_view text() const {
    if (buffer_ == nullptr) {
      return {};
    }
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer_, &size);
    return data == nullptr ? std::string_view{} : std::string_view(data, size);
  }
  explicit operator bool() const { return buffer_ != nullptr; }

 private:
  friend class Document;
  explicit Buffer(wy_buffer* buffer) : buffer_(buffer) {}
  wy_buffer* buffer_ = nullptr;
};

class Surface {
 public:
  Surface() = default;
  ~Surface() {
    if (surface_ != nullptr) {
      wy_surface_destroy(surface_);
    }
  }
  Surface(const Surface&) = delete;
  Surface& operator=(const Surface&) = delete;
  Surface(Surface&& other) noexcept : ctx_(other.ctx_), surface_(other.surface_) {
    other.ctx_ = nullptr;
    other.surface_ = nullptr;
  }
  Surface& operator=(Surface&& other) noexcept {
    if (this != &other) {
      if (surface_ != nullptr) {
        wy_surface_destroy(surface_);
      }
      ctx_ = other.ctx_;
      surface_ = other.surface_;
      other.ctx_ = nullptr;
      other.surface_ = nullptr;
    }
    return *this;
  }

  static Result<Surface> create(wy_context* ctx, const wy_surface_desc& desc) {
    wy_surface* surface = wy_surface_create(ctx, &desc);
    if (surface == nullptr) {
      return Fail<Surface>(WY_ERR_INVALID_STATE, "failed to create wenyi surface");
    }
    Surface result;
    result.ctx_ = ctx;
    result.surface_ = surface;
    return result;
  }

  wy_status resize(int32_t width, int32_t height) {
    return wy_surface_resize(surface_, width, height);
  }
  wy_status present() { return wy_present(ctx_, surface_); }
  wy_status query_present_mode(wy_present_mode mode, bool* supported) const {
    uint8_t value = 0;
    const wy_status status =
        wy_surface_query_present_mode(surface_, static_cast<int32_t>(mode), &value);
    if (supported != nullptr) {
      *supported = value != 0;
    }
    return status;
  }
  wy_status present_mode(wy_present_mode* out) const {
    int32_t value = WY_PRESENT_MODE_DEFAULT;
    const wy_status status = wy_surface_get_present_mode(surface_, &value);
    if (out != nullptr) {
      *out = static_cast<wy_present_mode>(value);
    }
    return status;
  }
  explicit operator bool() const { return surface_ != nullptr; }

 private:
  wy_context* ctx_ = nullptr;
  wy_surface* surface_ = nullptr;
};

class Document {
 public:
  ~Document() {
    if (ctx_ != nullptr) {
      wy_context_destroy(ctx_);
    }
  }
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;
  Document(Document&& other) noexcept : ctx_(other.ctx_) { other.ctx_ = nullptr; }
  Document& operator=(Document&& other) noexcept {
    if (this != &other) {
      if (ctx_ != nullptr) {
        wy_context_destroy(ctx_);
      }
      ctx_ = other.ctx_;
      other.ctx_ = nullptr;
    }
    return *this;
  }

  static Result<Document> create(const Config& config) {
    wy_config raw = {};
    wy_config_init(&raw);
    raw.width = config.width;
    raw.height = config.height;
    raw.renderer = config.renderer;
    raw.present_mode = static_cast<int32_t>(config.present_mode);
    raw.allow_software_fallback = config.allow_software_fallback ? 1 : 0;
    raw.headless = config.headless ? 1 : 0;
    raw.content_scale = config.content_scale;
    raw.max_fps = config.max_fps;
    raw.raster_threads = config.raster_threads;
    raw.max_frames_in_flight = config.max_frames_in_flight;
    raw.gpu_driver = config.gpu_driver;
    raw.font_dir = config.font_dir;
    raw.platform_id = config.platform_id;
    raw.backend_id = config.backend_id;
    raw.output_color_space = static_cast<int32_t>(config.output_color_space);

    wy_context* ctx = nullptr;
    const wy_status status = wy_context_create_ex(&raw, &ctx);
    if (status != WY_OK || ctx == nullptr) {
      return Fail<Document>(status != WY_OK ? status : WY_ERR_INVALID_STATE,
                            "failed to create wenyi context");
    }
    Document document;
    document.ctx_ = ctx;
    return document;
  }

  struct CanvasDesc {
    Style style;
  };

  wy_context* context() const { return ctx_; }
  Element root() const { return Element(ctx_, wy_context_root(ctx_)); }

  Element div(Element parent, const Style& style = {}) const {
    return Element(ctx_, wy_box_create(ctx_, parent.id(), &style.raw()));
  }
  Element span(Element parent, std::string_view text, const TextStyle& style = {}) const {
    return Element(ctx_, wy_text_create(ctx_, parent.id(), text.data(),
                                        static_cast<uint32_t>(text.size()), &style.raw()));
  }
  Canvas canvas(Element parent, const CanvasDesc& desc = {}) const {
    wy_canvas_desc raw = {};
    wy_canvas_desc_init(&raw, sizeof(raw));
    raw.style = desc.style.raw();
    return Canvas(ctx_, wy_canvas_create(ctx_, parent.id(), &raw));
  }
  wy_frame_id commit(uint32_t flags = WY_COMMIT_NONE) const {
    return wy_context_commit(ctx_, flags);
  }
  Result<Window> create_window(const wy_window_desc& desc) const {
    return Window::create(ctx_, desc);
  }
  uint32_t window_count() const { return wy_context_get_window_count(ctx_); }
  wy_window* window_at(uint32_t index) const { return wy_context_get_window(ctx_, index); }
  void request_quit() const { wy_context_request_quit(ctx_); }
  bool should_quit() const { return wy_context_should_quit(ctx_) != 0; }
  uint32_t display_count() const { return wy_context_get_display_count(ctx_); }
  wy_status display_info(uint32_t index, wy_display_info* out) const {
    return wy_context_get_display_info(ctx_, index, out);
  }
  wy_status present() const { return wy_context_present(ctx_); }
  wy_status resize(int32_t logical_width, int32_t logical_height, int32_t pixel_width,
                   int32_t pixel_height, float content_scale = 0.0f) const {
    return wy_context_resize(ctx_, logical_width, logical_height, pixel_width, pixel_height,
                             content_scale);
  }
  wy_status set_page_zoom(float zoom) const { return wy_context_set_page_zoom(ctx_, zoom); }
  float page_zoom() const { return wy_context_get_page_zoom(ctx_); }
  wy_status set_pinch_zoom(float zoom) const { return wy_context_set_pinch_zoom(ctx_, zoom); }
  float pinch_zoom() const { return wy_context_get_pinch_zoom(ctx_); }
  wy_status scale_info(wy_scale_info* out) const { return wy_context_get_scale_info(ctx_, out); }
  wy_status frame(double dt) const { return wy_context_frame(ctx_, dt); }
  void request_frame() const { wy_context_request_frame(ctx_); }
  wy_status run() const { return wy_context_run(ctx_); }
  wy_status wait_idle(uint32_t timeout_ms = 0) const {
    return wy_context_wait_idle(ctx_, timeout_ms);
  }

  Result<Buffer> dump_tree() const {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_tree(ctx_, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Fail<Buffer>(status, "failed to dump tree");
    }
    return Buffer(buffer);
  }
  Result<Buffer> dump_tree_ex(const wy_tree_dump_desc& desc) const {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_tree_ex(ctx_, &desc, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Fail<Buffer>(status, "failed to dump tree");
    }
    return Buffer(buffer);
  }
  wy_status system_theme(wy_system_theme* out) const {
    if (out == nullptr) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    wy_system_theme_init(out);
    return wy_context_get_system_theme(ctx_, out);
  }
  Result<Buffer> dump_font_provider() const {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_font_provider(ctx_, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Fail<Buffer>(status, "failed to dump font provider");
    }
    return Buffer(buffer);
  }
  Result<Buffer> dump_display_list() const {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_display_list(ctx_, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Fail<Buffer>(status, "failed to dump display list");
    }
    return Buffer(buffer);
  }
  Result<Buffer> dump_a11y() const {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_a11y(ctx_, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Fail<Buffer>(status, "failed to dump accessibility tree");
    }
    return Buffer(buffer);
  }

  wy_font default_font() const { return wy_font_default(ctx_); }
  wy_font load_font(const void* data, uint64_t size) const {
    return wy_font_load(ctx_, data, size);
  }
  void release_font(wy_font font) const { wy_font_release(ctx_, font); }

  wy_status capture_bmp(const char* path) const { return wy_context_capture_bmp(ctx_, path); }
  wy_status inject_pointer(int32_t type, float x, float y, uint32_t button = 0) const {
    return wy_context_inject_pointer(ctx_, type, x, y, button);
  }
  wy_status inject_pointer_ex(int32_t type, float x, float y, uint32_t button, int32_t pointer_type,
                              int32_t pointer_id, float pressure = 0.0f) const {
    return wy_context_inject_pointer_ex(ctx_, type, x, y, button, pointer_type, pointer_id,
                                        pressure);
  }
  wy_status inject_key(int32_t type, int32_t key, uint32_t modifiers = 0) const {
    return wy_context_inject_key(ctx_, type, key, modifiers);
  }
  wy_status focus_next(int32_t direction = 1) const {
    return wy_context_focus_next(ctx_, direction);
  }
  wy_status a11y_action(wy_node node, int32_t action, float value = 0.0f) const {
    return wy_context_a11y_action(ctx_, node, action, value);
  }
  wy_status inject_text(const char* utf8, uint32_t len) const {
    return wy_context_inject_text(ctx_, utf8, len);
  }
  wy_status inject_text_editing(const char* utf8, uint32_t len, int32_t selection_start,
                                int32_t selection_end, int32_t composition_start,
                                int32_t composition_end) const {
    return wy_context_inject_text_editing(ctx_, utf8, len, selection_start, selection_end,
                                          composition_start, composition_end);
  }
  wy_status inject_text_candidates(const char* const* candidates, uint32_t candidate_count,
                                   int32_t selected_candidate) const {
    return wy_context_inject_text_candidates(ctx_, candidates, candidate_count, selected_candidate);
  }
  wy_status set_ime_area(wy_rect rect, float caret_x) const {
    return wy_context_set_ime_area(ctx_, rect, caret_x);
  }
  wy_status clipboard_write_text(std::string_view text) const {
    return wy_context_clipboard_write_text(ctx_, text.data(), static_cast<uint32_t>(text.size()));
  }
  Result<Buffer> clipboard_read_text() const {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_clipboard_read_text(ctx_, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Fail<Buffer>(status, "failed to read the system clipboard");
    }
    return Buffer(buffer);
  }
  wy_status inject_file_drop(const char* const* paths, uint32_t path_count, const char* utf8,
                             uint32_t utf8_len, float x, float y) const {
    return wy_context_inject_file_drop(ctx_, paths, path_count, utf8, utf8_len, x, y);
  }
  wy_status poll_events() const { return wy_context_poll_events(ctx_); }
  wy_status inject_wheel(float x, float y, float dx, float dy, uint32_t modifiers = 0) const {
    return wy_context_inject_wheel(ctx_, x, y, dx, dy, modifiers);
  }
  wy_status replay_events(const char* path) const { return wy_context_replay_events(ctx_, path); }
  void clear_events() const { wy_context_clear_events(ctx_); }
  Result<Buffer> dump_events() const {
    wy_buffer* buffer = nullptr;
    const wy_status status = wy_context_dump_events(ctx_, &buffer);
    if (status != WY_OK || buffer == nullptr) {
      return Fail<Buffer>(status, "failed to dump events");
    }
    return Buffer(buffer);
  }
  void set_debug_flags(uint32_t flags) const { wy_context_set_debug_flags(ctx_, flags); }
  uint32_t debug_flags() const { return wy_context_get_debug_flags(ctx_); }

  wy_frame_stats stats() const {
    wy_frame_stats stats = {};
    wy_context_get_frame_stats(ctx_, &stats);
    return stats;
  }

  wy_present_stats present_stats() const {
    wy_present_stats stats = {};
    wy_present_stats_init(&stats);
    wy_context_get_present_stats(ctx_, &stats);
    return stats;
  }

  std::vector<wy_rect> damage_rects() const {
    const uint32_t count = wy_context_get_damage_rects(ctx_, nullptr, 0);
    std::vector<wy_rect> rects(count);
    if (count > 0) {
      wy_context_get_damage_rects(ctx_, rects.data(), count);
    }
    return rects;
  }

  std::string_view last_error() const {
    const char* error = wy_context_last_error(ctx_);
    return error == nullptr ? std::string_view{} : std::string_view(error);
  }

 private:
  Document() = default;
  wy_context* ctx_ = nullptr;
};

inline wy_status text_caret_at(wy_context* ctx, std::string_view text, const TextStyle& style,
                               float max_width, int32_t wrap, int32_t byte_offset,
                               wy_text_caret* out) {
  return wy_text_caret_at(ctx, text.data(), static_cast<uint32_t>(text.size()), &style.raw(),
                          max_width, wrap, byte_offset, out);
}

inline wy_status text_offset_at(wy_context* ctx, std::string_view text, const TextStyle& style,
                                float max_width, int32_t wrap, float x, float y,
                                int32_t* out_byte_offset) {
  return wy_text_offset_at(ctx, text.data(), static_cast<uint32_t>(text.size()), &style.raw(),
                           max_width, wrap, x, y, out_byte_offset);
}

inline wy_status text_measure(wy_context* ctx, std::string_view text, const TextStyle& style,
                              float max_width, int32_t wrap, wy_text_metrics* out) {
  return wy_text_measure(ctx, text.data(), static_cast<uint32_t>(text.size()), &style.raw(),
                         max_width, wrap, out);
}

// Lowercase element factories over one retained scene. They take an existing
// Element so the parent carries its Document context; there is no second tree
// or second event route.
inline Element div(const Element& parent, const Style& style = {}) {
  if (!parent.valid()) {
    return Element{};
  }
  return Element(parent.context(), wy_box_create(parent.context(), parent.id(), &style.raw()));
}

inline Element span(const Element& parent, std::string_view text, const TextStyle& style = {}) {
  if (!parent.valid()) {
    return Element{};
  }
  return Element(parent.context(),
                 wy_text_create(parent.context(), parent.id(), text.data(),
                                static_cast<uint32_t>(text.size()), &style.raw()));
}

inline Canvas canvas(const Element& parent, const Document::CanvasDesc& desc = {}) {
  if (!parent.valid()) {
    return Canvas{};
  }
  wy_canvas_desc raw = {};
  wy_canvas_desc_init(&raw, sizeof(raw));
  raw.style = desc.style.raw();
  return Canvas(parent.context(), wy_canvas_create(parent.context(), parent.id(), &raw));
}

}  // namespace wy

#if defined(WY_HAS_STD_EXPECTED)
#undef WY_HAS_STD_EXPECTED
#endif
