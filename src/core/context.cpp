// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/component_runtime.h"
#include "core/internal.h"

#include "wenyi/wenyi_diagnostics.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <utility>

#include "adapters/platform_registry.h"
#include "app/app_runtime_internal.h"
#include "core/backend_selection.h"
#include "core/events_internal.h"
#include "layout/box_layout.h"

#undef wy_context_get_info
#include "render/render_backend.h"
#include "render/render_backend_registry.h"
#include "wenyi/wenyi.h"

namespace {

constexpr int32_t kMaxSurfaceDimension = 8192;

bool SameCaptureMeta(const wenyi::CaptureBufferMeta& a, const wenyi::CaptureBufferMeta& b) {
  return a.valid && b.valid && a.frame == b.frame && a.frame_id == b.frame_id &&
         a.content_generation == b.content_generation && a.scale_epoch == b.scale_epoch &&
         a.software_serial == b.software_serial && a.width == b.width && a.height == b.height &&
         a.debug_flags == b.debug_flags && a.render_scale == b.render_scale &&
         a.content_offset_x == b.content_offset_x && a.content_offset_y == b.content_offset_y &&
         a.clear_color.r == b.clear_color.r && a.clear_color.g == b.clear_color.g &&
         a.clear_color.b == b.clear_color.b && a.clear_color.a == b.clear_color.a;
}

wenyi::CaptureBufferMeta MakeCaptureMeta(wy_context* ctx, const wenyi::FrameSnapshot& frame,
                                         bool software_primary) {
  wenyi::CaptureBufferMeta meta;
  if (!software_primary || ctx->frame == nullptr || ctx->dirty || ctx->frame.get() != &frame) {
    return meta;
  }
  meta.frame = &frame;
  meta.frame_id = frame.frame_id;
  meta.content_generation = ctx->content_generation;
  meta.scale_epoch = frame.scale_epoch;
  meta.software_serial = ctx->software_frame.serial;
  meta.width = frame.width;
  meta.height = frame.height;
  meta.debug_flags = ctx->debug_flags;
  meta.render_scale = frame.render_scale;
  meta.content_offset_x = ctx->content_offset_x;
  meta.content_offset_y = ctx->content_offset_y;
  meta.clear_color = frame.clear_color;
  meta.valid = true;
  return meta;
}

// Documented public page/pinch zoom range. The limits keep a reflowed layout
// viewport inside the public 1..8192 dimension cap; pinch changes the painted
// content extent, not the physical render target.
constexpr float kMinZoom = 0.1f;
constexpr float kMaxZoom = 8.0f;

int32_t LayoutExtent(int32_t viewport, float zoom) {
  const float value = static_cast<float>(viewport) / zoom;
  return std::max(1, static_cast<int32_t>(std::lround(value)));
}

// Recomputes the derived layout viewport, combined render scale, letterbox
// offset and cache-scale generation. A layout-size change invalidates layout;
// a pure scale/offset change only invalidates raster caches.
void RefreshScaleState(wy_context* ctx) {
  if (ctx == nullptr) {
    return;
  }
  const uint64_t previous_epoch = ctx->scale_epoch;
  const int32_t previous_layout_width = ctx->layout_width;
  const int32_t previous_layout_height = ctx->layout_height;
  ctx->layout_width = LayoutExtent(ctx->config.width, ctx->page_zoom);
  ctx->layout_height = LayoutExtent(ctx->config.height, ctx->page_zoom);
  const float render_scale = ctx->device_scale * ctx->page_zoom * ctx->pinch_zoom;
  if (render_scale != ctx->render_scale) {
    ctx->render_scale = render_scale;
    ++ctx->scale_epoch;
  }
  // The letterbox offset is anchored to the page-zoom-1 content box: page zoom
  // reflows inside the same physical client area, while pinch scales about the
  // layout viewport origin and therefore leaves the offset unchanged. Snap the
  // origin to physical pixels so a non-integer letterbox remainder does not
  // blur every glyph in the scene.
  const float raw_offset_x = (static_cast<float>(ctx->pixel_width) -
                              static_cast<float>(ctx->config.width) * ctx->device_scale) *
                             0.5f;
  const float raw_offset_y = (static_cast<float>(ctx->pixel_height) -
                              static_cast<float>(ctx->config.height) * ctx->device_scale) *
                             0.5f;
  const float offset_x = std::round(raw_offset_x);
  const float offset_y = std::round(raw_offset_y);
  if (offset_x != ctx->content_offset_x || offset_y != ctx->content_offset_y) {
    ctx->content_offset_x = offset_x;
    ctx->content_offset_y = offset_y;
    ++ctx->scale_epoch;
  }
  const bool layout_changed =
      ctx->layout_width != previous_layout_width || ctx->layout_height != previous_layout_height;
  if (layout_changed) {
    ctx->layout_valid = false;
  }
  if (layout_changed || ctx->scale_epoch != previous_epoch) {
    // A pure DPI/scale change must repaint with the new cache key but must not
    // mark the retained node layout dirty.
    ctx->dirty = true;
    ctx->frame_requested = true;
  }
}

uint32_t SnapshotWidth(const wy_context* ctx) {
  return static_cast<uint32_t>(
      ctx->pixel_width > 0
          ? ctx->pixel_width
          : std::lround(static_cast<float>(ctx->config.width) * ctx->device_scale));
}

uint32_t SnapshotHeight(const wy_context* ctx) {
  return static_cast<uint32_t>(
      ctx->pixel_height > 0
          ? ctx->pixel_height
          : std::lround(static_cast<float>(ctx->config.height) * ctx->device_scale));
}

wy_color SnapshotClearColor(const wy_context* ctx) {
  return ctx->window_backdrop_fallback_active ? ctx->window_backdrop_fallback_color
                                              : wy_color{0, 0, 0, 255};
}

bool SnapshotMatchesContext(const wy_context* ctx, const wenyi::FrameSnapshot& snapshot) {
  if (ctx == nullptr) {
    return false;
  }
  const wy_color clear = SnapshotClearColor(ctx);
  return snapshot.width == SnapshotWidth(ctx) && snapshot.height == SnapshotHeight(ctx) &&
         snapshot.content_offset_x == ctx->content_offset_x &&
         snapshot.content_offset_y == ctx->content_offset_y &&
         snapshot.device_scale == ctx->device_scale && snapshot.page_zoom == ctx->page_zoom &&
         snapshot.pinch_zoom == ctx->pinch_zoom && snapshot.render_scale == ctx->render_scale &&
         snapshot.scale_epoch == ctx->scale_epoch && snapshot.clear_color.r == clear.r &&
         snapshot.clear_color.g == clear.g && snapshot.clear_color.b == clear.b &&
         snapshot.clear_color.a == clear.a;
}

bool ValidZoom(float zoom) { return std::isfinite(zoom) && zoom >= kMinZoom && zoom <= kMaxZoom; }

// Runs one retained layout pass, including the follow-up pass a List needs
// after its visible rows are materialized for the real viewport. The follow-up
// reuses the same layout-pass generation so scroll transforms and derived
// counters describe one committed layout, not two. Three attempts let a list
// nested in an auto-sized ancestor settle without risking an unbounded loop.
uint32_t RunLayoutPass(wy_context* ctx) {
  const auto begin = std::chrono::steady_clock::now();
  for (int attempt = 0; attempt < 4; ++attempt) {
    if (ctx->app.components != nullptr) {
      ctx->app.components->overlay_relayout_requested = false;
    }
    for (int inner = 0; inner < 3; ++inner) {
      wenyi::LayoutTree(ctx, static_cast<float>(ctx->layout_width),
                        static_cast<float>(ctx->layout_height));
      if (!wenyi::SyncListMaterializations(ctx)) {
        break;
      }
    }
    ctx->layout_valid = true;
    ++ctx->layout_passes;
    wenyi::SyncScrollViewports(ctx);
    wenyi::SyncTextEditorViewports(ctx);
    wenyi::SyncComponentExtensions(ctx);
    wenyi::SyncInputCaretMetrics(ctx);
    wenyi::SyncScrollIndicators(ctx);
    if (ctx->app.components != nullptr) {
      ctx->app.components->overlay_relayout_frozen = (attempt == 3);
    }
    wenyi::SyncOverlayPlacements(ctx);
    if (ctx->app.components != nullptr) {
      ctx->app.components->overlay_relayout_frozen = false;
    }
    if (ctx->reveal_focused_editor) {
      ctx->reveal_focused_editor = false;
      if (wenyi::RevealFocusedEditorInScroll(ctx)) {
        wenyi::SyncInputCaretMetrics(ctx);
        wenyi::SyncScrollIndicators(ctx);
      }
    }
    const bool wants_relayout =
        ctx->app.components != nullptr && ctx->app.components->overlay_relayout_requested;
    if (wants_relayout && attempt + 1 < 4) {
      // Match-anchor-width changed the overlay extent; reflow once more with
      // the new width before reporting layout complete.
      ctx->layout_valid = false;
      continue;
    }
    if (wants_relayout && ctx->app.components != nullptr) {
      // Bounded retry exhausted: finalize the last completed layout
      // consistently and stop requesting another pass.
      ctx->app.components->overlay_relayout_requested = false;
    }
    ctx->layout_valid = true;
    wenyi::SyncComponentLayoutEvents(ctx);
    break;
  }
  return wenyi::TimingMicros(std::chrono::steady_clock::now() - begin);
}

void WriteU16(std::FILE* file, uint16_t value) {
  const uint8_t bytes[2] = {static_cast<uint8_t>(value & 0xff),
                            static_cast<uint8_t>((value >> 8) & 0xff)};
  std::fwrite(bytes, 1, sizeof(bytes), file);
}

void WriteU32(std::FILE* file, uint32_t value) {
  const uint8_t bytes[4] = {
      static_cast<uint8_t>(value & 0xff), static_cast<uint8_t>((value >> 8) & 0xff),
      static_cast<uint8_t>((value >> 16) & 0xff), static_cast<uint8_t>((value >> 24) & 0xff)};
  std::fwrite(bytes, 1, sizeof(bytes), file);
}

bool WriteBmp(const wenyi::Image& image, const char* path) {
  if (path == nullptr || image.width == 0 || image.height == 0 || image.rgba.empty()) {
    return false;
  }
  std::FILE* file = std::fopen(path, "wb");
  if (file == nullptr) {
    return false;
  }
  const uint32_t stride = image.width * 4;
  const uint32_t image_size = stride * image.height;
  const uint32_t file_size = 14 + 40 + image_size;
  WriteU16(file, 0x4d42);
  WriteU32(file, file_size);
  WriteU16(file, 0);
  WriteU16(file, 0);
  WriteU32(file, 14 + 40);
  WriteU32(file, 40);
  WriteU32(file, image.width);
  WriteU32(file, image.height);
  WriteU16(file, 1);
  WriteU16(file, 32);
  WriteU32(file, 0);
  WriteU32(file, image_size);
  WriteU32(file, 2835);
  WriteU32(file, 2835);
  WriteU32(file, 0);
  WriteU32(file, 0);
  for (uint32_t row = 0; row < image.height; ++row) {
    const uint32_t y = image.height - 1 - row;
    const uint8_t* source = image.rgba.data() + static_cast<size_t>(y) * image.stride;
    for (uint32_t x = 0; x < image.width; ++x) {
      const uint8_t* pixel = source + static_cast<size_t>(x) * 4;
      const uint8_t bgra[4] = {pixel[2], pixel[1], pixel[0], pixel[3]};
      std::fwrite(bgra, 1, sizeof(bgra), file);
    }
  }
  const bool ok = std::ferror(file) == 0;
  std::fclose(file);
  return ok;
}
const char* kNullDriver = "null";
const char* kNullAdapter = "none";
const char* kSoftwareDriver = "software";
const char* kSoftwareAdapter = "cpu";

bool IsAutoId(std::string_view id) { return id.empty() || id == "auto"; }

bool ValidConfig(const wy_config& config) {
  if (config.width <= 0 || config.height <= 0 || config.width > kMaxSurfaceDimension ||
      config.height > kMaxSurfaceDimension) {
    return false;
  }
  int32_t renderer = 0;
  std::memcpy(&renderer, &config.renderer, sizeof(renderer));
  if (renderer < WY_RENDERER_AUTO || renderer > WY_RENDERER_NULL) {
    return false;
  }
  if (!std::isfinite(config.content_scale) || config.content_scale < 0.0f) {
    return false;
  }
  if (config.output_color_space < WY_OUTPUT_COLOR_SPACE_AUTO ||
      config.output_color_space > WY_OUTPUT_COLOR_SPACE_HDR10_HLG) {
    return false;
  }
  if (!wenyi::ValidPresentMode(config.present_mode)) {
    return false;
  }
  return config.max_frames_in_flight <= wenyi::kMaxFramesInFlight;
}

bool CopyConfig(wy_context* ctx, const wy_config* config) {
  wy_config_init(&ctx->config);
  if (config != nullptr) {
    const uint32_t declared = config->struct_size;
    const size_t copy_size =
        declared == 0 ? sizeof(wy_config) : std::min<size_t>(declared, sizeof(wy_config));
    std::memcpy(&ctx->config, config, copy_size);
  }
  if (!ValidConfig(ctx->config)) {
    return false;
  }
  const size_t gpu_driver_length = wenyi::BoundedCStringLength(ctx->config.gpu_driver);
  const size_t font_dir_length = wenyi::BoundedCStringLength(ctx->config.font_dir);
  const size_t platform_id_length = wenyi::BoundedCStringLength(ctx->config.platform_id);
  const size_t backend_id_length = wenyi::BoundedCStringLength(ctx->config.backend_id);
  if (gpu_driver_length > wenyi::kMaxPublicStringBytes ||
      font_dir_length > wenyi::kMaxPublicStringBytes ||
      platform_id_length > wenyi::kMaxPublicStringBytes ||
      backend_id_length > wenyi::kMaxPublicStringBytes) {
    return false;
  }
  ctx->gpu_driver.assign(ctx->config.gpu_driver == nullptr ? "" : ctx->config.gpu_driver,
                         gpu_driver_length);
  ctx->font_dir.assign(ctx->config.font_dir == nullptr ? "" : ctx->config.font_dir,
                       font_dir_length);
  ctx->requested_platform.assign(ctx->config.platform_id == nullptr ? "" : ctx->config.platform_id,
                                 platform_id_length);
  ctx->requested_backend.assign(ctx->config.backend_id == nullptr ? "" : ctx->config.backend_id,
                                backend_id_length);
  ctx->config.gpu_driver = ctx->gpu_driver.empty() ? nullptr : ctx->gpu_driver.c_str();
  ctx->config.font_dir = ctx->font_dir.empty() ? nullptr : ctx->font_dir.c_str();
  ctx->config.platform_id =
      ctx->requested_platform.empty() ? nullptr : ctx->requested_platform.c_str();
  ctx->config.backend_id =
      ctx->requested_backend.empty() ? nullptr : ctx->requested_backend.c_str();
  ctx->config.struct_size = sizeof(ctx->config);
  return true;
}

}  // namespace

