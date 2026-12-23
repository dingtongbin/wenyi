// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <new>
#include <string>
#include <utility>

#include "adapters/chrome_hit_test.h"
#include "adapters/platform_adapter.h"
#include "core/component_runtime.h"
#include "core/events_internal.h"
#include "core/internal.h"
#include "core/window_internal.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_diagnostics.h"

#undef wy_window_desc_init
#undef wy_window_get_metrics

namespace wenyi {
namespace {

constexpr int32_t kMaxWindowDimension = 8192;
constexpr int32_t kWindowDecorationMarginX = 32;
constexpr int32_t kWindowDecorationMarginY = 48;
constexpr uint64_t kContentInsetsPollIntervalNs = 100u * 1000u * 1000u;
constexpr uint32_t kBackdropFieldMask = WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT |
                                        WY_WINDOW_BACKDROP_NOISE | WY_WINDOW_BACKDROP_DESATURATE;
constexpr uint32_t LegacyStructSize(uint32_t tail_offset, uint32_t alignment) {
  return (tail_offset + alignment - 1u) & ~(alignment - 1u);
}
constexpr uint32_t kLegacyWindowDescSize =
    LegacyStructSize(static_cast<uint32_t>(offsetof(wy_window_desc, backdrop)),
                     static_cast<uint32_t>(alignof(wy_window_desc)));
constexpr uint32_t kLegacyWindowMetricsSize =
    LegacyStructSize(static_cast<uint32_t>(offsetof(wy_window_metrics, backdrop)),
                     static_cast<uint32_t>(alignof(wy_window_metrics)));

wy_color OpaqueBackdropFallback(wy_color color) {
  color.a = 255;
  return color;
}

wy_status ParseWindowBackdrop(wy_context* ctx, const wy_window_desc* desc, uint32_t declared,
                              wy_window_backdrop_desc* out) {
  *out = {};
  out->struct_size = sizeof(*out);
  out->fallback_color = wy_color{0, 0, 0, 255};
  if (declared <= kLegacyWindowDescSize) {
    return WY_OK;
  }
  if (declared < sizeof(wy_window_desc)) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "window descriptor is truncated");
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_window_backdrop_desc& input = desc->backdrop;
  if (input.struct_size != 0 && input.struct_size < sizeof(wy_window_backdrop_desc)) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "window backdrop descriptor is truncated");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if ((input.flags & ~kBackdropFieldMask) != 0 || !std::isfinite(input.blur_radius) ||
      input.blur_radius < 0.0f || input.blur_radius > 64.0f ||
      !std::isfinite(input.noise_opacity) || input.noise_opacity < 0.0f ||
      input.noise_opacity > 1.0f || !std::isfinite(input.desaturate) || input.desaturate < 0.0f ||
      input.desaturate > 1.0f) {
    SetError(ctx, WY_ERR_INVALID_ARGUMENT, "window backdrop descriptor is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = input;
  out->struct_size = sizeof(*out);
  out->fallback_color = OpaqueBackdropFallback(input.fallback_color);
  return WY_OK;
}

void ApplyWindowBackdrop(wy_window* window, const wy_window_backdrop_desc& request) {
  if (window == nullptr || window->scene == nullptr) {
    return;
  }
  window->backdrop_request = request;
  window->backdrop_request.struct_size = sizeof(wy_window_backdrop_desc);
  wy_window_backdrop_state state = {};
  state.struct_size = sizeof(state);
  state.requested_flags = request.flags & kBackdropFieldMask;
  state.fallback_color = OpaqueBackdropFallback(request.fallback_color);
  PlatformAdapter* platform = window->scene->platform.get();
  uint32_t native_caps = 0;
  if (platform != nullptr &&
      platform->window_backdrop_capabilities(window->platform_window, &native_caps)) {
    native_caps &= kBackdropFieldMask;
  } else {
    native_caps = 0;
  }
  state.supported_flags = native_caps;
  state.supported = native_caps != 0 ? 1 : 0;
  if (state.requested_flags != 0) {
    const bool was_native_active = window->backdrop_state.native_active != 0;
    const uint32_t theme_flags = window->scene->system_theme.flags |
                                 (window->ctx != nullptr ? window->ctx->system_theme.flags : 0u);
    const bool high_contrast = (theme_flags & WY_SYSTEM_THEME_HIGH_CONTRAST) != 0;
    state.high_contrast_disabled = high_contrast ? 1 : 0;
    const uint32_t native_request = high_contrast ? 0u : (state.requested_flags & native_caps);
    uint32_t active_flags = 0;
    bool native_ok = false;
    if (native_request != 0 && platform != nullptr) {
      wy_window_backdrop_desc native = request;
      native.struct_size = sizeof(native);
      native.flags = native_request;
      if (platform->set_window_backdrop(window->platform_window, native, &active_flags)) {
        active_flags &= native_request;
        native_ok = active_flags != 0;
      }
    }
    if (native_ok) {
      state.native_active = 1;
      state.active = 1;
      state.active_flags = active_flags;
    } else {
      if (platform != nullptr && (was_native_active || (high_contrast && native_caps != 0))) {
        wy_window_backdrop_desc disabled = request;
        disabled.struct_size = sizeof(disabled);
        disabled.flags = 0;
        uint32_t ignored = 0;
        (void)platform->set_window_backdrop(window->platform_window, disabled, &ignored);
      }
      state.fallback_active = 1;
      state.active = 1;
      state.active_flags = 0;
    }
  } else if (native_caps != 0 && platform != nullptr) {
    wy_window_backdrop_desc disabled = request;
    disabled.struct_size = sizeof(disabled);
    disabled.flags = 0;
    uint32_t ignored = 0;
    (void)platform->set_window_backdrop(window->platform_window, disabled, &ignored);
  }
  window->backdrop_state = state;
  window->scene->window_backdrop_fallback_active = state.fallback_active != 0;
  window->scene->window_backdrop_fallback_color = state.fallback_color;
  window->scene->dirty = true;
  window->scene->frame_requested = true;
}

uint64_t SteadyClockNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

uint32_t FindDisplayIndex(wy_context* ctx, void* display, uint32_t fallback) {
  if (ctx == nullptr || ctx->platform == nullptr || display == nullptr) {
    return fallback;
  }
  const uint32_t count = ctx->platform->display_count();
  for (uint32_t index = 0; index < count; ++index) {
    PlatformDisplayInfo candidate;
    if (ctx->platform->display_info(index, &candidate) && candidate.display == display) {
      return index;
    }
  }
  return fallback;
}

void FillDisplayInfo(const PlatformDisplayInfo& source, uint32_t index, wy_display_info* out) {
  out->struct_size = sizeof(*out);
  out->index = index;
  out->primary = source.primary ? 1 : 0;
  out->bounds =
      wy_rect{source.bounds.x, source.bounds.y, source.bounds.width, source.bounds.height};
  out->work_area = wy_rect{source.work_area.x, source.work_area.y, source.work_area.width,
                           source.work_area.height};
  out->scale = source.scale > 0.0f ? source.scale : 1.0f;
}

// Resolves the requested monitor. The primary sentinel scans display_info() so
// adapters do not need a separate primary-display callback.
bool ResolveTargetDisplay(wy_context* ctx, uint32_t requested, PlatformDisplayInfo* out,
                          uint32_t* out_index) {
  if (ctx == nullptr || ctx->platform == nullptr || out == nullptr || out_index == nullptr) {
    return false;
  }
  if (!ctx->platform->initialize()) {
    return false;
  }
  const uint32_t count = ctx->platform->display_count();
  if (count == 0) {
    return false;
  }
  if (requested == WY_WINDOW_DISPLAY_PRIMARY) {
    for (uint32_t index = 0; index < count; ++index) {
      PlatformDisplayInfo candidate;
      if (ctx->platform->display_info(index, &candidate) && candidate.primary) {
        *out = candidate;
        *out_index = index;
        return true;
      }
    }
    requested = 0;
  }
  if (requested >= count || !ctx->platform->display_info(requested, out)) {
    return false;
  }
  *out_index = requested;
  return true;
}

void RefreshWindowDisplayIndex(wy_window* window) {
  if (window == nullptr || window->ctx == nullptr || window->scene->platform == nullptr) {
    return;
  }
  PlatformDisplayInfo info;
  if (window->scene->platform->window_display(window->platform_window, &info)) {
    window->display_index = FindDisplayIndex(window->ctx, info.display, window->display_index);
  }
}

bool QueryWindowMetrics(wy_window* window) {
  if (window == nullptr || window->scene == nullptr || window->platform_window == nullptr) {
    return false;
  }
  wenyi::PlatformDpi dpi;
  if (!window->scene->platform->window_dpi(window->platform_window, &dpi)) {
    return false;
  }
  window->pixel_width = dpi.pixel_width;
  window->pixel_height = dpi.pixel_height;
  window->device_scale = dpi.scale > 0.0f ? dpi.scale : 1.0f;
  if (window->pixel_coordinates && window->high_dpi && window->device_scale > 0.0f &&
      window->pixel_width > 0 && window->pixel_height > 0) {
    // The native window was created at logical * device_scale. Recover the
    // logical client size from the physical client size so DPI changes with an
    // unchanged logical layout do not alter the layout viewport.
    window->content_scale = window->device_scale;
    window->logical_width =
        std::max(1, static_cast<int32_t>(std::lround(static_cast<float>(window->pixel_width) /
                                                     window->content_scale)));
    window->logical_height =
        std::max(1, static_cast<int32_t>(std::lround(static_cast<float>(window->pixel_height) /
                                                     window->content_scale)));
  } else {
    if (dpi.logical_width > 0 && dpi.logical_height > 0) {
      window->logical_width = dpi.logical_width;
      window->logical_height = dpi.logical_height;
    }
    if (window->logical_width <= 0 || window->logical_height <= 0 || window->pixel_width <= 0 ||
        window->pixel_height <= 0) {
      window->content_scale = window->device_scale;
    } else {
      const float fit_x =
          static_cast<float>(window->pixel_width) / static_cast<float>(window->logical_width);
      const float fit_y =
          static_cast<float>(window->pixel_height) / static_cast<float>(window->logical_height);
      window->content_scale = std::max(0.01f, std::min(fit_x, fit_y));
    }
  }
  window->scene->window_logical_width = window->logical_width;
  window->scene->window_logical_height = window->logical_height;
  window->scene->window_pixel_coordinates = window->pixel_coordinates && window->high_dpi;
  return true;
}

void ApplyWindowContentInsets(wy_window* window) {
  if (window == nullptr || window->scene == nullptr || window->platform_window == nullptr ||
      window->scene->platform == nullptr) {
    return;
  }
  window->content_insets_poll_ns = SteadyClockNowNs();
  PlatformInsets insets;
  if (!window->scene->platform->window_content_insets(window->platform_window, &insets)) {
    insets = {};
  }
  wy_context* scene = window->scene;
  const float scale = scene->render_scale > 0.0f ? scene->render_scale : 1.0f;
  auto to_layout = [scale](float pixels) {
    return std::isfinite(pixels) && pixels > 0.0f ? pixels / scale : 0.0f;
  };
  const wy_insets next{to_layout(insets.top), to_layout(insets.right), to_layout(insets.bottom),
                       to_layout(insets.left)};
  const wy_insets& previous = scene->root_insets;
  if (previous.top == next.top && previous.right == next.right && previous.bottom == next.bottom &&
      previous.left == next.left) {
    return;
  }
  const bool viewport_shrank = next.top > previous.top || next.right > previous.right ||
                               next.bottom > previous.bottom || next.left > previous.left;
  scene->root_insets = next;
  scene->layout_valid = false;
  scene->dirty = true;
  scene->frame_requested = true;
  if (viewport_shrank) {
    scene->reveal_focused_editor = true;
  }
}

void ApplyWindowMetrics(wy_window* window) {
  if (window == nullptr || window->scene == nullptr || !QueryWindowMetrics(window)) {
    return;
  }
  if (window->minimized || window->pixel_width <= 0 || window->pixel_height <= 0) {
    return;
  }
  if (window->surface != nullptr) {
    ResizeSurfaceSize(window->surface, window->pixel_width, window->pixel_height);
  }
  // Framework windows are responsive: the current logical client size is the
  // window scene's layout viewport and the physical client size is the render
  // target. Create/resize/maximize/restore/fullscreen/DPI all converge here, so
  // an app scene reflows through percent/auto layout instead of pinning a
  // design size. Page/pinch zoom stay per window; a DPI-only update keeps the
  // same logical layout viewport and therefore does not relayout.
  wy_context_resize(window->scene, window->logical_width, window->logical_height,
                    window->pixel_width, window->pixel_height, window->content_scale);
  ApplyWindowContentInsets(window);
  // Screen-space accessibility bounds depend on position, size and scale.
  A11ySync(window->scene);
}

wy_status FinishEvent(wy_window* window, int32_t type, wy_window_event* out,
                      double timestamp = 0.0) {
  out->struct_size = sizeof(*out);
  out->type = type;
  out->width = window->pixel_width;
  out->height = window->pixel_height;
  out->scale = window->device_scale;
  out->timestamp = timestamp;
  // Focus, minimize/restore, resize and DPI events all change provider state.
  A11ySync(window->scene);
  return WY_OK;
}

void UpdateWindowFlags(wy_window* window, const wenyi::PlatformEvent& event) {
  switch (event.type) {
    case wenyi::PlatformEventType::kWindowMinimized:
      window->minimized = true;
      SetPlatformTextInputFocus(window->scene, false);
      break;
    case wenyi::PlatformEventType::kWindowRestored:
      window->minimized = false;
      window->maximized = false;
      if (window->focused) {
        SetPlatformTextInputFocus(window->scene, true);
      }
      break;
    case wenyi::PlatformEventType::kWindowMaximized:
      window->maximized = true;
      break;
    case wenyi::PlatformEventType::kWindowFocusGained:
      window->focused = true;
      SetPlatformTextInputFocus(window->scene, true);
      break;
    case wenyi::PlatformEventType::kWindowFocusLost:
      window->focused = false;
      SetPlatformTextInputFocus(window->scene, false);
      break;
    default:
      break;
  }
}

bool WindowAlive(const wy_context* app, const wy_window* window) {
  if (app == nullptr || window == nullptr) {
    return false;
  }
  return std::find(app->app.windows.begin(), app->app.windows.end(), window) !=
         app->app.windows.end();
}

// Applies the current native client size and reports whether any metric
// changed. Any metric change forces a rebuilt snapshot even when the layout
// viewport and render scale stay the same (a pure physical-pixel resize).
bool ApplyWindowMetricsTracked(wy_window* window) {
  const int32_t previous_logical_width = window->logical_width;
  const int32_t previous_logical_height = window->logical_height;
  const int32_t previous_pixel_width = window->pixel_width;
  const int32_t previous_pixel_height = window->pixel_height;
  const float previous_device_scale = window->device_scale;
  const float previous_content_scale = window->content_scale;
  ApplyWindowMetrics(window);
  const bool metrics_changed = window->logical_width != previous_logical_width ||
                               window->logical_height != previous_logical_height ||
                               window->pixel_width != previous_pixel_width ||
                               window->pixel_height != previous_pixel_height ||
                               window->device_scale != previous_device_scale ||
                               window->content_scale != previous_content_scale;
  if (metrics_changed) {
    window->scene->dirty = true;
    window->scene->frame_requested = true;
  }
  return metrics_changed;
}

void PresentResizedWindow(wy_window* window) {
  if (window == nullptr || window->scene == nullptr || window->surface == nullptr ||
      window->minimized || !window->visible || window->pixel_width <= 0 ||
      window->pixel_height <= 0) {
    return;
  }
  wy_context* scene = window->scene;
  if (!scene->dirty && !scene->frame_requested) {
    return;
  }
  if (wy_context_commit(scene, WY_COMMIT_NONE) == 0) {
    return;
  }
  if (wy_present(scene, window->surface) != WY_OK) {
    // Keep a pending request so the normal loop can retry presentation.
    scene->frame_requested = true;
  }
}

// Invoked by the platform adapter from an OS modal resize/move loop (or a
// synchronous native resize). The normal app frame loop cannot run while the
// OS owns the UI thread, so refresh the window metrics and drive one retained
// layout/commit/present for the new client size. This keeps resize responsive
// instead of leaving the previous frame stretched, letterboxed or unpainted.
void LiveResizeWindow(void* user) {
  auto* window = static_cast<wy_window*>(user);
  if (window == nullptr || window->ctx == nullptr || window->scene == nullptr ||
      window->surface == nullptr || window->platform_window == nullptr ||
      !WindowAlive(window->ctx, window) || window->live_resize_active ||
      window->suppress_live_resize) {
    return;
  }
  window->live_resize_active = true;
  struct ActiveGuard {
    bool& flag;
    ~ActiveGuard() { flag = false; }
  } guard{window->live_resize_active};
  ApplyWindowMetricsTracked(window);
  PresentResizedWindow(window);
}

bool WindowAcceptsActiveInput(const wy_window* window) {
  return window != nullptr && window->visible && !window->minimized && window->focused;
}

bool IsActiveInputEvent(wenyi::PlatformEventType type) {
  switch (type) {
    case wenyi::PlatformEventType::kKeyDown:
    case wenyi::PlatformEventType::kKeyUp:
    case wenyi::PlatformEventType::kTextInput:
    case wenyi::PlatformEventType::kTextEditing:
    case wenyi::PlatformEventType::kImeCandidates:
    case wenyi::PlatformEventType::kPointerWheel:
    case wenyi::PlatformEventType::kGesture:
      return true;
    default:
      return false;
  }
}

bool IsPointerInputEvent(wenyi::PlatformEventType type) {
  switch (type) {
    case wenyi::PlatformEventType::kPointerDown:
    case wenyi::PlatformEventType::kPointerUp:
    case wenyi::PlatformEventType::kPointerMove:
    case wenyi::PlatformEventType::kPointerEnter:
    case wenyi::PlatformEventType::kPointerLeave:
    case wenyi::PlatformEventType::kPointerCancel:
    case wenyi::PlatformEventType::kDropFile:
    case wenyi::PlatformEventType::kDropText:
    case wenyi::PlatformEventType::kDragEnter:
    case wenyi::PlatformEventType::kDragOver:
    case wenyi::PlatformEventType::kDragLeave:
      return true;
    default:
      return false;
  }
}

}  // namespace

void DestroyContextWindow(wy_context* ctx) {
  if (ctx == nullptr || !ctx->owns_app) {
    return;
  }
  while (!ctx->app.windows.empty()) {
    wy_window_destroy(ctx->app.windows.back());
  }
}

}  // namespace wenyi

