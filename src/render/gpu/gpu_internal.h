// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/internal.h"
#include "gpu_driver.h"
#include "paint/frame_analysis.h"

struct wy_context;

namespace wenyi::gpu {

// Blur/shadow margin around a layer or paint command: the effect rectangle
// grows by this amount on every side.
inline float ShadowEffectMargin(float blur, float shadow_blur, float shadow_offset_x,
                                float shadow_offset_y, float ambient_blur, float ambient_offset_x,
                                float ambient_offset_y) {
  const float layer_blur = std::max(0.0f, blur);
  return std::max({layer_blur + 2.0f,
                   std::max(std::fabs(shadow_offset_x), std::fabs(shadow_offset_y)) +
                       std::max(0.0f, shadow_blur) + layer_blur + 2.0f,
                   std::max(std::fabs(ambient_offset_x), std::fabs(ambient_offset_y)) +
                       std::max(0.0f, ambient_blur) + layer_blur + 2.0f});
}

struct Vertex {
  float x;
  float y;
  float u;
  float v;
  float r;
  float g;
  float b;
  float a;
  float lx;
  float ly;
  float su;
  float sv;
  // Normalized coordinates for the bound clip texture. `su/sv` stay in
  // full-frame coordinates because layer/composite snapshots sample them with
  // screen UVs; clip masks can be bounded, so they need their own target-local
  // fetch coordinates. A white (unclipped) binding uses (0.5, 0.5).
  float cu;
  float cv;
};

// One rounded-rectangle draw packed for the uniform-buffer batch pipeline.
// The layout mirrors the std140 vec4 array consumed by the batch vertex shader
// (nine vec4s per instance): the four exact padded-quad corners (NDC position
// and clip-space UV), the local quad bounds, color, rect bounds, corner radii
// and per-quad meta (opacity, antialias). Because the CPU computes the same
// corner values the vertex-buffer path would produce, baking them into a
// uniform block and expanding the quad in the vertex shader is bit-identical
// while removing the per-frame vertex buffer upload and draw-call churn.
struct RectBatchInstance {
  float ndc01[4];
  float ndc23[4];
  float quad[4];
  float clip01[4];
  float clip23[4];
  float color[4];
  float rect[4];
  float radii[4];
  float meta[4];
};
constexpr uint32_t kMaxRectBatchInstances = 28;
static_assert(sizeof(RectBatchInstance) == 9 * sizeof(float) * 4,
              "rect batch instance must match the std140 vec4 array layout");

struct GpuSegment {
  float a[4];
  float b[4];
};

// Scratch records for the path fragment tiler and stroke binner. They live in
// FrameScratch so steady-state path frames reuse their vector capacities instead
// of allocating per command and per tile.
struct PathSegmentBox {
  float min_x = 0.0f;
  float min_y = 0.0f;
  float max_x = 0.0f;
  float max_y = 0.0f;
  bool valid = false;
};

struct PathPoint {
  float x = 0.0f;
  float y = 0.0f;
};

struct PathContourRange {
  uint32_t begin = 0;
  uint32_t length = 0;
  bool closed = false;
};

struct BackdropEvent {
  float y = 0.0f;
  int delta = 0;
};

struct FillTileJob {
  wy_rect quad = {};
  std::vector<GpuSegment> segments;
  bool has_backdrop = false;
};

// Retained path geometry keyed by the command content hash. Segments are
// emitted in path-local coordinates, so an unchanged command can reuse its
// flattened contour/stroke primitive stream across frames regardless of where
// the target lands. `device_scale` is stored because the flattening tolerance
// is derived from it: the content hash covers the transform, and the explicit
// scale check keeps a cache entry from being reused after a scale-only change.
struct PathGeometryCacheEntry {
  std::vector<GpuSegment> segments;
  float min_x = 0.0f;
  float min_y = 0.0f;
  float max_x = 0.0f;
  float max_y = 0.0f;
  float device_scale = 0.0f;
  bool valid = false;
};

struct Color {
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
  float a = 0.0f;
};

// One placed glyph in an R8 coverage atlas. `u0..v1` are texture coordinates of
// the interior cell (padding excluded); `width`/`height` are bitmap dimensions
// in physical pixels and `x_offset`/`y_offset` are the raster's bearing from
// the integer pen/baseline origin.
struct GlyphAtlasEntry {
  SDL_GPUTexture* texture = nullptr;
  float u0 = 0.0f;
  float v0 = 0.0f;
  float u1 = 0.0f;
  float v1 = 0.0f;
  int width = 0;
  int height = 0;
  int x_offset = 0;
  int y_offset = 0;
  float advance = 0.0f;
};

// A sub-rectangle of an atlas page that must be uploaded before rendering.
// Bytes are tightly packed R8 rows of `width` x `height`.
struct GlyphAtlasUpload {
  SDL_GPUTexture* texture = nullptr;
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> pixels;
};

// Direct-mapped front cache for the glyph atlas entry hash map. Steady text
// reuses the same glyph set every frame, so a small fixed table turns the
// per-glyph unordered_map lookup into an array probe without changing the
// authoritative entry map or the early-hit counters.
struct GlyphAtlasLookupSlot {
  uint64_t key = 0;
  GlyphAtlasEntry entry;
  bool valid = false;
};

// One R8 glyph-atlas page. Pages are append-only for the lifetime of the GPU
// device: shelved cells are never overwritten, so a submission still in flight
// can keep sampling the cells it recorded. A page that fills up stays cached;
// new glyphs move to another page, and the per-glyph texture path remains the
// bounded last-resort fallback.
struct GlyphAtlasPage {
  SDL_GPUTexture* texture = nullptr;
  uint32_t shelf_x = 0;
  uint32_t shelf_y = 0;
  uint32_t shelf_height = 0;
  bool used = false;
};

// Start with 1 MB pages instead of 4 MB so a sparse text frame only allocates
// the coverage it uses; four pages still bound the persistent atlas at 4 MB.
constexpr uint32_t kGlyphAtlasPageSize = 1024;
constexpr uint32_t kMaxGlyphAtlasPages = 4;

enum class PipelineKind : uint8_t {
  kQuad = 0,
  kGlyph,
  kRect,
  kRectUnclipped,
  kPath,
  kPathMask,
  kLayer,
  kRecolor,
  kBlur,
  kComposite,
  kClear,
};

enum class OpKind : uint8_t {
  kDraw = 0,
  kCopy,
  kClear,
  kView3DPass,
};

struct UploadTexture {
  SDL_GPUTexture* texture = nullptr;
  SDL_GPUTransferBuffer* transfer = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;
  // Destination offset inside the texture. Glyph atlas pages upload only the
  // shelf cell that received a new glyph instead of the whole page.
  uint32_t x = 0;
  uint32_t y = 0;
};

struct Target {
  SDL_GPUTexture* texture = nullptr;
  // Content rectangle in frame coordinates. The retained frame target covers
  // the whole frame. Layer/blur/shadow targets only cover their effect
  // rectangle and clip masks only cover clip ∩ parent clip ∩ damage, so clears,
  // blurs, composites and mask fills scale with the affected pixels instead of
  // the surface.
  int32_t x = 0;
  int32_t y = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  // Allocation dimensions of `texture`. They can exceed the content rectangle
  // (width/height) when a pooled effect target is reused through a small size
  // change; sampling must use these dimensions for UV normalization.
  uint32_t texture_width = 0;
  uint32_t texture_height = 0;
  bool mask = false;
  bool needs_clear = true;
  SDL_FColor clear_color = {0.0f, 0.0f, 0.0f, 0.0f};
  // Offscreen View3D attachments. They are null for 2D targets.
  SDL_GPUTexture* depth_texture = nullptr;
  SDL_GPUTexture* id_texture = nullptr;
  SDL_GPUTexture* resolve_texture = nullptr;
  uint32_t pass_width = 0;
  uint32_t pass_height = 0;
  uint32_t pass_sample_count = 1;
};

// One streamed triangle vertex for the View3D pass.
struct View3DVertex {
  float px;
  float py;
  float pz;
  float nx;
  float ny;
  float nz;
  float u;
  float v;
};

// One GPU draw within a View3D pass. Instances are drawn separately so each
// fragment can carry its own 1-based instance id into the ID target.
struct View3DDraw {
  uint32_t first_vertex = 0;
  uint32_t vertex_count = 0;
  wy_texture source_texture = 0;
  SDL_GPUTexture* texture = nullptr;
  SDL_GPUSampler* sampler = nullptr;
  bool cull_backfaces = true;
  std::array<uint8_t, 192> vertex_uniform = {};
  uint32_t vertex_uniform_size = 0;
  std::array<uint8_t, 16> fragment_uniform = {};
  uint32_t fragment_uniform_size = 0;
};

// CPU description and GPU vertex buffers for one offscreen View3D pass.
struct View3DSet {
  std::vector<View3DVertex> vertices;
  std::vector<View3DDraw> draws;
  SDL_GPUBuffer* vertex_buffer = nullptr;
  SDL_GPUTransferBuffer* vertex_transfer = nullptr;
  uint32_t vertex_bytes = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t sample_count = 1;
};

// One device-pixel color tile. `x/y/width/height` describe the tile's content
// rectangle in frame device pixels; `texture` is (width + 2) x (height + 2) and
// stores one pixel of replicate border on each side so linear filtering at a
// tile seam samples the neighboring tile's real pixels instead of clamping.
// `content_hash` covers every command whose expanded bounds touch the tile, so
// a tile whose content is unchanged can keep its texture even when another tile
// of the same frame is re-rasterized.
struct TileEntry {
  SDL_GPUTexture* texture = nullptr;
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint64_t content_hash = 0;
  bool valid = false;
};

// One precomputed tile draw for a scaled present. The swapchain texture is
// write-only, so every tile must still be drawn each present; the plan only
// removes repeated per-tile scale, scissor and uniform arithmetic. `uniform`
// holds the exact eight floats the tile shader consumes for this tile.
struct TileCompositionDraw {
  SDL_GPUTexture* texture = nullptr;
  SDL_Rect scissor = {};
  float uniform[8] = {};
};

// Destination mapping for one scaled present. It is valid while the tile
// generation and the source/destination dimensions match. Content rewrites keep
// the same tile textures, so only tile creation or release advances the
// generation and discards the plan.
struct TileCompositionPlan {
  bool valid = false;
  uint32_t destination_width = 0;
  uint32_t destination_height = 0;
  uint32_t source_width = 0;
  uint32_t source_height = 0;
  uint64_t tile_generation = 0;
  std::vector<TileCompositionDraw> draws;
};

// Cached command-to-tile range for the content-hash grid. The range depends only
// on the command bounds, the effect margin and the tile grid, so an unchanged
// command keeps its range while the grid geometry is unchanged. `hash` is the
// frame-analysis content hash used to decide whether the cached bounds are still
// current.
struct TileCommandRangeCacheEntry {
  uint64_t hash = 0;
  uint32_t x0 = 0;
  uint32_t y0 = 0;
  uint32_t x1 = 0;
  uint32_t y1 = 0;
  bool valid = false;
  bool touches = false;
  bool has_bounds = false;
  bool control = false;
};

// Reusable work records for the tile content-hash grid. Keeping them in
// GpuState avoids allocating several vectors on every scaled present.
struct TileCommandRef {
  uint64_t index = 0;
  uint64_t hash = 0;
};

struct TileRangeCacheWork {
  uint64_t index = 0;
  uint64_t hash = 0;
  uint32_t x0 = 0;
  uint32_t y0 = 0;
  uint32_t x1 = 0;
  uint32_t y1 = 0;
  bool touches = false;
};

struct DirtyTile {
  uint32_t index = 0;
  uint64_t content_hash = 0;
};

struct TileHashGrid {
  std::vector<uint32_t> starts;
  std::vector<TileCommandRef> refs;
};

// Cross-frame layer-key memo. The full layer key hashes every command in the
// subtree with a whole-device-pixel translation removed; when the layer range,
// placement, effect properties, frame scale and every per-command analysis hash
// are unchanged, the previously computed key is still exact and the subtree
// does not need to be rehashed.
struct LayerKeyMemoEntry {
  size_t begin = 0;
  size_t end = 0;
  uint64_t key = 0;
  int32_t origin_x = 0;
  int32_t origin_y = 0;
  wy_rect bounds = {};
  float opacity = 1.0f;
  int32_t blend = 0;
  float blur = 0.0f;
  wy_color shadow_color = {};
  float shadow_offset_x = 0.0f;
  float shadow_offset_y = 0.0f;
  float shadow_blur = 0.0f;
  wy_color shadow_ambient_color = {};
  float shadow_ambient_offset_x = 0.0f;
  float shadow_ambient_offset_y = 0.0f;
  float shadow_ambient_blur = 0.0f;
  float render_scale = 1.0f;
  uint64_t scale_epoch = 0;
  uint32_t frame_width = 0;
  uint32_t frame_height = 0;
  SDL_GPUTextureFormat target_format = SDL_GPU_TEXTUREFORMAT_INVALID;
  std::vector<uint64_t> command_hashes;
  uint64_t last_used_frame = 0;
};

// One retained layer/display-list raster. The texture contains the layer content
// in layer-local device pixels starting at (0, 0); `origin_x/origin_y` record
// the integer device-space placement of that content when it was rasterized.
// A later frame whose key differs only by a whole-device-pixel translation can
// composite the same texture at the new origin. Layer textures are immutable
// once written; a key miss allocates a new entry, so an in-flight submission can
// never observe rewritten cache content.
struct LayerCacheEntry {
  SDL_GPUTexture* texture = nullptr;
  int32_t origin_x = 0;
  int32_t origin_y = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint64_t key = 0;
  uint64_t last_used_frame = 0;
  uint64_t bytes = 0;
};

// A retained present reuses bounded effect targets (layer, shadow, blur
// scratch) across frames. Entries are matched by exact dimensions and format
// and marked used per frame so several differently sized targets can share the
// pool without per-frame allocation churn. Slots follow the frames-in-flight
// bound so an in-flight command buffer never aliases the textures of the frame
// being recorded.
struct TransientTexture {
  SDL_GPUTexture* texture = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;
  SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_INVALID;
  bool mask = false;
  bool used = false;
};

// Persistent per-frame vertex/segment stream buffers. Allocating and releasing
// SDL GPU buffers every frame pushed the Vulkan allocator into sporadic
// defragmentation inside submit, which showed up as a multi-millisecond present
// tail. A small ring (one slot per frame-in-flight plus one) keeps the upload
// path allocation-free in steady state while never rewriting a transfer buffer
// that an in-flight submission may still be reading.
struct StreamBuffer {
  SDL_GPUBuffer* buffer = nullptr;
  SDL_GPUTransferBuffer* transfer = nullptr;
  uint32_t capacity = 0;
};

struct Op {
  OpKind kind = OpKind::kDraw;
  Target* target = nullptr;
  PipelineKind pipeline = PipelineKind::kQuad;
  uint32_t first_vertex = 0;
  uint32_t vertex_count = 0;
  // Rect-batch draws index the frame scratch rect_instances instead of the
  // vertex stream.
  uint32_t rect_index = 0;
  SDL_GPUTexture* texture0 = nullptr;
  SDL_GPUTexture* texture1 = nullptr;
  SDL_GPUTexture* texture2 = nullptr;
  SDL_GPUTexture* texture3 = nullptr;
  SDL_GPUSampler* sampler0 = nullptr;
  std::array<uint8_t, 96> uniform = {};
  uint32_t uniform_size = 0;
  // Copy source/destination origin in pixels. Damage-scoped snapshots copy the
  // destination's visible sub-rectangle instead of the whole target.
  uint32_t copy_source_x = 0;
  uint32_t copy_source_y = 0;
  uint32_t copy_destination_x = 0;
  uint32_t copy_destination_y = 0;
  // Damage draw ops index the compiler-owned scissor array. Zero count means
  // the full target; otherwise the executor draws once per scissor. Rectangles
  // are already in target-local coordinates and limited to the damage rects
  // that intersect this op.
  uint32_t scissor_offset = 0;
  uint32_t scissor_count = 0;
  SDL_GPUTexture* copy_source = nullptr;
  SDL_GPUTexture* copy_destination = nullptr;
  uint32_t copy_width = 0;
  uint32_t copy_height = 0;
  // A kView3DPass renders the set into target (color + depth + id) and, when
  // target->resolve_texture is set, resolves the multisampled color.
  const View3DSet* view3d = nullptr;
};

// Reusable per-frame frame-compiler storage. The GPU state mutex serializes
// frame compilation, so clearing these vectors in place keeps their capacity
// across frames and removes steady-state heap allocations from the encode path.
struct FrameScratch {
  std::vector<Vertex> vertices;
  std::vector<RectBatchInstance> rect_instances;
  std::vector<GpuSegment> segments;
  std::vector<Op> ops;
  std::vector<UploadTexture> uploads;
  std::vector<SDL_Rect> scissors;
  std::vector<const Target*> clip_masks;
  std::vector<wy_rect> damage_rects;
  std::vector<wy_rect> region;
  std::vector<std::vector<wy_rect>> region_stack;
  std::vector<const Target*> target_stack;
  std::vector<const Target*> clip_stack;
  std::vector<wy_rect> mask_region_stack;
  std::vector<wy_rect> clip_work;
  std::vector<std::vector<wy_rect>> clip_work_stack;
  std::vector<PathVerb> clip_verbs;
  std::vector<PathPoint> path_flatten_points;
  std::vector<PathContourRange> path_flatten_contours;
  std::vector<GpuSegment> path_segments;
  std::vector<PathSegmentBox> path_segment_boxes;
  std::vector<GpuSegment> path_tile_segments;
  std::vector<FillTileJob> fill_tile_jobs;
  std::vector<BackdropEvent> backdrop_events;
  // Reused glyph atlas upload staging so a text frame does not allocate a
  // vector per text command.
  std::vector<GlyphAtlasUpload> glyph_uploads;
  // Reused effect-target objects and unpooled texture lists. The compiler
  // resets the target objects before reuse and releases unpooled textures at
  // the end of each frame; keeping the vectors avoids per-frame heap churn.
  std::vector<std::unique_ptr<Target>> effect_targets;
  std::vector<SDL_GPUTexture*> owned_textures;
};

// Per-frame encoding counters for the fill tiler and clip-mask bounds. They are
// internal test/evidence counters (not part of the public ABI): the acceptance
// test reads them through GpuState after a capture and writes the JSON record.
struct FillTilingStats {
  uint32_t fill_commands = 0;
  uint32_t fill_commands_tiled = 0;
  uint32_t fill_tile_draws = 0;
  uint32_t fill_tiling_fallbacks = 0;
  uint64_t fill_source_segments = 0;
  uint64_t fill_tile_segments = 0;
  uint64_t fill_backdrop_segments = 0;
  uint32_t mask_commands = 0;
  uint32_t mask_commands_tiled = 0;
  uint32_t mask_tile_draws = 0;
  uint64_t mask_source_segments = 0;
  uint64_t mask_tile_segments = 0;
  uint64_t mask_backdrop_segments = 0;
  uint32_t clip_mask_targets = 0;
  uint32_t clip_mask_bounded_targets = 0;
  uint32_t clip_mask_empty_targets = 0;
  uint64_t clip_mask_pixels = 0;
  uint64_t clip_mask_bounded_pixels = 0;
  uint64_t clip_mask_fullframe_pixels = 0;
  uint32_t layer_targets_bounded = 0;
  uint64_t layer_target_pixels = 0;
  uint64_t layer_target_fullframe_pixels = 0;
};

struct GpuState {
  std::mutex mutex;
  SDL_GPUDevice* device = nullptr;
  GpuDriver driver = GpuDriver::kVulkan;
  SDL_GPUShaderFormat shader_format = SDL_GPU_SHADERFORMAT_INVALID;
  SDL_GPUShader* vertex_shader = nullptr;
  SDL_GPUShader* rect_vertex_shader = nullptr;
  SDL_GPUShader* quad_shader = nullptr;
  SDL_GPUShader* glyph_shader = nullptr;
  SDL_GPUShader* rect_shader = nullptr;
  SDL_GPUShader* rect_unclipped_shader = nullptr;
  SDL_GPUShader* path_shader = nullptr;
  SDL_GPUShader* layer_shader = nullptr;
  SDL_GPUShader* recolor_shader = nullptr;
  SDL_GPUShader* blur_shader = nullptr;
  SDL_GPUShader* composite_shader = nullptr;
  SDL_GPUShader* output_shader = nullptr;
  SDL_GPUShader* blit_shader = nullptr;
  SDL_GPUShader* tile_shader = nullptr;
  SDL_GPUShader* view3d_vertex_shader = nullptr;
  SDL_GPUShader* view3d_fragment_shader = nullptr;
  SDL_GPUGraphicsPipeline* view3d_cull_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* view3d_nocull_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* view3d_cull_msaa_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* view3d_nocull_msaa_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* quad_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* glyph_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* rect_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* rect_unclipped_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* path_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* path_mask_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* layer_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* recolor_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* blur_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* composite_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* clear_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* output_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* blit_pipeline = nullptr;
  SDL_GPUGraphicsPipeline* tile_pipeline = nullptr;
  SDL_GPUBuffer* output_vertex_buffer = nullptr;
  // One-shot uploads for the persistent white texel and output vertex buffer.
  // The copy is submitted asynchronously; keeping the transfer buffers until
  // device destroy avoids a blocking GPU-idle wait during initialization.
  SDL_GPUTransferBuffer* white_transfer = nullptr;
  SDL_GPUTransferBuffer* output_vertex_transfer = nullptr;
  SDL_GPUSampler* sampler_linear = nullptr;
  SDL_GPUSampler* sampler_nearest = nullptr;
  SDL_GPUTexture* white = nullptr;
  // The retained frame target and all intermediate colour targets use the
  // active backbuffer format. Headless capture uses RGBA8; a real swapchain
  // commonly uses BGRA8, and blitting between mismatched formats does not
  // swizzle channels.
  SDL_GPUTextureFormat target_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  // Physical swapchain format when it differs from the working target.
  SDL_GPUTextureFormat swapchain_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  // 0 = direct SDR blit, 1 = HDR10/PQ output pass, 2 = extended-linear P3 pass.
  int output_mode = 0;
  bool output_hdr = false;
  bool initialized = false;
  bool available = false;
  bool exit_handler_registered = false;
  uint64_t owner_serial = 0;
  uint64_t resource_generation = 0;
  // Every window claimed by this process-wide device. One context per window
  // means several windows may be attached at the same time; detaching one must
  // not release another.
  std::unordered_set<SDL_Window*> surface_windows;
  // Last swapchain configuration per claimed window. Present reuses the
  // configured swapchain instead of re-applying parameters (HDR composition
  // included) on every frame.
  struct SurfaceConfig {
    SDL_GPUSwapchainComposition composition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
    SDL_GPUPresentMode present_mode = SDL_GPU_PRESENTMODE_VSYNC;
    int output_mode = 0;
    // Swapchain format negotiated with the surface parameters. Cached so a
    // steady-state present does not query the window every frame.
    SDL_GPUTextureFormat swapchain_format = SDL_GPU_TEXTUREFORMAT_INVALID;
  };
  std::unordered_map<SDL_Window*, SurfaceConfig> surface_configs;
  // Fast cache for the most recently configured surface. A steady present
  // bypasses map lookups and present-mode revalidation; detach, teardown or an
  // output-format change invalidates it so the authoritative maps still apply.
  SDL_Window* attached_window = nullptr;
  int attached_present_mode = 0;
  int attached_color_space = 0;
  int attached_output_mode = 0;
  bool attached_hdr = false;
  SDL_GPUTextureFormat attached_target_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  SDL_GPUTextureFormat attached_swapchain_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  uint64_t attached_output_generation = 0;
  uint64_t output_format_generation = 0;
  // Applied SDL device-wide submitted-frame bound (1..3). 0 means the SDL
  // default has not been overridden yet.
  uint32_t allowed_frames_in_flight = 0;
  // Effective bound used by the renderer's transient target ring.
  uint32_t frames_in_flight = 2;
  std::unordered_map<uint64_t, SDL_GPUTexture*> image_textures;
  // Legacy per-glyph textures are now only a bounded fallback for glyphs that
  // cannot fit in the atlas. Normal text samples one R8 page through the glyph
  // pipeline.
  std::unordered_map<uint64_t, SDL_GPUTexture*> glyph_textures;
  std::array<GlyphAtlasPage, kMaxGlyphAtlasPages> glyph_atlas_pages;
  std::unordered_map<uint64_t, GlyphAtlasEntry> glyph_atlas_entries;
  static constexpr size_t kGlyphLookupCacheSize = 256;
  uint64_t glyph_atlas_uploads = 0;
  uint64_t glyph_atlas_fallbacks = 0;
  // Cumulative glyph emits that were satisfied by the packed atlas without a
  // raster request. This is the measured saving of the early lookup path.
  uint64_t glyph_atlas_early_hits = 0;
  uint32_t glyph_atlas_page_count = 0;
  // Gradient ramps are immutable for a given description. Retaining them keeps
  // an animated canvas from allocating and uploading a 256-pixel ramp every
  // present.
  std::unordered_map<uint64_t, SDL_GPUTexture*> gradient_textures;
  Target frame_target;
  int frame_width = 0;
  int frame_height = 0;
  // Pooled effect targets, indexed by transient_slot. A slot is reused every
  // other frame; entries are matched by exact dimensions/format and marked
  // used for the current frame so bounded targets of different sizes can share
  // the pool without per-frame allocation churn.
  static constexpr uint32_t kTransientSlots = 3;
  std::array<std::vector<TransientTexture>, kTransientSlots> transient_pools;
  uint32_t transient_slot = 0;
  uint64_t transient_serial = 0;
  bool transient_pool_enabled = true;
  // Four stream slots cover the hard three-frame-in-flight bound plus one so a
  // slot is never rewritten while its previous submission can still read it.
  static constexpr uint32_t kStreamSlots = 4;
  std::array<StreamBuffer, kStreamSlots> vertex_streams;
  std::array<StreamBuffer, kStreamSlots> segment_streams;
  uint32_t stream_slot = 0;
  uint64_t stream_serial = 0;
  // Counters for the in-frame stream path: a steady scene must stop allocating
  // after the first few frames and keep reusing the same slots.
  uint64_t stream_buffer_allocations = 0;
  uint64_t stream_buffer_reuses = 0;
  uint64_t transient_target_allocations = 0;
  uint64_t transient_target_reuses = 0;
  // Bounded per-command path geometry cache. Only commands whose content hash
  // was unchanged since the previous frame are inserted, so an animated path
  // cannot grow this without bound.
  std::unordered_map<uint64_t, PathGeometryCacheEntry> path_geometry_cache;
  uint64_t path_geometry_cache_hits = 0;
  uint64_t path_geometry_cache_misses = 0;
  // Fill-tiling counters and the internal comparison switch used by the W16b2
  // acceptance test to render the same frame with and without tiling.
  FillTilingStats frame_fill_tiling;
  bool path_fill_tiling_enabled = true;
  bool path_stroke_tiling_enabled = true;
  std::vector<TileEntry> tile_entries;
  int tile_columns = 0;
  int tile_rows = 0;
  uint64_t tile_scale_epoch = 0;
  float tile_render_scale = 1.0f;
  uint64_t tile_cache_resets = 0;
  uint64_t tile_frame_hits = 0;
  uint64_t tile_frame_misses = 0;
  // Advanced whenever a tile texture is created or released. A cached scaled
  // composition plan is only reusable for the same generation; rewriting tile
  // contents in place does not change the mapping.
  uint64_t tile_generation = 0;
  TileCompositionPlan tile_composition_plan;
  uint64_t tile_composition_plan_builds = 0;
  uint64_t tile_composition_plan_reuses = 0;
  // Cross-frame command-range memo for the tile content-hash grid. The geometry
  // fields gate the memo; `tile_command_ranges` is indexed by command position.
  std::vector<TileCommandRangeCacheEntry> tile_command_ranges;
  bool tile_range_cache_valid = false;
  int tile_range_columns = 0;
  int tile_range_rows = 0;
  float tile_range_margin = 0.0f;
  uint32_t tile_range_frame_width = 0;
  uint32_t tile_range_frame_height = 0;
  uint64_t tile_range_scale_epoch = 0;
  float tile_range_render_scale = 1.0f;
  uint64_t tile_range_reuses = 0;
  uint64_t tile_range_recomputes = 0;
  // Work counters for the tile content-hash index. `command_refs` is the number
  // of command x tile references actually hashed; `naive_refs` is the old
  // tiles x commands product. `tile_hashes` counts computed per-tile hashes:
  // tiles untouched by damage reuse their retained hash without rehashing.
  uint64_t tile_hash_command_refs = 0;
  uint64_t tile_hash_naive_refs = 0;
  uint64_t tile_hash_tiles = 0;
  bool tile_cache_valid = false;
  bool tile_cache_skipped = false;
  // Retained per-layer/display-list rasters keyed by owner identity, subtree
  // content hash with whole-pixel translation removed, device x zoom scale and
  // layer properties. Entries are immutable after their copy is recorded.
  std::unordered_map<uint64_t, LayerCacheEntry> layer_cache;
  uint64_t layer_cache_bytes = 0;
  uint64_t layer_serial = 0;
  uint64_t layer_frame_hits = 0;
  uint64_t layer_frame_misses = 0;
  uint64_t layer_key_hashes = 0;
  std::unordered_map<uint64_t, LayerKeyMemoEntry> layer_key_memo;
  uint64_t layer_key_memo_hits = 0;
  uint64_t layer_key_memo_misses = 0;
  uint64_t layer_key_memo_commands = 0;
  uint64_t layer_cache_evictions = 0;
  bool layer_cache_enabled = true;
  bool frame_valid = false;
  wy_color frame_clear = {};
  // Exact identity of the retained frame target when the last present skipped
  // all raster work. Cleared whenever a compile or state change can rewrite it.
  const void* retained_snapshot = nullptr;
  uint32_t retained_width = 0;
  uint32_t retained_height = 0;
  wy_color retained_clear = {};
  uint64_t retained_scale_epoch = 0;
  float retained_render_scale = 1.0f;
  float retained_offset_x = 0.0f;
  float retained_offset_y = 0.0f;
  uint32_t retained_debug_flags = 0;
  uint64_t retained_content_generation = 0;
  uint64_t retained_frame_skips = 0;
  std::vector<CommandAnalysis> frame_analysis;
  Image cached_image;
  FrameScratch frame_scratch;
  // Reusable scratch tables are appended after the steady-state fields so the
  // hot per-frame state keeps the same layout offsets.
  TileHashGrid tile_hash_grid_scratch;
  std::vector<TileRangeCacheWork> tile_range_work_scratch;
  std::vector<uint32_t> tile_hash_cursor_scratch;
  std::vector<uint8_t> tile_dirty_candidates_scratch;
  std::vector<DirtyTile> tile_dirty_scratch;
  std::array<GlyphAtlasLookupSlot, kGlyphLookupCacheSize> glyph_lookup_cache;
};

GpuState& State();
void ClearTextureCaches(GpuState& state);
// Releases pooled transient effect targets while keeping the rest of the device
// state intact.
void ReleaseTransientPools(GpuState& state);
// Releases rebuildable per-context/cache/surface resources for an idle process
// while keeping the device, shaders, pipelines and static resources warm for a
// later context. The caller holds GpuState::mutex.
void ReleaseIdleGpuResources(GpuState& state);
// Registers the process-exit cleanup once per process. The caller holds
// GpuState::mutex.
bool RegisterGpuExitHandler(GpuState& state);
void Destroy(GpuState& state);
// Ensures the device exists for the requested backend. A null or empty request
// selects the Vulkan/SPIR-V default. An unknown request name is a hard failure
// rather than a silent fallback. Shaders, pipelines, and feature resources are
// created lazily on first use under GpuState::mutex.
GpuDriver NormalizeDriver(const char* requested, bool* known);
SDL_GPUShader* CreateShader(GpuState& state, const unsigned char* code,
                            unsigned long long code_size, SDL_GPUShaderStage stage,
                            uint32_t samplers, uint32_t storage_buffers, uint32_t uniform_buffers,
                            SDL_GPUShaderFormat format);
SDL_GPUGraphicsPipeline* CreatePipeline(GpuState& state, SDL_GPUShader* vertex,
                                        SDL_GPUShader* fragment, SDL_GPUTextureFormat format,
                                        bool blend, bool vertex_input = true);
// Lazily creates only the shader/pipeline/static resource a feature needs.
// Every entry point assumes the caller holds GpuState::mutex. A creation failure
// leaves the corresponding pointer null and returns false so the frame fails
// explicitly instead of silently dropping draws.
bool EnsureGpuSamplers(GpuState& state);
bool EnsureStaticGpuResources(GpuState& state);
SDL_GPUGraphicsPipeline* EnsurePipeline(GpuState& state, PipelineKind kind);
SDL_GPUGraphicsPipeline* EnsureOutputPipeline(GpuState& state);
SDL_GPUGraphicsPipeline* EnsureBlitPipeline(GpuState& state);
SDL_GPUGraphicsPipeline* EnsureTilePipeline(GpuState& state);
// Creates the minimal common 2D pipeline set needed by an ordinary 2D frame.
// Rare feature pipelines (effects, HDR output, scaled tile, View3D) stay lazy.
// The caller holds GpuState::mutex.
bool PrewarmCommon2DPipelines(GpuState& state);
bool PrepareDevice(GpuState& state, const char* requested_driver);
bool Initialize(GpuState& state);
// Selects the swapchain format and output conversion mode. SDR keeps the
// working target equal to the swapchain format and uses a direct blit; HDR/P3
// keeps an RGBA8 working target and uses the final conversion pass. Pipelines
// bound to the previous target format are released and recreated lazily.
bool SetOutputFormat(GpuState& state, SDL_GPUTextureFormat swapchain_format, int output_mode);
// Acquires the window swapchain with one retry when SDL returns a null texture
// after an Android surface recreation. Updates present acquire/wait counters.
bool AcquireSwapchain(wy_context* ctx, SDL_GPUCommandBuffer* command, SDL_Window* window,
                      SDL_GPUTexture** texture, Uint32* width, Uint32* height);
// Configures the HDR10/BT.2020 PQ conversion pipeline against an offscreen
// R10G10B10A2 target without requiring an HDR10 swapchain. Used to verify the
// conversion shader on backends whose composition path is unavailable.
bool ConfigureHdrConversion(const char* requested_driver);
// Prepares this frame's persistent stream slot. Returns a mapped upload buffer,
// growing the GPU/transfer buffers only when the frame outgrows capacity.
bool PrepareStreamBuffer(GpuState& state, StreamBuffer* stream, SDL_GPUBufferUsageFlags usage,
                         uint64_t bytes, void** mapped);
// Records the frame's buffer and texture uploads in a single copy pass when any
// upload is pending. Rect-batch-only frames upload nothing and skip the pass.
void RecordFrameUploads(SDL_GPUCommandBuffer* command, SDL_GPUTransferBuffer* vertex_transfer,
                        SDL_GPUBuffer* vertex_buffer, uint32_t vertex_bytes,
                        SDL_GPUTransferBuffer* segment_transfer, SDL_GPUBuffer* segment_buffer,
                        uint32_t segment_bytes, const std::vector<UploadTexture>& uploads);
// Blits every valid tile into a destination for the diagnostic composition
// comparison (production present uses the retained full-frame target).
bool PresentOutput(GpuState& state, wy_context* ctx, SDL_GPUCommandBuffer* command,
                   SDL_GPUTexture* swapchain, uint32_t swapchain_width, uint32_t swapchain_height,
                   uint32_t* tile_blits = nullptr);
// Fills a bounded effect target, reusing the current frame's transient pool by
// exact or best-fit allocation extent. `owned_textures` receives unpooled
// textures so the compiler releases them after submission.
bool CreateEffectTarget(GpuState& state, uint32_t frame_width, uint32_t frame_height, bool mask,
                        SDL_FColor clear_color, const wy_rect* bounds, Target* target,
                        std::vector<SDL_GPUTexture*>* owned_textures);
// Converts a downloaded frame-target buffer in the active target format to
// straight RGBA8: channel swizzle for BGRA targets plus alpha unpremultiplication.
void NormalizeReadback(GpuState& state, std::vector<uint8_t>& rgba);
// Diagnostic/test helper for the direct SDR tile present. It composes the
// current tile entries into an offscreen texture through the exact same blit
// path used by PresentOutput and downloads that texture together with the
// retained full-frame target in one command buffer. Both are returned as
// straight RGBA8 so the two present sources can be compared pixel-for-pixel.
// It does not touch the swapchain.
bool CapturePresentSources(std::vector<uint8_t>* tiles, std::vector<uint8_t>* frame,
                           uint32_t* width, uint32_t* height, uint32_t* stride);
// Diagnostic/test helper for scaled partial presentation. It composes the
// retained device-pixel tiles and the retained full-frame target into two
// offscreen textures of `destination_width x destination_height` through the
// same tile shader used by PresentOutput, downloads both and returns them as
// straight RGBA8. A non-zero `tiles` returns false when the tile cache is not
// valid, matching PresentOutput's scaled fallback condition.
bool CaptureScaledPresentSources(std::vector<uint8_t>* tiles, std::vector<uint8_t>* frame,
                                 uint32_t* width, uint32_t* height, uint32_t* stride,
                                 uint32_t source_width, uint32_t source_height,
                                 uint32_t destination_width, uint32_t destination_height);
// Diagnostic/test helper for HDR10 PQ output correctness. It runs the active
// output conversion pass (the same pipeline used to present to an HDR10
// swapchain) into an offscreen texture with the active 10-bit swapchain format,
// downloads it, and returns one 10-bit BT.2020/PQ code value per RGB channel.
// `format` always receives the active swapchain format; the call fails when the
// format is not R10G10B10A2_UNORM or HDR output is not active.
bool CaptureHdrOutput(std::vector<uint16_t>* rgb, uint32_t* width, uint32_t* height,
                      SDL_GPUTextureFormat* format);
const char* DriverLabel();
SDL_GPUTexture* CreateTexture(GpuState& state, uint32_t width, uint32_t height,
                              SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage);
// Hard per-frame budget for full-frame transient targets (frame target, masks,
// layer/blur/composite targets). A frame that exceeds it must fail rather than
// allocate unbounded GPU memory.
uint64_t FullFrameTransientBudgetBytes();
bool FullFrameTransientFits(uint32_t width, uint32_t height, uint32_t bytes_per_pixel);

}  // namespace wenyi::gpu