namespace wenyi {

wy_node HitTestNode(wy_context* ctx, const Node* node, float x, float y) {
  if (node == nullptr || !node->visible || !node->enabled ||
      (node->paint_flags & kNodePaintDisplayNotNone) == 0) {
    return 0;
  }
  float local_x = x;
  float local_y = y;
  if ((node->paint_flags & kNodePaintIdentityTransform) == 0) {
    const float* t = node->style.transform;
    const float cx = node->layout.x + node->layout.w * 0.5f;
    const float cy = node->layout.y + node->layout.h * 0.5f;
    const float det = t[0] * t[3] - t[1] * t[2];
    if (!std::isfinite(det) || std::fabs(det) < 1.0e-12f) {
      return 0;
    }
    const float dx = local_x - (t[4] + cx);
    const float dy = local_y - (t[5] + cy);
    local_x = cx + (t[3] * dx - t[2] * dy) / det;
    local_y = cy + (-t[1] * dx + t[0] * dy) / det;
  }
  const wy_style& style = node->style;
  const ComponentData* data = node->extras != nullptr && node->extras->component != nullptr
                                  ? node->extras->component.get()
                                  : nullptr;
  if (data != nullptr && !wenyi::PresenceNodeInteractive(ctx, node->id)) {
    return 0;
  }
  const bool editor_node =
      data != nullptr && (data->type_id == WY_TYPE_INPUT || data->type_id == WY_TYPE_TEXT_AREA);
  const float border_left = style.border_width[3];
  const float border_right = style.border_width[1];
  const float border_top = style.border_width[0];
  const float border_bottom = style.border_width[2];
  wy_rect editor_content = node->layout;
  if (editor_node) {
    editor_content = wy_rect{node->layout.x + border_left + style.padding[3],
                             node->layout.y + border_top + style.padding[0],
                             std::max(0.0f, node->layout.w - border_left - border_right -
                                                style.padding[1] - style.padding[3]),
                             std::max(0.0f, node->layout.h - border_top - border_bottom -
                                                style.padding[0] - style.padding[2])};
  }
  bool can_hit_children = true;
  if (style.overflow_x != WY_OVERFLOW_VISIBLE || style.overflow_y != WY_OVERFLOW_VISIBLE) {
    const float clip_x0 = node->layout.x + border_left;
    const float clip_y0 = node->layout.y + border_top;
    const float clip_x1 = node->layout.x + node->layout.w - border_right;
    const float clip_y1 = node->layout.y + node->layout.h - border_bottom;
    if (local_x < clip_x0 || local_y < clip_y0 || local_x >= clip_x1 || local_y >= clip_y1) {
      can_hit_children = false;
    }
  }
  if (can_hit_children) {
    for (auto it = node->children.rbegin(); it != node->children.rend(); ++it) {
      const Node* child = ctx->nodes.Get(*it);
      if (child == nullptr) {
        continue;
      }
      if (editor_node && (data == nullptr || (child->id != data->scrollbar_track_node &&
                                              child->id != data->scrollbar_thumb_node))) {
        // Editor text content hit-tests only inside the content box so clipped
        // scrolled lines never steal pointer events in the padding/border.
        if (local_x < editor_content.x || local_y < editor_content.y ||
            local_x >= editor_content.x + editor_content.w ||
            local_y >= editor_content.y + editor_content.h) {
          continue;
        }
      }
      if (child->children.empty() && (child->paint_flags & kNodePaintIdentityTransform) != 0) {
        // Leaf children without a transform share the parent's local point;
        // reject them without a recursive call.
        if (!child->visible || !child->enabled ||
            (child->paint_flags & kNodePaintDisplayNotNone) == 0) {
          continue;
        }
        if (local_x >= child->layout.x && local_y >= child->layout.y &&
            local_x < child->layout.x + child->layout.w &&
            local_y < child->layout.y + child->layout.h) {
          return child->id;
        }
        continue;
      }
      const wy_node hit = HitTestNode(ctx, child, local_x, local_y);
      if (hit != 0) {
        return hit;
      }
    }
  }
  if (local_x >= node->layout.x && local_y >= node->layout.y &&
      local_x < node->layout.x + node->layout.w && local_y < node->layout.y + node->layout.h) {
    return node->id;
  }
  return 0;
}

wy_node HitTestSceneNode(wy_context* ctx, wy_node id, float x, float y) {
  return HitTestNode(ctx, FindNode(ctx, id), x, y);
}

AppRuntime::~AppRuntime() = default;

}  // namespace wenyi