namespace wenyi {

void RefreshWindowContentInsets(wy_window* window) { ApplyWindowContentInsets(window); }

void PollWindowContentInsets(wy_window* window) {
  if (window == nullptr || window->scene == nullptr || window->platform_window == nullptr ||
      window->scene->platform == nullptr || window->minimized || !window->visible) {
    return;
  }
  const uint64_t now = SteadyClockNowNs();
  if (window->content_insets_poll_ns != 0 &&
      now < window->content_insets_poll_ns + kContentInsetsPollIntervalNs) {
    return;
  }
  ApplyWindowContentInsets(window);
}

}  // namespace wenyi

extern "C" {

void wy_window_desc_init(wy_window_desc* desc) {
  if (desc == nullptr) {
    return;
  }
  // Legacy-safe exported symbol: old binaries pass the 72-byte descriptor.
  wy_window_desc_init_for_size(desc, 72u);
}

wy_status wy_window_create(wy_context* ctx, const wy_window_desc* desc, wy_window** out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  if (ctx == nullptr || desc == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const uint32_t declared_desc_size = desc->struct_size == 0
                                          ? static_cast<uint32_t>(wenyi::kLegacyWindowDescSize)
                                          : desc->struct_size;
  if (declared_desc_size < wenyi::kLegacyWindowDescSize) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "window descriptor is truncated");
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_window_backdrop_desc backdrop_request = {};
  const wy_status backdrop_status =
      wenyi::ParseWindowBackdrop(ctx, desc, declared_desc_size, &backdrop_request);
  if (backdrop_status != WY_OK) {
    return backdrop_status;
  }
  if (desc->width <= 0 || desc->height <= 0 || desc->width > wenyi::kMaxWindowDimension ||
      desc->height > wenyi::kMaxWindowDimension) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "window size is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!wenyi::ValidPresentMode(desc->present_mode)) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "window present mode is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!ctx->owns_app) {
    wenyi::SetError(ctx, WY_ERR_INVALID_STATE,
                    "create windows on the application context, not a window scene");
    return WY_ERR_INVALID_STATE;
  }
  if (ctx->platform == nullptr || ctx->backend == nullptr) {
    wenyi::SetError(ctx, WY_ERR_INVALID_STATE, "context has no platform or render backend");
    return WY_ERR_INVALID_STATE;
  }
  if (desc->parent != nullptr) {
    if (!wenyi::WindowAlive(ctx, desc->parent) || desc->parent->ctx != ctx) {
      wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT,
                      "parent window must be a live window of the same application");
      return WY_ERR_INVALID_ARGUMENT;
    }
  }
  if (desc->modal != 0 && desc->parent == nullptr) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "a modal window requires a parent window");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (desc->custom_chrome != 0 && !ctx->platform->custom_chrome_available()) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "platform adapter has no custom-chrome route");
    return WY_ERR_UNSUPPORTED;
  }
  if (desc->parent != nullptr && !ctx->platform->window_parenting_available()) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "platform adapter has no window-parent route");
    return WY_ERR_UNSUPPORTED;
  }
  if (desc->modal != 0 && !ctx->platform->window_modal_available()) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "platform adapter has no modal-window route");
    return WY_ERR_UNSUPPORTED;
  }
  const size_t title_length = wenyi::BoundedCStringLength(desc->title);
  if (title_length > wenyi::kMaxPublicStringBytes) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "window title is too long");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!ctx->platform->initialize()) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "platform initialization failed");
    return WY_ERR_UNSUPPORTED;
  }
  wenyi::RefreshSystemTheme(ctx);
  wenyi::PlatformDisplayInfo target_display;
  uint32_t target_display_index = desc->display_index;
  const bool have_display =
      wenyi::ResolveTargetDisplay(ctx, desc->display_index, &target_display, &target_display_index);
  if (desc->display_index != WY_WINDOW_DISPLAY_PRIMARY && !have_display) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "window display index is out of range");
    return WY_ERR_INVALID_ARGUMENT;
  }
  int32_t client_width = desc->width;
  int32_t client_height = desc->height;
  const bool pixel_coordinates = ctx->platform->window_coordinates_are_pixels();
  const bool high_dpi = desc->high_dpi != 0;
  const float device_scale =
      have_display && target_display.scale > 0.0f ? target_display.scale : 1.0f;
  // On pixel-coordinate adapters a high-DPI window is created at
  // logical * device-scale physical pixels; low-DPI windows stay 1:1.
  const float native_scale = pixel_coordinates && high_dpi ? device_scale : 1.0f;
  // Fit/center policy works in the adapter's placement coordinate space:
  // physical pixels for Windows SDL3, logical units for point-based backends.
  const float placement_scale = pixel_coordinates ? native_scale : device_scale;
  if (desc->fit_to_work_area != 0 && have_display && target_display.work_area.width > 0.0f &&
      target_display.work_area.height > 0.0f) {
    const float work_width = target_display.work_area.width / placement_scale;
    const float work_height = target_display.work_area.height / placement_scale;
    const float max_width =
        std::max(1.0f, work_width - static_cast<float>(wenyi::kWindowDecorationMarginX));
    const float max_height =
        std::max(1.0f, work_height - static_cast<float>(wenyi::kWindowDecorationMarginY));
    const float fit = std::min({1.0f, max_width / static_cast<float>(client_width),
                                max_height / static_cast<float>(client_height)});
    client_width =
        std::max(1, static_cast<int32_t>(std::lround(static_cast<float>(client_width) * fit)));
    client_height =
        std::max(1, static_cast<int32_t>(std::lround(static_cast<float>(client_height) * fit)));
  }
  const int32_t native_width = std::max(
      1, static_cast<int32_t>(std::lround(static_cast<float>(client_width) * native_scale)));
  const int32_t native_height = std::max(
      1, static_cast<int32_t>(std::lround(static_cast<float>(client_height) * native_scale)));
  wenyi::PlatformWindowDesc native_desc;
  native_desc.title = desc->title;
  native_desc.width = native_width;
  native_desc.height = native_height;
  native_desc.resizable = desc->resizable != 0;
  native_desc.high_dpi = high_dpi;
  native_desc.hidden = desc->hidden != 0;
  native_desc.fullscreen = desc->fullscreen != 0;
  native_desc.present_mode =
      desc->present_mode == WY_PRESENT_MODE_DEFAULT ? ctx->config.present_mode : desc->present_mode;
  native_desc.custom_chrome = desc->custom_chrome != 0;
  native_desc.parent = desc->parent == nullptr ? nullptr : desc->parent->platform_window;
  native_desc.modal = desc->modal != 0;
  const int32_t requested_present_mode = native_desc.present_mode;
  if (desc->positioned != 0) {
    if (pixel_coordinates) {
      native_desc.x = static_cast<int32_t>(std::lround(static_cast<float>(desc->x) * native_scale));
      native_desc.y = static_cast<int32_t>(std::lround(static_cast<float>(desc->y) * native_scale));
    } else {
      native_desc.x = desc->x;
      native_desc.y = desc->y;
    }
    native_desc.positioned = true;
  } else if (desc->centered != 0 && have_display && target_display.work_area.width > 0.0f &&
             target_display.work_area.height > 0.0f) {
    if (pixel_coordinates) {
      native_desc.x = static_cast<int32_t>(
          std::lround(target_display.work_area.x +
                      (target_display.work_area.width - static_cast<float>(native_width)) * 0.5f));
      native_desc.y = static_cast<int32_t>(std::lround(
          target_display.work_area.y +
          (target_display.work_area.height - static_cast<float>(native_height)) * 0.5f));
    } else {
      const int32_t work_x =
          static_cast<int32_t>(std::lround(target_display.work_area.x / device_scale));
      const int32_t work_y =
          static_cast<int32_t>(std::lround(target_display.work_area.y / device_scale));
      const int32_t work_width =
          static_cast<int32_t>(std::lround(target_display.work_area.width / device_scale));
      const int32_t work_height =
          static_cast<int32_t>(std::lround(target_display.work_area.height / device_scale));
      native_desc.x = work_x + std::max(0, (work_width - client_width) / 2);
      native_desc.y = work_y + std::max(0, (work_height - client_height) / 2);
    }
    native_desc.positioned = true;
  }
  void* platform_window = ctx->platform->create_window(native_desc);
  if (platform_window == nullptr) {
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED, "platform could not create a window");
    return WY_ERR_UNSUPPORTED;
  }
  wenyi::PlatformSurface native_surface;
  if (!ctx->platform->window_surface(platform_window, &native_surface) ||
      native_surface.window == nullptr || native_surface.width <= 0 || native_surface.height <= 0) {
    ctx->platform->destroy_window(platform_window);
    wenyi::SetError(ctx, WY_ERR_INVALID_STATE, "platform could not create a window surface");
    return WY_ERR_INVALID_STATE;
  }
  if (requested_present_mode != WY_PRESENT_MODE_DEFAULT &&
      native_surface.present_mode != requested_present_mode) {
    ctx->platform->destroy_surface(native_surface.window);
    ctx->platform->destroy_window(platform_window);
    wenyi::SetError(ctx, WY_ERR_UNSUPPORTED,
                    "the platform changed the requested present mode instead of failing");
    return WY_ERR_UNSUPPORTED;
  }
  // The first window reuses the application context's default scene. Every
  // additional window gets a window-scoped scene over the same runtime.
  const bool primary_window = ctx->window == nullptr;
  wy_context* scene = ctx;
  std::unique_ptr<wy_context> owned_scene;
  if (!primary_window) {
    owned_scene.reset(wenyi::CreateWindowScene(ctx, client_width, client_height,
                                               native_surface.width, native_surface.height,
                                               device_scale));
    if (!owned_scene) {
      ctx->platform->destroy_surface(native_surface.window);
      ctx->platform->destroy_window(platform_window);
      wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to create the window scene");
      return WY_ERR_OUT_OF_MEMORY;
    }
    scene = owned_scene.get();
  }
  wy_surface* surface = nullptr;
  const wy_status surface_status = wenyi::CreateSurfaceForWindow(
      scene, native_surface.window, native_surface.display, platform_window, native_surface.width,
      native_surface.height, native_surface.present_mode, &surface);
  if (surface_status != WY_OK) {
    ctx->platform->destroy_surface(native_surface.window);
    ctx->platform->destroy_window(platform_window);
    if (owned_scene) {
      wenyi::DestroyWindowScene(owned_scene.release());
    }
    return surface_status;
  }
  auto* window = new (std::nothrow) wy_window();
  if (window == nullptr) {
    wy_surface_destroy(surface);
    ctx->platform->destroy_window(platform_window);
    if (owned_scene) {
      wenyi::DestroyWindowScene(owned_scene.release());
    }
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to allocate window");
    return WY_ERR_OUT_OF_MEMORY;
  }
  window->ctx = ctx;
  window->scene = scene;
  window->owned_scene = std::move(owned_scene);
  window->platform_window = platform_window;
  window->surface = surface;
  window->parent = desc->parent;
  window->modal = desc->modal != 0;
  try {
    window->title.assign(desc->title != nullptr ? desc->title : "", title_length);
  } catch (...) {
    wy_surface_destroy(surface);
    ctx->platform->destroy_window(platform_window);
    wy_context* owned_scene_ptr = window->owned_scene.release();
    delete window;
    if (owned_scene_ptr != nullptr) {
      wenyi::DestroyWindowScene(owned_scene_ptr);
    }
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy window title");
    return WY_ERR_OUT_OF_MEMORY;
  }
  window->logical_width = client_width;
  window->logical_height = client_height;
  window->pixel_width = native_width;
  window->pixel_height = native_height;
  window->device_scale = device_scale;
  window->content_scale = native_scale;
  window->pixel_coordinates = pixel_coordinates;
  window->high_dpi = high_dpi;
  window->display_index = target_display_index;
  window->minimized = false;
  window->fullscreen = desc->fullscreen != 0;
  window->maximized = false;
  window->custom_chrome = desc->custom_chrome != 0;
  wy_window_chrome_metrics_init(&window->chrome_metrics);
  scene->window = window;
  scene->native_window = platform_window;
  if (primary_window) {
    ctx->window = window;
    ctx->native_window = platform_window;
  }
  try {
    ctx->app.windows.push_back(window);
  } catch (...) {
    wy_surface_destroy(surface);
    ctx->platform->destroy_window(platform_window);
    wy_context* owned_scene_ptr = window->owned_scene.release();
    delete window;
    if (owned_scene_ptr != nullptr) {
      wenyi::DestroyWindowScene(owned_scene_ptr);
    }
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to register window");
    return WY_ERR_OUT_OF_MEMORY;
  }
  ctx->app.quit = false;
  window->focused = ctx->platform->window_focused(platform_window);
  if (desc->hidden == 0) {
    ctx->platform->show_window(platform_window, true);
    window->visible = true;
  }
  if (desc->maximized != 0) {
    ctx->platform->maximize_window(platform_window);
    window->maximized = true;
  }
  if (window->parent != nullptr) {
    ctx->platform->set_window_parent(platform_window, window->parent->platform_window);
    if (window->modal) {
      ctx->platform->set_window_modal(platform_window, true);
    }
  }
  wenyi::ApplyWindowMetrics(window);
  wenyi::ApplyWindowBackdrop(window, backdrop_request);
  ctx->platform->set_live_resize_handler(window->platform_window, &wenyi::LiveResizeWindow, window);
  if (window->focused) {
    wenyi::SetPlatformTextInputFocus(scene, true);
  }
  wy_context_request_frame(scene);
  *out = window;
  return WY_OK;
}

void wy_window_destroy(wy_window* window) {
  if (window == nullptr) {
    return;
  }
  wy_context* ctx = window->ctx;
  wy_context* scene = window->scene;
  wenyi::AppRuntime* app = ctx != nullptr ? &ctx->app : nullptr;
  if (app != nullptr &&
      std::find(app->windows.begin(), app->windows.end(), window) == app->windows.end()) {
    return;
  }
  window->pending_file_dialog = {};
  if (app != nullptr) {
    // A parent owns the relationship, not the child's lifetime. Closing a
    // parent detaches its children and clears modal state so every independent
    // window keeps its own lifecycle and shared services stay alive.
    for (wy_window* child : app->windows) {
      if (child == window || child->parent != window) {
        continue;
      }
      if (ctx->platform != nullptr && child->platform_window != nullptr) {
        ctx->platform->set_window_modal(child->platform_window, false);
        ctx->platform->set_window_parent(child->platform_window, nullptr);
      }
      child->parent = nullptr;
      child->modal = false;
    }
    const auto it = std::find(app->windows.begin(), app->windows.end(), window);
    if (it != app->windows.end()) {
      app->windows.erase(it);
    }
  }
  if (ctx != nullptr && ctx->window == window) {
    ctx->window = nullptr;
    ctx->window_pixel_coordinates = false;
  }
  if (scene != nullptr) {
    scene->window = nullptr;
    // The bridge must detach while the native window is still alive.
    wenyi::A11yDetach(scene);
  }
  if (window->surface != nullptr) {
    wy_surface_destroy(window->surface);
    window->surface = nullptr;
  }
  if (ctx != nullptr && ctx->platform != nullptr && window->platform_window != nullptr) {
    ctx->platform->set_live_resize_handler(window->platform_window, nullptr, nullptr);
    if (scene != nullptr) {
      wenyi::SetPlatformTextInputFocus(scene, false);
      if (scene->pointer_capture) {
        ctx->platform->set_pointer_capture(window->platform_window, false);
        scene->pointer_capture = false;
      }
      wenyi::ClearPointerHover(scene);
    }
    if (ctx->native_window == window->platform_window) {
      ctx->native_window = nullptr;
    }
    ctx->platform->destroy_window(window->platform_window);
    window->platform_window = nullptr;
  }
  std::unique_ptr<wy_context> owned_scene = std::move(window->owned_scene);
  const bool was_last = app == nullptr || app->windows.empty();
  delete window;
  if (owned_scene) {
    wenyi::DestroyWindowScene(owned_scene.release());
  }
  if (was_last && ctx != nullptr && ctx->owns_app) {
    // Last-window policy: the application is asked to quit. Creating another
    // window clears this flag instead of leaving a stale quit request.
    ctx->app.quit = true;
  }
}