wy_context::wy_context()
    : owned_app(std::make_unique<wenyi::AppRuntime>()),
      app(*owned_app),
      nodes(app.nodes),
      meshes(app.meshes),
      textures(app.textures),
      materials(app.materials),
      instances(app.instances),
      fonts(app.fonts),
      default_font(app.default_font),
      font_provider(app.font_provider),
      system_theme(app.system_theme),
      system_theme_valid(app.system_theme_valid),
      backend(app.backend),
      fallback_backend(app.fallback_backend),
      platform(app.platform),
      gpu_driver(app.gpu_driver),
      font_dir(app.font_dir),
      requested_platform(app.requested_platform),
      requested_backend(app.requested_backend),
      platform_id(app.platform_id),
      backend_id(app.backend_id),
      null_renderer(app.null_renderer),
      gpu(app.gpu),
      gpu_requested(app.gpu_requested),
      quit(app.quit) {
  owns_app = true;
  app.owner_thread = std::this_thread::get_id();
  app.components = std::make_unique<wenyi::ComponentRuntime>();
  app.debug = std::make_unique<wenyi::DebugControl>();
  serial = app.next_serial++;
}

wy_context::wy_context(wenyi::AppRuntime& shared, wy_node root)
    : app(shared),
      nodes(shared.nodes),
      meshes(shared.meshes),
      textures(shared.textures),
      materials(shared.materials),
      instances(shared.instances),
      fonts(shared.fonts),
      default_font(shared.default_font),
      font_provider(shared.font_provider),
      system_theme(shared.system_theme),
      system_theme_valid(shared.system_theme_valid),
      backend(shared.backend),
      fallback_backend(shared.fallback_backend),
      platform(shared.platform),
      gpu_driver(shared.gpu_driver),
      font_dir(shared.font_dir),
      requested_platform(shared.requested_platform),
      requested_backend(shared.requested_backend),
      platform_id(shared.platform_id),
      backend_id(shared.backend_id),
      null_renderer(shared.null_renderer),
      gpu(shared.gpu),
      gpu_requested(shared.gpu_requested),
      quit(shared.quit),
      scene_root(root) {
  if (app.components == nullptr) {
    app.components = std::make_unique<wenyi::ComponentRuntime>();
  }
  if (app.debug == nullptr) {
    app.debug = std::make_unique<wenyi::DebugControl>();
  }
  if (app.owner_thread == std::thread::id()) {
    app.owner_thread = std::this_thread::get_id();
  }
  serial = app.next_serial++;
}

wy_context::~wy_context() {
  if (!owns_app) {
    // A window-scoped scene is destroyed by its owning window after that window
    // has detached the scene and removed its nodes. It never owns shared
    // services, so the destructor only releases scene state.
    return;
  }
  wenyi::DestroyContextWindow(this);
  if (platform != nullptr) {
    platform->shutdown();
  }
  wenyi::InspectorShutdown(this);
}

namespace wenyi {

void RecordFrameHistory(wy_context* ctx, uint32_t frame_us) {
  if (ctx == nullptr) {
    return;
  }
  FrameHistory& history = ctx->frame_history;
  FrameHistorySample& sample = history.samples[history.write_index];
  sample = FrameHistorySample{};
  sample.frame_index = ctx->frame_index;
  sample.frame_us = frame_us;
  sample.layout_us = ctx->stats.layout_us;
  sample.paint_us = ctx->stats.paint_us;
  sample.timing_capabilities = ctx->stats.timing_capabilities;
  sample.draw_calls = ctx->stats.draw_calls;
  sample.dirty_rects = ctx->stats.dirty_rects;
  sample.tile_count = ctx->stats.tile_count;
  sample.tile_rasterized = ctx->stats.tile_rasterized;
  sample.tile_cache_hits = ctx->stats.tile_cache_hits;
  sample.tile_cache_misses = ctx->stats.tile_cache_misses;
  sample.tile_draw_calls = ctx->stats.tile_draw_calls;
  sample.layer_cache_hits = ctx->stats.layer_cache_hits;
  sample.layer_cache_misses = ctx->stats.layer_cache_misses;
  sample.layer_cache_entries = ctx->stats.layer_cache_entries;
  sample.layer_cache_bytes = ctx->stats.layer_cache_bytes;
  sample.skipped = ctx->stats.skipped;
  history.write_index = (history.write_index + 1) % kFrameHistoryCapacity;
  if (history.count < kFrameHistoryCapacity) {
    ++history.count;
  }
  ++history.total_samples;
}

void RecordPresentHistory(wy_context* ctx, uint32_t present_us) {
  if (ctx == nullptr) {
    return;
  }
  PresentHistory& history = ctx->present_history;
  PresentHistorySample& sample = history.samples[history.write_index];
  sample = PresentHistorySample{};
  sample.frame_index = ctx->frame_index;
  sample.present_us = present_us;
  sample.raster_us = ctx->stats.raster_us;
  sample.encode_us = ctx->stats.encode_us;
  sample.submit_us = ctx->stats.submit_us;
  sample.present_wait_us = ctx->stats.present_wait_us;
  sample.gpu_wait_us = ctx->stats.gpu_wait_us;
  sample.command_acquire_us = ctx->stats.command_acquire_us;
  sample.gpu_us = ctx->stats.gpu_us;
  sample.timing_capabilities = ctx->stats.timing_capabilities;
  sample.present_mode = ctx->present_stats.present_mode;
  sample.gpu_timing_valid = ctx->stats.gpu_timing_valid;
  const uint64_t cpu_us = static_cast<uint64_t>(sample.raster_us) + sample.encode_us +
                          sample.submit_us + sample.command_acquire_us;
  sample.present_cpu_us = static_cast<uint32_t>(std::min<uint64_t>(cpu_us, 0xffffffffu));
  history.write_index = (history.write_index + 1) % kPresentHistoryCapacity;
  if (history.count < kPresentHistoryCapacity) {
    ++history.count;
  }
  ++history.total_samples;
}

wy_context* CreateWindowScene(wy_context* app, int32_t logical_width, int32_t logical_height,
                              int32_t pixel_width, int32_t pixel_height, float device_scale) {
  if (app == nullptr || logical_width <= 0 || logical_height <= 0 || pixel_width <= 0 ||
      pixel_height <= 0 || !(device_scale > 0.0f)) {
    return nullptr;
  }
  try {
    std::unique_ptr<wy_context> scene(new (std::nothrow) wy_context(app->app, 0));
    if (!scene) {
      return nullptr;
    }
    wy_style root_style = {};
    wy_style_init(&root_style, sizeof(root_style));
    root_style.width.kind = WY_LENGTH_PERCENT;
    root_style.width.value = 100.0f;
    root_style.height.kind = WY_LENGTH_PERCENT;
    root_style.height.value = 100.0f;
    const wy_node root = scene->nodes.Create(0, WY_NODE_BOX, &root_style);
    if (root == 0) {
      return nullptr;
    }
    scene->scene_root = root;
    wenyi::MarkNodeDirty(scene.get(), scene->nodes.Get(root));
    scene->config = app->config;
    scene->config.width = logical_width;
    scene->config.height = logical_height;
    scene->config.content_scale = device_scale;
    scene->layout_width = logical_width;
    scene->layout_height = logical_height;
    scene->device_scale = device_scale;
    scene->page_zoom = 1.0f;
    scene->pinch_zoom = 1.0f;
    scene->render_scale = device_scale;
    scene->pixel_width = pixel_width;
    scene->pixel_height = pixel_height;
    scene->window_logical_width = logical_width;
    scene->window_logical_height = logical_height;
    scene->window_pixel_coordinates = false;
    scene->output_color_space = app->output_color_space;
    scene->hdr_active = false;
    scene->layout_valid = false;
    scene->dirty = false;
    scene->frame_requested = false;
    scene->stats.struct_size = sizeof(scene->stats);
    scene->present_stats.struct_size = sizeof(scene->present_stats);
    return scene.release();
  } catch (...) {
    return nullptr;
  }
}

void DestroyWindowScene(wy_context* scene) {
  if (scene == nullptr || scene->owns_app) {
    return;
  }
  if (scene->scene_root != 0) {
    try {
      wenyi::InvalidateComponentSubtree(scene, scene->scene_root);
    } catch (...) {
    }
    scene->nodes.Destroy(scene->scene_root);
    scene->scene_root = 0;
  }
  delete scene;
}

}  // namespace wenyi