wy_status wy_window_show(wy_window* window, uint8_t show) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  window->scene->platform->show_window(window->platform_window, show != 0);
  window->visible = show != 0;
  if (show != 0) {
    wenyi::ApplyWindowMetrics(window);
    wy_context_request_frame(window->scene);
  }
  wenyi::A11ySync(window->scene);
  return WY_OK;
}

wy_status wy_window_set_title(wy_window* window, const char* title) {
  if (window == nullptr || window->ctx == nullptr || title == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const size_t title_length = wenyi::BoundedCStringLength(title);
  if (title_length > wenyi::kMaxPublicStringBytes) {
    wenyi::SetError(window->ctx, WY_ERR_INVALID_ARGUMENT, "window title is too long");
    return WY_ERR_INVALID_ARGUMENT;
  }
  try {
    window->title.assign(title, title_length);
  } catch (...) {
    wenyi::SetError(window->ctx, WY_ERR_OUT_OF_MEMORY, "failed to copy window title");
    return WY_ERR_OUT_OF_MEMORY;
  }
  window->scene->platform->set_window_title(window->platform_window, window->title.c_str());
  return WY_OK;
}

wy_status wy_window_resize(wy_window* window, int32_t width, int32_t height) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (width <= 0 || height <= 0 || width > wenyi::kMaxWindowDimension ||
      height > wenyi::kMaxWindowDimension) {
    wenyi::SetError(window->ctx, WY_ERR_INVALID_ARGUMENT, "window size is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  int32_t native_width = width;
  int32_t native_height = height;
  if (window->pixel_coordinates && window->high_dpi && window->content_scale > 0.0f) {
    native_width = std::max(
        1, static_cast<int32_t>(std::lround(static_cast<float>(width) * window->content_scale)));
    native_height = std::max(
        1, static_cast<int32_t>(std::lround(static_cast<float>(height) * window->content_scale)));
  }
  window->suppress_live_resize = true;
  const bool resized =
      window->scene->platform->resize_window(window->platform_window, native_width, native_height);
  window->suppress_live_resize = false;
  if (!resized) {
    wenyi::SetError(window->ctx, WY_ERR_UNSUPPORTED, "platform cannot resize the window");
    return WY_ERR_UNSUPPORTED;
  }
  window->logical_width = width;
  window->logical_height = height;
  wenyi::ApplyWindowMetricsTracked(window);
  // Some window systems apply size changes asynchronously. For adapters that
  // provide the live-resize route, drive the same relayout/commit/present
  // immediately instead of waiting for a later event poll.
  if (window->scene->platform->supports_live_resize()) {
    wenyi::PresentResizedWindow(window);
  }
  wy_context_request_frame(window->scene);
  return WY_OK;
}

wy_status wy_window_minimize(wy_window* window) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  window->scene->platform->minimize_window(window->platform_window);
  window->minimized = true;
  wenyi::SetPlatformTextInputFocus(window->scene, false);
  wenyi::A11ySync(window->scene);
  return WY_OK;
}

wy_status wy_window_restore(wy_window* window) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  window->scene->platform->restore_window(window->platform_window);
  window->minimized = false;
  window->maximized = false;
  wenyi::ApplyWindowMetrics(window);
  if (window->focused) {
    wenyi::SetPlatformTextInputFocus(window->scene, true);
  }
  wy_context_request_frame(window->scene);
  return WY_OK;
}

wy_status wy_window_maximize(wy_window* window) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  window->scene->platform->maximize_window(window->platform_window);
  window->maximized = true;
  wenyi::ApplyWindowMetrics(window);
  wy_context_request_frame(window->scene);
  return WY_OK;
}

wy_status wy_window_set_fullscreen(wy_window* window, uint8_t fullscreen) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  window->scene->platform->set_fullscreen(window->platform_window, fullscreen != 0);
  window->fullscreen = fullscreen != 0;
  wenyi::ApplyWindowMetrics(window);
  wy_context_request_frame(window->scene);
  return WY_OK;
}

wy_status wy_window_set_page_zoom(wy_window* window, float zoom) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wy_context_set_page_zoom(window->scene, zoom);
}

wy_status wy_window_set_pinch_zoom(wy_window* window, float zoom) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wy_context_set_pinch_zoom(window->scene, zoom);
}

wy_status wy_window_set_cursor(wy_window* window, int32_t shape) {
  if (window == nullptr || window->ctx == nullptr || window->scene->platform == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (shape < WY_CURSOR_AUTO || shape > WY_CURSOR_HIDDEN) {
    wenyi::SetError(window->ctx, WY_ERR_INVALID_ARGUMENT, "cursor shape is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!window->scene->platform->set_cursor(window->platform_window, shape)) {
    wenyi::SetError(window->ctx, WY_ERR_UNSUPPORTED, "platform adapter has no cursor shape route");
    return WY_ERR_UNSUPPORTED;
  }
  window->scene->cursor_shape = shape;
  return WY_OK;
}

wy_status wy_window_set_pointer_capture(wy_window* window, uint8_t enabled) {
  if (window == nullptr || window->ctx == nullptr || window->scene->platform == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!window->scene->platform->set_pointer_capture(window->platform_window, enabled != 0)) {
    wenyi::SetError(window->ctx, WY_ERR_UNSUPPORTED,
                    "platform adapter has no pointer capture route");
    return WY_ERR_UNSUPPORTED;
  }
  window->scene->pointer_capture = enabled != 0;
  return WY_OK;
}

wy_status wy_window_set_a11y_enabled(wy_window* window, uint8_t enabled) {
  if (window == nullptr || window->ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_context* scene = window->scene;
  if (enabled == 0) {
    wenyi::A11yDetach(scene);
    return WY_OK;
  }
  if (scene->a11y_bridge != nullptr) {
    return WY_OK;
  }
  if (scene->platform == nullptr || window->platform_window == nullptr ||
      !scene->platform->a11y_available()) {
    wenyi::SetError(scene, WY_ERR_UNSUPPORTED,
                    "the selected platform adapter has no accessibility bridge");
    return WY_ERR_UNSUPPORTED;
  }
  if (!wenyi::A11yAttach(scene, window->platform_window)) {
    wenyi::SetError(scene, WY_ERR_UNSUPPORTED, "failed to attach the accessibility bridge");
    return WY_ERR_UNSUPPORTED;
  }
  return WY_OK;
}

wy_status wy_window_get_metrics(wy_window* window, wy_window_metrics* out) {
  if (window == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const uint32_t declared = out->struct_size == 0
                                ? static_cast<uint32_t>(wenyi::kLegacyWindowMetricsSize)
                                : out->struct_size;
  if (declared < wenyi::kLegacyWindowMetricsSize ||
      (declared > wenyi::kLegacyWindowMetricsSize && declared < sizeof(wy_window_metrics))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::QueryWindowMetrics(window);
  wy_window_metrics metrics = {};
  metrics.struct_size = sizeof(metrics);
  metrics.logical_width = window->logical_width;
  metrics.logical_height = window->logical_height;
  metrics.pixel_width = window->pixel_width;
  metrics.pixel_height = window->pixel_height;
  metrics.scale = window->scene != nullptr ? window->scene->render_scale : window->content_scale;
  metrics.display_scale = window->device_scale;
  metrics.minimized = window->minimized ? 1 : 0;
  metrics.fullscreen = window->fullscreen ? 1 : 0;
  metrics.focused = window->focused ? 1 : 0;
  metrics.visible = window->visible ? 1 : 0;
  metrics.maximized = window->maximized ? 1 : 0;
  metrics.backdrop = window->backdrop_state;
  metrics.backdrop.struct_size = sizeof(metrics.backdrop);
  const uint32_t written = std::min<uint32_t>(declared, static_cast<uint32_t>(sizeof(metrics)));
  std::memcpy(out, &metrics, written);
  out->struct_size = written;
  return WY_OK;
}

wy_status wy_window_query_present_mode(wy_window* window, int32_t mode, uint8_t* out_supported) {
  if (window == nullptr || window->surface == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wy_surface_query_present_mode(window->surface, mode, out_supported);
}

wy_status wy_window_get_present_mode(wy_window* window, int32_t* out_mode) {
  if (window == nullptr || window->surface == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wy_surface_get_present_mode(window->surface, out_mode);
}

wy_status wy_window_poll_event(wy_window* window, wy_window_event* out) {
  if (window == nullptr || out == nullptr) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_INVALID_HANDLE;
  }
  if (window->ctx == nullptr || window->scene == nullptr || window->scene->platform == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_context* app = window->ctx;
  wy_context* scene = window->scene;
  wenyi::PumpWindowDialogs(window);
  if (!wenyi::WindowAlive(app, window)) {
    // A dialog callback destroyed the window; the handle is no longer valid.
    return WY_OK;
  }
  wenyi::PollWindowContentInsets(window);
  wy_window_event_init(out);
  if (!window->pending_events.empty()) {
    *out = window->pending_events.front();
    window->pending_events.pop_front();
    return WY_OK;
  }
  wenyi::PlatformEvent platform_event;
  while (scene->platform->poll_event(window->platform_window, &platform_event)) {
    // Background and minimized windows keep lifecycle/DPI/theme events but must
    // not receive active keyboard/text/IME/wheel/gesture input. Pointer
    // hover/click is allowed while visible so click-to-focus still works.
    if (wenyi::IsActiveInputEvent(platform_event.type) &&
        !wenyi::WindowAcceptsActiveInput(window)) {
      continue;
    }
    if (wenyi::IsPointerInputEvent(platform_event.type) &&
        (!window->visible || window->minimized)) {
      continue;
    }
    wenyi::DispatchPlatformEvent(scene, platform_event);
    if (!wenyi::WindowAlive(app, window)) {
      // An input callback destroyed the window. Do not touch freed state.
      return WY_OK;
    }
    wenyi::UpdateWindowFlags(window, platform_event);
    const double timestamp = static_cast<double>(platform_event.timestamp_ns) / 1000000000.0;
    switch (platform_event.type) {
      case wenyi::PlatformEventType::kQuit:
        app->app.quit = true;
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_QUIT, out, timestamp);
      case wenyi::PlatformEventType::kWindowCloseRequested:
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_CLOSE_REQUESTED, out, timestamp);
      case wenyi::PlatformEventType::kWindowMinimized:
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_MINIMIZED, out, timestamp);
      case wenyi::PlatformEventType::kWindowRestored:
        wenyi::ApplyWindowMetrics(window);
        // A restored or newly exposed native surface may have lost its
        // previous contents (Android destroys the ANativeWindow on pause and
        // recreates it on resume). Request a repaint even when window metrics
        // are unchanged so retained apps present a fresh frame.
        wy_context_request_frame(window->scene);
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_RESTORED, out, timestamp);
      case wenyi::PlatformEventType::kWindowMaximized:
        wenyi::ApplyWindowMetrics(window);
        wy_context_request_frame(window->scene);
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_MAXIMIZED, out, timestamp);
      case wenyi::PlatformEventType::kWindowExposed:
        wy_context_request_frame(window->scene);
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_EXPOSED, out, timestamp);
      case wenyi::PlatformEventType::kWindowFocusGained:
        wenyi::RefreshWindowContentInsets(window);
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_FOCUS_GAINED, out, timestamp);
      case wenyi::PlatformEventType::kWindowFocusLost:
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_FOCUS_LOST, out, timestamp);
      case wenyi::PlatformEventType::kWindowSafeAreaChanged:
      case wenyi::PlatformEventType::kScreenKeyboardShown:
      case wenyi::PlatformEventType::kScreenKeyboardHidden:
        wenyi::RefreshWindowContentInsets(window);
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_RESIZED, out, timestamp);
      case wenyi::PlatformEventType::kWindowResized:
        if (platform_event.window_width > 0 && platform_event.window_height > 0) {
          window->logical_width = platform_event.window_width;
          window->logical_height = platform_event.window_height;
        }
        wenyi::ApplyWindowMetrics(window);
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_RESIZED, out, timestamp);
      case wenyi::PlatformEventType::kWindowPixelSizeChanged:
        wenyi::ApplyWindowMetrics(window);
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_RESIZED, out, timestamp);
      case wenyi::PlatformEventType::kDpiChanged:
        wenyi::RefreshWindowDisplayIndex(window);
        wenyi::ApplyWindowMetrics(window);
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_DPI_CHANGED, out, timestamp);
      case wenyi::PlatformEventType::kSystemThemeChanged:
        wenyi::RefreshSystemTheme(scene);
        // Theme is an application service: every live window repaints with the
        // new palette, not only the window that observed the event. Other
        // windows receive a queued theme event so their framework TitleBars can
        // update without waiting for an unrelated focus/resize event.
        for (wy_window* candidate : app->app.windows) {
          if (candidate->backdrop_request.flags != 0) {
            wenyi::ApplyWindowBackdrop(candidate, candidate->backdrop_request);
          }
          if (candidate->scene != nullptr) {
            candidate->scene->dirty = true;
            candidate->scene->frame_requested = true;
          }
          if (candidate != window) {
            try {
              wy_window_event queued = {};
              wy_window_event_init(&queued);
              queued.type = WY_WINDOW_EVENT_THEME_CHANGED;
              queued.width = candidate->pixel_width;
              queued.height = candidate->pixel_height;
              queued.scale = candidate->device_scale;
              candidate->pending_events.push_back(queued);
            } catch (...) {
              // Theme delivery is best-effort for other windows; the repaint
              // flag above already keeps their scenes current.
            }
          }
        }
        return wenyi::FinishEvent(window, WY_WINDOW_EVENT_THEME_CHANGED, out, timestamp);
      default:
        break;
    }
  }
  return WY_OK;
}