extern "C" {

wy_status wy_context_create_ex(const wy_config* config, wy_context** out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  try {
    auto ctx = std::make_unique<wy_context>();
    static std::atomic<uint64_t> next_serial{1};
    ctx->serial = next_serial.fetch_add(1, std::memory_order_relaxed);
    if (!CopyConfig(ctx.get(), config)) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    ctx->device_scale = ctx->config.content_scale > 0.0f ? ctx->config.content_scale : 1.0f;
    ctx->page_zoom = 1.0f;
    ctx->pinch_zoom = 1.0f;
    ctx->layout_width = ctx->config.width;
    ctx->layout_height = ctx->config.height;
    ctx->layout_valid = false;
    ctx->render_scale = ctx->device_scale;
    ctx->output_color_space = ctx->config.output_color_space == WY_OUTPUT_COLOR_SPACE_AUTO
                                  ? WY_OUTPUT_COLOR_SPACE_SDR_SRGB
                                  : ctx->config.output_color_space;
    ctx->hdr_active = false;
    wenyi::InspectorInitialize(ctx.get());
    ctx->pixel_width = static_cast<int32_t>(
        std::lround(static_cast<float>(ctx->config.width) * ctx->device_scale));
    ctx->pixel_height = static_cast<int32_t>(
        std::lround(static_cast<float>(ctx->config.height) * ctx->device_scale));
    wenyi::InvalidateLayout(ctx.get());

    const wenyi::RenderBackendRegistry& backends = wenyi::BuiltinRenderBackendRegistry();
    if (!IsAutoId(ctx->requested_backend)) {
      ctx->backend = wenyi::CreateRenderBackendById(ctx->requested_backend);
      if (ctx->backend == nullptr) {
        return WY_ERR_UNSUPPORTED;
      }
      ctx->gpu_requested = ctx->backend->kind() == wenyi::RenderBackendKind::kGpu;
      if (!ctx->backend->available_for(ctx->config.gpu_driver)) {
        if (ctx->config.allow_software_fallback == 0) {
          return WY_ERR_UNSUPPORTED;
        }
        ctx->backend = wenyi::CreateRenderBackendById("software");
        ctx->backend_id = "software";
        ctx->gpu = false;
      } else {
        ctx->backend_id = ctx->requested_backend;
        ctx->gpu = ctx->backend->kind() == wenyi::RenderBackendKind::kGpu;
      }
      if (ctx->gpu) {
        ctx->fallback_backend = wenyi::CreateRenderBackendById("software");
      }
    } else if (ctx->config.renderer == WY_RENDERER_GPU) {
      auto gpu_backend = backends.Create("gpu");
      ctx->gpu_requested = true;
      if (gpu_backend != nullptr && gpu_backend->available_for(ctx->config.gpu_driver)) {
        ctx->backend = std::move(gpu_backend);
        ctx->fallback_backend = backends.Create("software");
        ctx->gpu = true;
        ctx->backend_id = "gpu";
      } else if (ctx->config.allow_software_fallback == 0) {
        return WY_ERR_UNSUPPORTED;
      } else {
        ctx->backend = backends.Create("software");
        ctx->fallback_backend = backends.Create("software");
        ctx->gpu = false;
        ctx->backend_id = "software";
      }
    } else if (ctx->config.renderer == WY_RENDERER_AUTO) {
      wenyi::AutoRenderBackendSelection selection = wenyi::SelectAutoRenderBackend(
          backends, ctx->config.headless != 0, ctx->config.gpu_driver,
          ctx->config.allow_software_fallback != 0);
      if (selection.status != WY_OK) {
        return selection.status;
      }
      ctx->backend = std::move(selection.backend);
      ctx->fallback_backend = std::move(selection.fallback_backend);
      ctx->gpu = selection.gpu;
      ctx->gpu_requested = selection.gpu_requested;
      ctx->backend_id = selection.backend_id != nullptr ? selection.backend_id : "";
    } else if (ctx->config.renderer == WY_RENDERER_NULL) {
      ctx->backend = backends.Create("software");
      ctx->gpu = false;
      ctx->null_renderer = true;
      ctx->backend_id = "null";
    } else {
      ctx->backend = backends.Create("software");
      ctx->gpu = false;
      ctx->backend_id = "software";
    }
    if (ctx->backend == nullptr) {
      return WY_ERR_INVALID_STATE;
    }

    if (!IsAutoId(ctx->requested_platform)) {
      ctx->platform = wenyi::CreatePlatformAdapterById(ctx->requested_platform);
      if (ctx->platform == nullptr) {
        return WY_ERR_UNSUPPORTED;
      }
    } else {
      ctx->platform = wenyi::SelectPlatformAdapter(ctx->config.headless != 0);
    }
    if (ctx->platform == nullptr) {
      return WY_ERR_INVALID_STATE;
    }
    const char* platform_id = ctx->platform->id();
    ctx->platform_id.assign(platform_id != nullptr ? platform_id : "");
    try {
      const wenyi::PlatformFontDiscovery discovery = ctx->platform->discover_fonts();
      ctx->font_provider = wenyi::DiscoverFontProvider(ctx->font_dir, discovery.fallback_paths);
    } catch (...) {
      ctx->font_provider = wenyi::DiscoverFontProvider(ctx->font_dir, {});
      ctx->font_provider.font_dir_error = "font discovery failed";
    }
    // Create the provider-backed default before any raster worker starts; the
    // resource store is intentionally not synchronized for font creation.
    wenyi::EnsureContextDefaultFont(ctx.get());
    wy_system_theme_init(&ctx->system_theme);

    wy_style root_style = {};
    wy_style_init(&root_style, sizeof(root_style));
    root_style.width.kind = WY_LENGTH_PERCENT;
    root_style.width.value = 100.0f;
    root_style.height.kind = WY_LENGTH_PERCENT;
    root_style.height.value = 100.0f;
    const wy_node root = wenyi::CreateNode(ctx.get(), 0, WY_NODE_BOX, &root_style);
    if (root == 0) {
      return WY_ERR_OUT_OF_MEMORY;
    }
    ctx->scene_root = root;
    ctx->dirty = false;
    *out = ctx.release();
    return WY_OK;
  } catch (...) {
    return WY_ERR_OUT_OF_MEMORY;
  }
}

wy_context* wy_context_create(const wy_config* config) {
  wy_context* ctx = nullptr;
  return wy_context_create_ex(config, &ctx) == WY_OK ? ctx : nullptr;
}

void wy_context_destroy(wy_context* ctx) { delete ctx; }

wy_status wy_context_run(wy_context* ctx) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wy_context_frame(ctx, 0.0);
}