wy_status wy_window_pump_events(wy_window* window, wy_window_event_fn fn, void* user) {
  if (window == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_context* app = window->ctx;
  wy_window_event event = {};
  for (;;) {
    wy_window_event_init(&event);
    const wy_status status = wy_window_poll_event(window, &event);
    if (status != WY_OK || event.type == WY_WINDOW_EVENT_NONE) {
      return status;
    }
    if (fn != nullptr && fn(user, &event) != 0) {
      return WY_OK;
    }
    if (!wenyi::WindowAlive(app, window)) {
      // The callback closed the window; stop without touching freed state.
      return WY_OK;
    }
  }
}

uint32_t wy_context_get_display_count(wy_context* ctx) {
  if (ctx == nullptr || ctx->platform == nullptr || !ctx->platform->initialize()) {
    return 0;
  }
  return ctx->platform->display_count();
}

wy_status wy_context_get_display_info(wy_context* ctx, uint32_t index, wy_display_info* out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (out->struct_size != 0 && out->struct_size < sizeof(*out)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (ctx->platform == nullptr || !ctx->platform->initialize()) {
    return WY_ERR_UNSUPPORTED;
  }
  wenyi::PlatformDisplayInfo info;
  if (!ctx->platform->display_info(index, &info)) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "display index is out of range");
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::FillDisplayInfo(info, index, out);
  return WY_OK;
}

wy_status wy_window_get_display(wy_window* window, wy_display_info* out) {
  if (window == nullptr || window->ctx == nullptr || out == nullptr) {
    return window == nullptr ? WY_ERR_INVALID_HANDLE : WY_ERR_INVALID_ARGUMENT;
  }
  if (out->struct_size != 0 && out->struct_size < sizeof(*out)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::PlatformDisplayInfo info;
  if (window->scene->platform == nullptr ||
      !window->scene->platform->window_display(window->platform_window, &info)) {
    return WY_ERR_UNSUPPORTED;
  }
  window->display_index = wenyi::FindDisplayIndex(window->ctx, info.display, window->display_index);
  wenyi::FillDisplayInfo(info, window->display_index, out);
  return WY_OK;
}

wy_context* wy_window_context(wy_window* window) {
  return window == nullptr ? nullptr : window->scene;
}

wy_node wy_window_root(wy_window* window) {
  return window == nullptr || window->scene == nullptr ? 0 : wenyi::SceneRoot(window->scene);
}

wy_frame_id wy_window_commit(wy_window* window, uint32_t flags) {
  // Window commits delegate to the scene context, so its bounded frame history
  // is the same history exposed by diagnostics snapshots of wy_window_context.
  return window == nullptr || window->scene == nullptr ? 0
                                                       : wy_context_commit(window->scene, flags);
}

wy_status wy_window_frame(wy_window* window, double dt) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wy_context_frame(window->scene, dt);
}

void wy_window_request_frame(wy_window* window) {
  if (window != nullptr && window->scene != nullptr) {
    wy_context_request_frame(window->scene);
  }
}

uint8_t wy_window_needs_frame(wy_window* window) {
  return window != nullptr && window->scene != nullptr &&
                 (window->scene->dirty || window->scene->frame_requested ||
                  wenyi::HasActiveTimeBasedMotion(window->scene))
             ? 1
             : 0;
}

wy_status wy_window_present(wy_window* window) {
  if (window == nullptr || window->scene == nullptr || window->surface == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  // Shared wy_present path records present history on the same scene context.
  return wy_present(window->scene, window->surface);
}

wy_status wy_window_capture(wy_window* window, wy_image** out) {
  return window == nullptr || window->scene == nullptr ? WY_ERR_INVALID_HANDLE
                                                       : wy_context_capture(window->scene, out);
}

wy_status wy_window_capture_bmp(wy_window* window, const char* path) {
  return window == nullptr || window->scene == nullptr
             ? WY_ERR_INVALID_HANDLE
             : wy_context_capture_bmp(window->scene, path);
}

wy_status wy_window_get_scale_info(wy_window* window, wy_scale_info* out) {
  return window == nullptr || window->scene == nullptr
             ? WY_ERR_INVALID_HANDLE
             : wy_context_get_scale_info(window->scene, out);
}

wy_status wy_window_get_frame_stats(wy_window* window, wy_frame_stats* out) {
  return window == nullptr || window->scene == nullptr
             ? WY_ERR_INVALID_HANDLE
             : wy_context_get_frame_stats(window->scene, out);
}

wy_status wy_window_get_present_stats(wy_window* window, wy_present_stats* out) {
  return window == nullptr || window->scene == nullptr
             ? WY_ERR_INVALID_HANDLE
             : wy_context_get_present_stats(window->scene, out);
}

uint32_t wy_window_get_damage_rects(wy_window* window, wy_rect* out, uint32_t capacity) {
  return window == nullptr || window->scene == nullptr
             ? 0
             : wy_context_get_damage_rects(window->scene, out, capacity);
}

wy_status wy_window_dump_tree(wy_window* window, wy_buffer** out) {
  return window == nullptr || window->scene == nullptr ? WY_ERR_INVALID_HANDLE
                                                       : wy_context_dump_tree(window->scene, out);
}

wy_status wy_window_dump_tree_ex(wy_window* window, const wy_tree_dump_desc* desc,
                                 wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wy_context_dump_tree_ex(window->scene, desc, out);
}

wy_status wy_window_dump_display_list(wy_window* window, wy_buffer** out) {
  return window == nullptr || window->scene == nullptr
             ? WY_ERR_INVALID_HANDLE
             : wy_context_dump_display_list(window->scene, out);
}

wy_status wy_window_dump_a11y(wy_window* window, wy_buffer** out) {
  return window == nullptr || window->scene == nullptr ? WY_ERR_INVALID_HANDLE
                                                       : wy_context_dump_a11y(window->scene, out);
}

void wy_window_chrome_metrics_init(wy_window_chrome_metrics* metrics) {
  if (metrics == nullptr) {
    return;
  }
  *metrics = {};
  metrics->struct_size = sizeof(*metrics);
  metrics->titlebar_height = 36.0f;
  metrics->caption_button_width = 46.0f;
  metrics->caption_buttons =
      WY_TITLEBAR_BUTTON_MINIMIZE | WY_TITLEBAR_BUTTON_MAXIMIZE | WY_TITLEBAR_BUTTON_CLOSE;
  metrics->resize_border = 6.0f;
}

wy_status wy_window_set_custom_chrome(wy_window* window, uint8_t enabled) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  const bool enable = enabled != 0;
  if (enable && !window->scene->platform->custom_chrome_available()) {
    wenyi::SetError(window->scene, WY_ERR_UNSUPPORTED,
                    "platform adapter has no custom-chrome route");
    return WY_ERR_UNSUPPORTED;
  }
  if (!window->scene->platform->set_custom_chrome(window->platform_window, enable)) {
    wenyi::SetError(window->scene, WY_ERR_UNSUPPORTED,
                    "platform adapter could not change custom chrome");
    return WY_ERR_UNSUPPORTED;
  }
  window->custom_chrome = enable;
  wy_context_request_frame(window->scene);
  return WY_OK;
}

uint8_t wy_window_get_custom_chrome(wy_window* window) {
  return window != nullptr && window->custom_chrome ? 1 : 0;
}

wy_status wy_window_set_chrome_metrics(wy_window* window, const wy_window_chrome_metrics* metrics) {
  if (window == nullptr || window->scene == nullptr || metrics == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (metrics->struct_size != 0 && metrics->struct_size < sizeof(*metrics)) {
    wenyi::SetError(window->scene, WY_ERR_INVALID_ARGUMENT, "chrome metrics are truncated");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!wenyi::Finite(metrics->titlebar_height) || !wenyi::Finite(metrics->caption_button_width) ||
      !wenyi::Finite(metrics->resize_border) || metrics->titlebar_height < 0.0f ||
      metrics->caption_button_width < 0.0f || metrics->resize_border < 0.0f) {
    wenyi::SetError(window->scene, WY_ERR_INVALID_ARGUMENT, "chrome metrics are invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  window->chrome_metrics = *metrics;
  window->chrome_metrics.struct_size = sizeof(window->chrome_metrics);
  window->chrome_metrics.caption_buttons &=
      (WY_TITLEBAR_BUTTON_MINIMIZE | WY_TITLEBAR_BUTTON_MAXIMIZE | WY_TITLEBAR_BUTTON_CLOSE);
  if (!window->scene->platform->set_chrome_metrics(window->platform_window,
                                                   window->chrome_metrics)) {
    return WY_ERR_UNSUPPORTED;
  }
  return WY_OK;
}

wy_status wy_window_hit_test_chrome(wy_window* window, float x, float y, int32_t* out_region) {
  if (window == nullptr || window->scene == nullptr || out_region == nullptr || !wenyi::Finite(x) ||
      !wenyi::Finite(y)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!window->custom_chrome) {
    return WY_ERR_INVALID_STATE;
  }
  *out_region = static_cast<int32_t>(
      wenyi::HitTestChrome(window->chrome_metrics, static_cast<float>(window->logical_width),
                           static_cast<float>(window->logical_height), x, y, window->maximized,
                           window->fullscreen, true));
  return WY_OK;
}

wy_status wy_window_begin_drag(wy_window* window) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!window->scene->platform->begin_window_drag(window->platform_window)) {
    return WY_ERR_UNSUPPORTED;
  }
  return WY_OK;
}

wy_status wy_window_show_system_menu(wy_window* window, int32_t x, int32_t y) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!window->scene->platform->show_system_menu(window->platform_window, x, y)) {
    return WY_ERR_UNSUPPORTED;
  }
  return WY_OK;
}