wy_status wy_context_frame(wy_context* ctx, double dt) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  wenyi::ComponentRuntime* motion_runtime = ctx->app.components.get();
  if (ctx->frame_depth != 0 ||
      (motion_runtime != nullptr && motion_runtime->motion_frame_depth != 0)) {
    wenyi::SetStructuredError(ctx, WY_ERR_REENTRANT, "context frame is already in progress",
                              WY_DOMAIN_STATE, 9, 2, "context.frame");
    return WY_ERR_REENTRANT;
  }
  struct FrameDepthGuard {
    wy_context* ctx;
    wenyi::ComponentRuntime* runtime;
    ~FrameDepthGuard() {
      --ctx->frame_depth;
      if (runtime != nullptr) {
        --runtime->motion_frame_depth;
      }
    }
  } frame_depth_guard{ctx, motion_runtime};
  ++ctx->frame_depth;
  if (motion_runtime != nullptr) {
    ++motion_runtime->motion_frame_depth;
  }
  if (!wenyi::DebugStepAllowed(ctx, WY_DEBUG_STEP_FRAME)) {
    // A paused session does not advance animations or time. The frame stays
    // dirty/requested so resume or a frame step can produce it normally.
    wenyi::InspectorTick(ctx);
    return WY_OK;
  }
  const wenyi::MotionFrameReasons motion = wenyi::ComputeMotionFrameReasons(ctx);
  if (!ctx->dirty && !ctx->frame_requested && !motion.Motion()) {
    // Clean idle contexts skip every motion loop and commit allocation. The
    // inspector transport poll is a bounded no-op when no pipe is attached.
    wenyi::InspectorTick(ctx);
    return WY_OK;
  }
  wenyi::AdvanceTimeBased2D(ctx, dt);
  wenyi::AdvanceAnimations(ctx, dt);
  wenyi::AdvanceStyleTransitions(ctx, dt);
  const wy_status presence_status = wenyi::AdvancePresence(ctx, dt);
  if (presence_status != WY_OK) {
    return presence_status;
  }
  const bool needed = ctx->dirty || ctx->frame_requested;
  const uint32_t flags = ctx->frame_requested ? WY_COMMIT_FORCE : WY_COMMIT_NONE;
  ctx->debug_frame_dt = dt;
  const wy_frame_id frame = wy_context_commit(ctx, flags);
  ctx->debug_frame_dt = 0.0;
  if (needed && frame == 0 && !wenyi::DebugIsPaused(ctx)) {
    return WY_ERR_INVALID_STATE;
  }
  return WY_OK;
}

wy_status wy_context_resize(wy_context* ctx, int32_t logical_width, int32_t logical_height,
                            int32_t pixel_width, int32_t pixel_height, float content_scale) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (logical_width <= 0 || logical_height <= 0 || pixel_width <= 0 || pixel_height <= 0 ||
      logical_width > kMaxSurfaceDimension || logical_height > kMaxSurfaceDimension ||
      pixel_width > kMaxSurfaceDimension || pixel_height > kMaxSurfaceDimension ||
      !std::isfinite(content_scale) || content_scale < 0.0f) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "context resize parameters are invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  // `content_scale` is the physical device scale (physical pixels per layout
  // unit at page zoom 1). Page and pinch zoom are separate state.
  const float scale = content_scale > 0.0f ? content_scale : ctx->device_scale;
  if (scale <= 0.0f || !std::isfinite(scale) || scale > kMaxZoom) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "context resize device scale is invalid");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (LayoutExtent(logical_width, ctx->page_zoom) > kMaxSurfaceDimension ||
      LayoutExtent(logical_height, ctx->page_zoom) > kMaxSurfaceDimension) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "context layout viewport is too large");
    return WY_ERR_INVALID_ARGUMENT;
  }
  const int32_t previous_width = ctx->config.width;
  const int32_t previous_height = ctx->config.height;
  const int32_t previous_pixel_width = ctx->pixel_width;
  const int32_t previous_pixel_height = ctx->pixel_height;
  const float previous_scale = ctx->device_scale;
  ctx->config.width = logical_width;
  ctx->config.height = logical_height;
  ctx->config.content_scale = scale;
  ctx->device_scale = scale;
  ctx->pixel_width = pixel_width;
  ctx->pixel_height = pixel_height;
  // RefreshScaleState invalidates retain layout only when the reflowed layout
  // size changes. A DPI-only change (same logical layout) keeps the retained
  // layout and only advances the raster cache key.
  RefreshScaleState(ctx);
  if (logical_width != previous_width || logical_height != previous_height ||
      pixel_width != previous_pixel_width || pixel_height != previous_pixel_height ||
      scale != previous_scale) {
    // Any frame-metric change, including a pure physical-pixel resize whose
    // rounded letterbox offset and scale epoch stay identical, must rebuild the
    // snapshot before presentation.
    ctx->dirty = true;
    ctx->frame_requested = true;
  }
  // The cached IME geometry is in layout coordinates; reapply it through the
  // new transform immediately so candidate windows follow resize/DPI changes.
  wenyi::ApplyPlatformImeArea(ctx);
  return WY_OK;
}

wy_status wy_context_set_page_zoom(wy_context* ctx, float zoom) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!ValidZoom(zoom)) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "page zoom must be finite and in [0.1, 8.0]");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (zoom == ctx->page_zoom) {
    return WY_OK;
  }
  const int32_t next_width = LayoutExtent(ctx->config.width, zoom);
  const int32_t next_height = LayoutExtent(ctx->config.height, zoom);
  if (next_width > kMaxSurfaceDimension || next_height > kMaxSurfaceDimension) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT,
                    "page zoom produces an oversized layout viewport");
    return WY_ERR_INVALID_ARGUMENT;
  }
  ctx->page_zoom = zoom;
  RefreshScaleState(ctx);
  // The cached IME caret is in layout coordinates; reapply it through the new
  // render scale immediately so the native candidate window does not lag the
  // commit.
  wenyi::ApplyPlatformImeArea(ctx);
  return WY_OK;
}

float wy_context_get_page_zoom(wy_context* ctx) { return ctx == nullptr ? 1.0f : ctx->page_zoom; }

wy_status wy_context_set_pinch_zoom(wy_context* ctx, float zoom) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (!ValidZoom(zoom)) {
    wenyi::SetError(ctx, WY_ERR_INVALID_ARGUMENT, "pinch zoom must be finite and in [0.1, 8.0]");
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (zoom == ctx->pinch_zoom) {
    return WY_OK;
  }
  ctx->pinch_zoom = zoom;
  RefreshScaleState(ctx);
  wenyi::ApplyPlatformImeArea(ctx);
  // Pinch leaves layout untouched, so accessibility bounds can follow the new
  // transform immediately; page zoom waits for the commit that reflows.
  wenyi::A11ySync(ctx);
  return WY_OK;
}

float wy_context_get_pinch_zoom(wy_context* ctx) { return ctx == nullptr ? 1.0f : ctx->pinch_zoom; }