wy_status wy_window_request_close(wy_window* window) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wy_window_event event = {};
  wy_window_event_init(&event);
  event.type = WY_WINDOW_EVENT_CLOSE_REQUESTED;
  event.width = window->pixel_width;
  event.height = window->pixel_height;
  event.scale = window->device_scale;
  try {
    window->pending_events.push_back(event);
  } catch (...) {
    wenyi::SetError(window->scene, WY_ERR_OUT_OF_MEMORY, "failed to queue close request");
    return WY_ERR_OUT_OF_MEMORY;
  }
  wy_context_request_frame(window->scene);
  return WY_OK;
}

wy_status wy_window_focus(wy_window* window) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!window->scene->platform->focus_window(window->platform_window)) {
    return WY_ERR_UNSUPPORTED;
  }
  for (wy_window* candidate : window->ctx->app.windows) {
    if (candidate != window && candidate->focused) {
      candidate->focused = false;
      wenyi::SetPlatformTextInputFocus(candidate->scene, false);
    }
  }
  window->focused = true;
  wenyi::SetPlatformTextInputFocus(window->scene, true);
  return WY_OK;
}

wy_status wy_window_raise(wy_window* window) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!window->scene->platform->raise_window(window->platform_window)) {
    return WY_ERR_UNSUPPORTED;
  }
  return WY_OK;
}