wy_status wy_context_get_scale_info(wy_context* ctx, wy_scale_info* out) {
  if (ctx == nullptr || out == nullptr || !wenyi::ValidStruct(out, sizeof(*out))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  out->struct_size = sizeof(*out);
  out->layout_width = ctx->layout_width;
  out->layout_height = ctx->layout_height;
  out->physical_width = ctx->pixel_width;
  out->physical_height = ctx->pixel_height;
  out->device_scale = ctx->device_scale;
  out->page_zoom = ctx->page_zoom;
  out->pinch_zoom = ctx->pinch_zoom;
  out->render_scale = ctx->render_scale;
  out->content_offset_x = ctx->content_offset_x;
  out->content_offset_y = ctx->content_offset_y;
  out->layout_passes = ctx->layout_passes;
  out->layout_skips = ctx->layout_skips;
  out->scale_epoch = ctx->scale_epoch;
  out->tile_cache_resets = ctx->tile_cache_resets;
  return WY_OK;
}

wy_frame_id wy_context_commit(wy_context* ctx, uint32_t flags) {
  if (ctx == nullptr) {
    return 0;
  }
  // The inspector/AI transport is serviced on the UI thread even while the
  // session is paused, so resume/step commands remain reachable. The
  // reentrancy guard in InspectorTick prevents command-driven commits from
  // recursively servicing the same transport.
  wenyi::InspectorTick(ctx);
  if (!wenyi::DebugConsumeStep(ctx, WY_DEBUG_STEP_FRAME)) {
    return 0;
  }
  // A pending wy_context_request_frame() is a real frame request: commit must
  // honor it even when the caller does not pass WY_COMMIT_FORCE. This keeps the
  // public request-frame/commit loop equivalent to wy_context_frame().
  const bool force = (flags & WY_COMMIT_FORCE) != 0 || ctx->frame_requested;
  if (!ctx->dirty && !force) {
    return 0;
  }

  try {
    const auto commit_begin = std::chrono::steady_clock::now();
    uint32_t layout_us = 0;
    if (!ctx->layout_valid) {
      layout_us = RunLayoutPass(ctx);
    } else {
      ++ctx->layout_skips;
    }

    const uint64_t next_frame = ctx->frame_index + 1;
    const bool reuse_clean_frame = ctx->frame != nullptr && ctx->layout_valid && !ctx->dirty &&
                                   SnapshotMatchesContext(ctx, *ctx->frame);
    const wy_frame_stats previous_stats = ctx->stats;
    const auto paint_begin = std::chrono::steady_clock::now();
    std::unique_ptr<wenyi::FrameSnapshot> snapshot;
    if (reuse_clean_frame) {
      // A forced/requested commit on a clean scene is a new presentable frame
      // with identical commands. Reuse the retained snapshot and its analysis
      // caches instead of traversing the entire tree again.
      ctx->frame->frame_id = next_frame;
      ctx->frame_index = next_frame;
    } else {
      if (ctx->frame_spare != nullptr) {
        snapshot = std::move(ctx->frame_spare);
        wenyi::BuildFrameSnapshotInto(ctx, *snapshot);
      } else {
        snapshot = std::make_unique<wenyi::FrameSnapshot>();
        wenyi::BuildFrameSnapshotInto(ctx, *snapshot);
      }
      snapshot->frame_id = next_frame;
      ctx->frame_spare = std::move(ctx->frame);
      ctx->frame = std::move(snapshot);
      ctx->frame_index = next_frame;
    }
    const auto paint_end = std::chrono::steady_clock::now();

    ctx->stats = {};
    ctx->stats.struct_size = sizeof(ctx->stats);
    ctx->stats.frame_index = ctx->frame_index;
    ctx->stats.layout_us = layout_us;
    ctx->stats.paint_us = reuse_clean_frame ? 0 : wenyi::TimingMicros(paint_end - paint_begin);
    ctx->stats.timing_capabilities = WY_TIMING_CAP_LAYOUT | WY_TIMING_CAP_PAINT;
    ctx->stats.skipped = 0;
    if (reuse_clean_frame) {
      ctx->stats.draw_calls = previous_stats.draw_calls;
      ctx->stats.instances = previous_stats.instances;
      ctx->stats.triangles = previous_stats.triangles;
      ctx->stats.tile_count = previous_stats.tile_count;
      ctx->stats.tile_rasterized = previous_stats.tile_rasterized;
      ctx->stats.tile_cache_hits = previous_stats.tile_cache_hits;
      ctx->stats.tile_cache_misses = previous_stats.tile_cache_misses;
      ctx->stats.tile_draw_calls = previous_stats.tile_draw_calls;
      ctx->stats.gpu_draw_calls = previous_stats.gpu_draw_calls;
      ctx->stats.glyph_atlas_draws = previous_stats.glyph_atlas_draws;
      ctx->stats.glyph_atlas_glyphs = previous_stats.glyph_atlas_glyphs;
      ctx->stats.glyph_path_draws = previous_stats.glyph_path_draws;
      ctx->stats.layer_cache_hits = previous_stats.layer_cache_hits;
      ctx->stats.layer_cache_misses = previous_stats.layer_cache_misses;
      ctx->stats.layer_cache_entries = previous_stats.layer_cache_entries;
      ctx->stats.layer_cache_bytes = previous_stats.layer_cache_bytes;
    }
    ctx->dirty = false;
    ctx->frame_requested = false;
    if (ctx->dirty_tracking_fallback) {
      ctx->nodes.ForEach([](wenyi::Node& node) { node.dirty = false; });
      ctx->dirty_tracking_fallback = false;
    } else {
      for (wy_node handle : ctx->dirty_nodes) {
        wenyi::Node* node = ctx->nodes.Get(handle);
        if (node != nullptr) {
          node->dirty = false;
        }
      }
    }
    ctx->dirty_nodes.clear();
    wenyi::A11ySync(ctx);
    wenyi::DebugAfterFrame(ctx, ctx->debug_frame_dt);
    const auto commit_end = std::chrono::steady_clock::now();
    wenyi::RecordFrameHistory(ctx, wenyi::TimingMicros(commit_end - commit_begin));
    return ctx->frame_index;
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to commit frame");
    return 0;
  }
}

void wy_context_request_frame(wy_context* ctx) {
  if (ctx == nullptr) {
    return;
  }
  if (!wenyi::IsOwnerThread(ctx)) {
    // Retained scene state is owner-thread confined; a foreign-thread request
    // only wakes an owner blocked in an idle native wait. Thin clients can use
    // this path to make cooperative cross-thread work observable promptly
    // without forcing a committed frame or adding a second wake export.
    if (ctx->platform != nullptr) {
      ctx->platform->wake_events();
    }
    return;
  }
  ctx->frame_requested = true;
}

wy_status wy_context_wait_idle(wy_context* ctx, uint32_t timeout_ms) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (ctx->platform != nullptr && ctx->native_window != nullptr && wenyi::IsOwnerThread(ctx)) {
    constexpr uint32_t kInspectorIdlePollMs = 50;
    uint32_t wait_ms = timeout_ms;
    // A connected/configured inspector pipe is serviced by non-blocking ticks;
    // bound idle sleeps while it is present so diagnostics stay responsive.
    // Ordinary application contexts have no inspector pipe and keep full
    // event/deadline-driven sleeps.
    if ((ctx->inspector_pipe != nullptr || ctx->app.inspector_active) &&
        wait_ms > kInspectorIdlePollMs) {
      wait_ms = kInspectorIdlePollMs;
    }
    const bool paused = wenyi::DebugIsPaused(ctx);
    if (ctx->app.application_handle != nullptr && wait_ms > 0 && !paused) {
      uint64_t remaining_ns = 0;
      if (wenyi::app::NextRuntimeWakeRemainingNs(static_cast<wy_app*>(ctx->app.application_handle),
                                                 &remaining_ns)) {
        if (remaining_ns == 0) {
          wait_ms = 0;
        } else {
          const uint64_t remaining_ms = (remaining_ns - 1) / 1000000ull + 1ull;
          if (remaining_ms < wait_ms) {
            wait_ms = static_cast<uint32_t>(remaining_ms);
          }
        }
      }
    }
    (void)ctx->platform->wait_events(ctx->native_window, wait_ms);
  }
  return WY_OK;
}

const char* wy_context_last_error(wy_context* ctx) {
  return ctx == nullptr ? "" : ctx->last_error.c_str();
}

wy_node wy_context_root(wy_context* ctx) { return ctx == nullptr ? 0 : wenyi::SceneRoot(ctx); }