wy_status wy_window_set_parent(wy_window* window, wy_window* parent) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (parent != nullptr &&
      (!wenyi::WindowAlive(window->ctx, parent) || parent->ctx != window->ctx)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!window->scene->platform->set_window_parent(
          window->platform_window, parent == nullptr ? nullptr : parent->platform_window)) {
    return WY_ERR_UNSUPPORTED;
  }
  window->parent = parent;
  if (parent == nullptr) {
    window->modal = false;
    window->scene->platform->set_window_modal(window->platform_window, false);
  }
  return WY_OK;
}

wy_status wy_window_set_modal(wy_window* window, uint8_t modal) {
  if (window == nullptr || window->scene == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (modal != 0 && window->parent == nullptr) {
    return WY_ERR_INVALID_STATE;
  }
  if (!window->scene->platform->set_window_modal(window->platform_window, modal != 0)) {
    return WY_ERR_UNSUPPORTED;
  }
  window->modal = modal != 0;
  return WY_OK;
}

uint32_t wy_context_get_window_count(wy_context* ctx) {
  return ctx == nullptr ? 0 : static_cast<uint32_t>(ctx->app.windows.size());
}

wy_window* wy_context_get_window(wy_context* ctx, uint32_t index) {
  if (ctx == nullptr || index >= ctx->app.windows.size()) {
    return nullptr;
  }
  return ctx->app.windows[index];
}

void wy_context_request_quit(wy_context* ctx) {
  if (ctx != nullptr) {
    ctx->app.quit = true;
  }
}

uint8_t wy_context_should_quit(wy_context* ctx) { return ctx != nullptr && ctx->app.quit ? 1 : 0; }

wy_status wy_context_present(wy_context* ctx) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (ctx->window == nullptr || ctx->window->surface == nullptr) {
    wenyi::SetError(ctx, WY_ERR_INVALID_STATE,
                    "context has no framework window; call wy_window_create");
    return WY_ERR_INVALID_STATE;
  }
  return wy_present(ctx, ctx->window->surface);
}

}  // extern "C"