wy_status wy_context_get_info(wy_context* ctx, wy_info* out) {
  constexpr uint32_t kLegacySize =
      static_cast<uint32_t>(offsetof(wy_info, window_backdrop_capabilities));
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const uint32_t declared = out->struct_size == 0 ? kLegacySize : out->struct_size;
  if (declared < kLegacySize ||
      (declared > kLegacySize && declared < static_cast<uint32_t>(sizeof(wy_info)))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_info info = {};
  info.struct_size = sizeof(info);
  if (ctx->null_renderer) {
    info.renderer = WY_RENDERER_NULL;
    info.driver = kNullDriver;
    info.adapter = kNullAdapter;
  } else if (ctx->gpu && ctx->backend != nullptr) {
    info.renderer = WY_RENDERER_GPU;
    info.driver = ctx->backend->driver();
    info.adapter = ctx->backend->adapter();
  } else {
    info.renderer = WY_RENDERER_SOFTWARE;
    info.driver = ctx->backend != nullptr ? ctx->backend->driver() : kSoftwareDriver;
    info.adapter = ctx->backend != nullptr ? ctx->backend->adapter() : kSoftwareAdapter;
  }
  info.pixel_width = ctx->pixel_width > 0
                         ? ctx->pixel_width
                         : static_cast<int32_t>(std::lround(static_cast<float>(ctx->config.width) *
                                                            ctx->device_scale));
  info.pixel_height = ctx->pixel_height > 0
                          ? ctx->pixel_height
                          : static_cast<int32_t>(std::lround(
                                static_cast<float>(ctx->config.height) * ctx->device_scale));
  info.display_scale = ctx->device_scale;
  info.hdr = ctx->hdr_active ? 1 : 0;
  info.output_color_space = ctx->output_color_space;
  info.capabilities =
      ctx->null_renderer ? 0 : (ctx->backend != nullptr ? ctx->backend->capabilities() : 0);
  if (ctx->hdr_active) {
    info.capabilities |= WY_RENDER_CAP_HDR10;
  }
  const bool accelerated_requested = ctx->gpu_requested;
  info.software_fallback =
      accelerated_requested && (!ctx->gpu || ctx->software_fallback_active) ? 1 : 0;
  info.platform_id = ctx->platform_id.c_str();
  info.backend_id = ctx->backend_id.c_str();
  info.input_capabilities = ctx->platform != nullptr ? ctx->platform->input_capabilities() : 0;
  info.service_capabilities = ctx->platform != nullptr ? ctx->platform->service_capabilities() : 0;
  info.system_theme = ctx->system_theme;
  info.system_theme.struct_size = sizeof(info.system_theme);
  info.font_capabilities = 0;
  if (!ctx->font_provider.system_paths.empty()) {
    info.font_capabilities |= WY_FONT_CAP_SYSTEM_FALLBACK;
  }
  if (ctx->font_provider.font_dir_configured && ctx->font_provider.font_dir_available) {
    info.font_capabilities |= WY_FONT_CAP_FONT_DIR;
  }
  if (ctx->font_provider.color_emoji) {
    info.font_capabilities |= WY_FONT_CAP_COLOR_EMOJI;
  }
  info.window_backdrop_capabilities = 0;
  if (ctx->platform != nullptr) {
    uint32_t backdrop_flags = 0;
    if (ctx->platform->window_backdrop_capabilities(ctx->native_window, &backdrop_flags)) {
      info.window_backdrop_capabilities =
          backdrop_flags & (WY_WINDOW_BACKDROP_BLUR | WY_WINDOW_BACKDROP_TINT |
                            WY_WINDOW_BACKDROP_NOISE | WY_WINDOW_BACKDROP_DESATURATE);
    }
  }
  const uint32_t written = std::min<uint32_t>(declared, static_cast<uint32_t>(sizeof(info)));
  std::memcpy(out, &info, written);
  out->struct_size = written;
  return WY_OK;
}

wy_status wy_context_get_frame_stats(wy_context* ctx, wy_frame_stats* out) {
  if (ctx == nullptr || out == nullptr || !wenyi::ValidStruct(out, sizeof(*out))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = ctx->stats;
  out->struct_size = sizeof(*out);
  return WY_OK;
}

wy_status wy_context_get_present_stats(wy_context* ctx, wy_present_stats* out) {
  if (ctx == nullptr || out == nullptr || !wenyi::ValidStruct(out, sizeof(*out))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = ctx->present_stats;
  out->struct_size = sizeof(*out);
  return WY_OK;
}

uint32_t wy_context_get_damage_rects(wy_context* ctx, wy_rect* out, uint32_t capacity) {
  if (ctx == nullptr) {
    return 0;
  }
  const uint32_t count = static_cast<uint32_t>(ctx->damage_rects.size());
  if (out != nullptr && capacity > 0) {
    const uint32_t copy_count = std::min(count, capacity);
    std::copy_n(ctx->damage_rects.begin(), copy_count, out);
  }
  return count;
}

wy_status wy_context_dump_tree(wy_context* ctx, wy_buffer** out) {
  return wy_context_dump_tree_ex(ctx, nullptr, out);
}

wy_status wy_context_dump_tree_ex(wy_context* ctx, const wy_tree_dump_desc* desc, wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wenyi::TreeDumpOptions options;
  if (desc != nullptr) {
    if (desc->struct_size < WY_TREE_DUMP_DESC_MIN_SIZE) {
      return WY_ERR_ABI_STRUCT_TOO_SMALL;
    }
    constexpr uint32_t kValidFlags = WY_TREE_DUMP_PRETTY | WY_TREE_DUMP_SUMMARY;
    constexpr uint32_t kValidKindMask = (1u << (static_cast<uint32_t>(WY_NODE_VIEW3D) + 1u)) - 1u;
    if ((desc->flags & ~kValidFlags) != 0 || desc->reserved != 0 || desc->indent > 16 ||
        (desc->kind_mask & ~kValidKindMask) != 0) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    if (desc->node != 0 && wenyi::FindNode(ctx, desc->node) == nullptr) {
      return WY_ERR_INVALID_HANDLE;
    }
    options.flags = desc->flags;
    options.node = desc->node;
    if (desc->debug_name != nullptr) {
      options.debug_name = desc->debug_name;
    }
    if (desc->debug_name_prefix != nullptr) {
      options.debug_name_prefix = desc->debug_name_prefix;
    }
    options.kind_mask = desc->kind_mask;
    options.indent = desc->indent == 0 ? 2 : desc->indent;
  }
  auto* buffer = new (std::nothrow) wy_buffer();
  if (buffer == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  try {
    buffer->impl.data = wenyi::DumpTree(ctx, options);
  } catch (...) {
    delete buffer;
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to dump tree");
    return WY_ERR_OUT_OF_MEMORY;
  }
  *out = buffer;
  return WY_OK;
}

void wy_context_set_debug_flags(wy_context* ctx, uint32_t flags) {
  if (ctx == nullptr) {
    return;
  }
  ctx->debug_flags = flags;
  ctx->dirty = true;
}

uint32_t wy_context_get_debug_flags(wy_context* ctx) {
  return ctx == nullptr ? 0 : ctx->debug_flags;
}

wy_status wy_context_dump_display_list(wy_context* ctx, wy_buffer** out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  auto* buffer = new (std::nothrow) wy_buffer();
  if (buffer == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  try {
    buffer->impl.data = wenyi::DumpDisplayList(ctx);
  } catch (...) {
    delete buffer;
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to dump display list");
    return WY_ERR_OUT_OF_MEMORY;
  }
  *out = buffer;
  return WY_OK;
}

const char* wy_buffer_data(wy_buffer* buffer, uint32_t* size) {
  if (buffer == nullptr) {
    if (size != nullptr) {
      *size = 0;
    }
    return nullptr;
  }
  if (size != nullptr) {
    *size = static_cast<uint32_t>(buffer->impl.data.size());
  }
  return buffer->impl.data.c_str();
}

void wy_buffer_release(wy_buffer* buffer) { delete buffer; }

wy_status wy_context_capture(wy_context* ctx, wy_image** out) {
  if (ctx == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out = nullptr;
  try {
    const wenyi::FrameSnapshot* frame = ctx->frame.get();
    std::unique_ptr<wenyi::FrameSnapshot> local_frame;
    if (frame == nullptr || ctx->dirty) {
      uint32_t layout_us = 0;
      if (!ctx->layout_valid) {
        layout_us = RunLayoutPass(ctx);
      } else {
        ++ctx->layout_skips;
      }
      const auto paint_begin = std::chrono::steady_clock::now();
      local_frame = wenyi::BuildFrameSnapshot(ctx);
      const auto paint_end = std::chrono::steady_clock::now();
      ctx->stats.layout_us = layout_us;
      ctx->stats.paint_us = wenyi::TimingMicros(paint_end - paint_begin);
      ctx->stats.timing_capabilities |= WY_TIMING_CAP_LAYOUT | WY_TIMING_CAP_PAINT;
      frame = local_frame.get();
    }
    if (frame == nullptr) {
      wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to build capture frame");
      return WY_ERR_INVALID_STATE;
    }
    auto image = std::make_unique<wy_image>();
    if (ctx->capture_pool == nullptr) {
      ctx->capture_pool = std::make_shared<wenyi::CaptureBufferPool>();
    }
    std::shared_ptr<wenyi::CaptureBufferPool> pool = ctx->capture_pool;
    image->capture_pool = pool;
    const bool software_primary =
        ctx->backend != nullptr && ctx->backend->kind() == wenyi::RenderBackendKind::kSoftware;
    wenyi::CaptureBufferMeta desired = MakeCaptureMeta(ctx, *frame, software_primary);
    {
      std::lock_guard<std::mutex> lock(pool->mutex);
      if (!pool->buffer.empty()) {
        image->impl.rgba = std::move(pool->buffer);
        image->capture_meta = pool->meta;
        pool->meta = wenyi::CaptureBufferMeta{};
        const bool overlays_clear = software_primary && ctx->debug_flags == 0 &&
                                    image->capture_meta.debug_flags == 0 &&
                                    ctx->software_frame.debug_flags == 0;
        const bool reusable_cache = overlays_clear && ctx->software_frame.frame_id != 0;
        bool buffer_matches_cache = false;
        if (reusable_cache && image->capture_meta.valid &&
            image->impl.rgba.size() == static_cast<size_t>(frame->width) * frame->height * 4) {
          const wenyi::SoftwareFrameState& cached = ctx->software_frame;
          buffer_matches_cache =
              image->capture_meta.software_serial == cached.serial &&
              image->capture_meta.frame_id == cached.frame_id &&
              image->capture_meta.width == cached.width &&
              image->capture_meta.height == cached.height &&
              image->capture_meta.clear_color.r == cached.clear_color.r &&
              image->capture_meta.clear_color.g == cached.clear_color.g &&
              image->capture_meta.clear_color.b == cached.clear_color.b &&
              image->capture_meta.clear_color.a == cached.clear_color.a &&
              image->capture_meta.scale_epoch == cached.scale_epoch &&
              image->capture_meta.render_scale == frame->render_scale &&
              image->capture_meta.content_generation == cached.content_generation &&
              image->capture_meta.content_offset_x == cached.content_offset_x &&
              image->capture_meta.content_offset_y == cached.content_offset_y &&
              image->capture_meta.debug_flags == cached.debug_flags;
        }
        const bool same_frame = reusable_cache && SameCaptureMeta(image->capture_meta, desired);
        if (same_frame || buffer_matches_cache) {
          // The buffer already holds exactly this frame, or the previous frame
          // represented by the retained tile cache. Keeping the geometry lets
          // the software tile renderer treat unchanged tile hits as already
          // present instead of copying every cached tile back into it.
          image->impl.width = frame->width;
          image->impl.height = frame->height;
          image->impl.stride = frame->width * 4;
          image->impl.tiles_reusable = true;
        } else {
          image->impl.width = 0;
          image->impl.height = 0;
          image->impl.stride = 0;
          image->impl.tiles_reusable = false;
        }
      }
    }
    ctx->stats.raster_us = 0;
    ctx->stats.encode_us = 0;
    ctx->stats.submit_us = 0;
    ctx->stats.present_wait_us = 0;
    ctx->stats.gpu_wait_us = 0;
    ctx->stats.gpu_us = 0;
    ctx->stats.gpu_timing_valid = 0;
    ctx->stats.command_acquire_us = 0;
    ctx->stats.present_tile_blits = 0;
    ctx->stats.frame_target_reused = 0;
    ctx->stats.timing_capabilities &=
        ~(WY_TIMING_CAP_CPU_RASTER | WY_TIMING_CAP_CPU_ENCODE | WY_TIMING_CAP_CPU_SUBMIT |
          WY_TIMING_CAP_PRESENT_WAIT | WY_TIMING_CAP_GPU_WAIT | WY_TIMING_CAP_GPU_TIMESTAMP);
    ctx->last_error.clear();
    ctx->last_error_status = WY_OK;
    auto render_begin = std::chrono::steady_clock::now();
    bool rendered = ctx->backend != nullptr && ctx->backend->render(ctx, *frame, &image->impl);
    const bool primary_rendered = rendered;
    auto render_end = std::chrono::steady_clock::now();
    if (software_primary && rendered) {
      ctx->stats.raster_us = wenyi::TimingMicros(render_end - render_begin);
      ctx->stats.timing_capabilities |= WY_TIMING_CAP_CPU_RASTER;
    }
    ctx->gpu_frame = rendered && ctx->gpu;
    if (!rendered) {
      if (ctx->gpu && ctx->config.allow_software_fallback == 0) {
        if (ctx->last_error_status != WY_OK) {
          return ctx->last_error_status;
        }
        wenyi::SetError(
            ctx, WY_ERR_UNSUPPORTED,
            "GPU frame contains unsupported commands and software fallback is disabled");
        return WY_ERR_UNSUPPORTED;
      }
      if (ctx->fallback_backend != nullptr) {
        render_begin = std::chrono::steady_clock::now();
        rendered = ctx->fallback_backend->render(ctx, *frame, &image->impl);
        render_end = std::chrono::steady_clock::now();
        if (rendered) {
          ctx->stats.raster_us = wenyi::TimingMicros(render_end - render_begin);
          ctx->stats.timing_capabilities |= WY_TIMING_CAP_CPU_RASTER;
        }
      }
    }
    if (!rendered) {
      wenyi::SetError(ctx, WY_ERR_INVALID_STATE, "no renderer backend could draw the frame");
      return WY_ERR_INVALID_STATE;
    }
    ctx->software_fallback_active = ctx->gpu && !ctx->gpu_frame;
    if (!image->impl.rgba.empty()) {
      if (software_primary && primary_rendered) {
        desired.software_serial = ctx->software_frame.serial;
        image->capture_meta = desired;
      } else {
        image->capture_meta = wenyi::CaptureBufferMeta{};
      }
    }
    ctx->last_error.clear();
    ctx->last_error_status = WY_OK;
    *out = image.release();
    return WY_OK;
  } catch (...) {
    wenyi::SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to capture frame");
    return WY_ERR_OUT_OF_MEMORY;
  }
}

const uint8_t* wy_image_data(wy_image* image, uint32_t* width, uint32_t* height, uint32_t* stride) {
  if (image == nullptr) {
    if (width != nullptr) {
      *width = 0;
    }
    if (height != nullptr) {
      *height = 0;
    }
    if (stride != nullptr) {
      *stride = 0;
    }
    return nullptr;
  }
  if (width != nullptr) {
    *width = image->impl.width;
  }
  if (height != nullptr) {
    *height = image->impl.height;
  }
  if (stride != nullptr) {
    *stride = image->impl.stride;
  }
  return image->impl.rgba.data();
}

void wy_image_release(wy_image* image) {
  if (image == nullptr) {
    return;
  }
  if (auto pool = image->capture_pool.lock()) {
    try {
      std::lock_guard<std::mutex> lock(pool->mutex);
      if (pool->buffer.empty()) {
        pool->buffer = std::move(image->impl.rgba);
        if (!pool->buffer.empty()) {
          pool->meta = image->capture_meta;
        } else {
          pool->meta = wenyi::CaptureBufferMeta{};
        }
      }
    } catch (...) {
      // Releasing an image must never throw across the C ABI. A dropped
      // metadata entry only makes the recycled buffer conservative again.
    }
  }
  delete image;
}

wy_status wy_image_save_bmp(const wy_image* image, const char* path) {
  if (image == nullptr || path == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return WriteBmp(image->impl, path) ? WY_OK : WY_ERR_IO;
}

wy_status wy_context_capture_bmp(wy_context* ctx, const char* path) {
  if (ctx == nullptr || path == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_image* image = nullptr;
  const wy_status status = wy_context_capture(ctx, &image);
  if (status != WY_OK || image == nullptr) {
    return status;
  }
  const wy_status save_status = wy_image_save_bmp(image, path);
  wy_image_release(image);
  if (save_status != WY_OK) {
    wenyi::SetError(ctx, WY_ERR_IO, "failed to write BMP capture");
  }
  return save_status;
}

wy_node wy_context_hit_test(wy_context* ctx, float x, float y) {
  if (ctx == nullptr) {
    return 0;
  }
  return wenyi::HitTestSceneNode(ctx, wenyi::SceneRoot(ctx), x, y);
}

}  // extern "C"
