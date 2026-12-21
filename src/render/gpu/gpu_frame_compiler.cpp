// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_frame_compiler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/internal.h"
#include "gpu_draw_geometry.h"
#include "gpu_draw_list.h"
#include "gpu_internal.h"
#include "gpu_tile.h"
#include "gpu_view3d.h"
#include "text/font.h"

namespace wenyi::gpu {
namespace {

using gpu::Color;
using gpu::CreateTexture;
using gpu::DrawList;
using gpu::GpuSegment;
using gpu::GpuState;
using gpu::Op;
using gpu::OpKind;
using gpu::PipelineKind;
using gpu::Target;
using gpu::UploadTexture;
using gpu::Vertex;

Color FromWy(wy_color color) {
  return Color{color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, color.a / 255.0f};
}

uint64_t MixKey(uint64_t value) {
  value += 0x9e3779b97f4a7c15ull;
  value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
  value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
  return value ^ (value >> 31);
}

// World-space slack around a clip path's geometric bounds. Analytic AA extends
// at most about one physical pixel past the edge and target bounds are rounded
// outward to whole pixels.
constexpr float kClipMaskPixelMargin = 2.0f;

class FrameCompilerImpl {
 public:
  FrameCompilerImpl(wy_context* ctx, const FrameSnapshot& frame, GpuState& state,
                    Target* main_target, const std::vector<wy_rect>* damage, bool full_clear,
                    const std::vector<CommandAnalysis>* analysis)
      : ctx_(ctx),
        frame_(frame),
        state_(state),
        analysis_(analysis),
        width_(frame.width),
        height_(frame.height),
        draws_(state, frame.width, frame.height),
        owned_textures_(state.frame_scratch.owned_textures),
        target_pool_(state.frame_scratch.effect_targets),
        clip_masks_(state.frame_scratch.clip_masks),
        region_(state.frame_scratch.region),
        region_stack_(state.frame_scratch.region_stack),
        target_stack_(state.frame_scratch.target_stack),
        main_override_(main_target),
        damage_rects_(state.frame_scratch.damage_rects),
        has_damage_(damage != nullptr && !damage->empty()),
        full_clear_(full_clear),
        layer_cache_cold_(state.layer_cache.empty()) {
    region_.clear();
    region_stack_.clear();
    target_stack_.clear();
    damage_rects_.clear();
    owned_textures_.clear();
    target_pool_used_ = 0;
    if (has_damage_) {
      damage_rects_ = *damage;
    }
  }
  ~FrameCompilerImpl() {
    draws_.ReleaseUploads();
    for (auto& set : view3d_sets_) {
      DestroyView3D(state_, set.get());
    }
    view3d_sets_.clear();
    for (SDL_GPUTexture* texture : owned_textures_) {
      if (texture != nullptr) {
        SDL_ReleaseGPUTexture(state_.device, texture);
      }
    }
    owned_textures_.clear();
  }

  bool Compile() {
    if (ctx_ == nullptr || width_ == 0 || height_ == 0) {
      return false;
    }
    if ((ctx_->debug_flags &
         (WY_DEBUG_OVERDRAW | WY_DEBUG_LAYOUT | WY_DEBUG_PAINT | WY_DEBUG_TILES)) != 0) {
      return false;
    }
    clip_masks_.assign(frame_.commands.size(), nullptr);
    if (!PrepareClips()) {
      return false;
    }
    main_ = main_override_ != nullptr ? main_override_
                                      : NewTarget(false, PremultipliedClear(frame_.clear_color));
    if (main_ == nullptr) {
      return false;
    }
    main_->x = 0;
    main_->y = 0;
    main_->width = width_;
    main_->height = height_;
    main_->clear_color = PremultipliedClear(frame_.clear_color);
    if (full_clear_ || main_override_ == nullptr) {
      main_->needs_clear = true;
      EmitClear(main_);
    } else {
      main_->needs_clear = false;
      // A damage-scoped frame only needs the clear under pixels that no earlier
      // opaque draw replaces. The common root background rect fully covers the
      // damaged pixels, so clearing them first would add a redundant draw.
      if (!DrawList::FirstPaintCoversDamage(frame_, damage_rects_, clip_masks_, width_, height_)) {
        for (const wy_rect& rect : damage_rects_) {
          EmitClearRect(main_, rect, frame_.clear_color);
        }
      }
    }
    EnterTarget(main_);
    if (!CompileRange(0, frame_.commands.size(), main_, has_damage_)) {
      return false;
    }
    LeaveTarget();
    return true;
  }

  const std::vector<Vertex>& vertices() const { return draws_.vertices(); }
  const std::vector<GpuSegment>& segments() const { return draws_.segments(); }
  const std::vector<Op>& ops() const { return draws_.ops(); }
  const std::vector<SDL_Rect>& scissors() const { return draws_.scissors(); }
  const std::vector<UploadTexture>& uploads() const { return draws_.uploads(); }
  Target* main_target() const { return main_; }
  uint32_t width() const { return width_; }
  uint32_t height() const { return height_; }
  uint32_t draw_ops() const { return draws_.draw_ops(); }
  uint32_t atlas_draws() const { return draws_.atlas_draws(); }
  uint32_t atlas_glyphs() const { return draws_.atlas_glyphs(); }
  uint32_t path_glyphs() const { return draws_.path_glyphs(); }
  bool has_rect_batches() const { return draws_.HasRectBatches(); }

  void ReleaseUploads() { draws_.ReleaseUploads(); }

 private:
  Target* NewTarget(bool mask, SDL_FColor clear_color, const wy_rect* bounds = nullptr) {
    Target* result = nullptr;
    if (target_pool_used_ < target_pool_.size()) {
      result = target_pool_[target_pool_used_].get();
      if (result == nullptr) {
        target_pool_[target_pool_used_] = std::make_unique<Target>();
        result = target_pool_[target_pool_used_].get();
      }
      if (!CreateEffectTarget(state_, width_, height_, mask, clear_color, bounds, result,
                              &owned_textures_)) {
        return nullptr;
      }
    } else {
      auto target = std::make_unique<Target>();
      if (!CreateEffectTarget(state_, width_, height_, mask, clear_color, bounds, target.get(),
                              &owned_textures_)) {
        return nullptr;
      }
      result = target.get();
      target_pool_.push_back(std::move(target));
    }
    ++target_pool_used_;
    return result;
  }

  static SDL_FColor PremultipliedClear(wy_color color) {
    const float alpha = color.a / 255.0f;
    return SDL_FColor{color.r / 255.0f * alpha, color.g / 255.0f * alpha, color.b / 255.0f * alpha,
                      alpha};
  }

  static uint64_t GradientKey(const PaintGradient& gradient) {
    uint64_t hash = 1469598103934665603ull;
    const auto mix = [&hash](const void* data, size_t size) {
      const auto* bytes = static_cast<const uint8_t*>(data);
      for (size_t index = 0; index < size; ++index) {
        hash ^= bytes[index];
        hash *= 1099511628211ull;
      }
    };
    mix(&gradient.type, sizeof(gradient.type));
    mix(&gradient.spread, sizeof(gradient.spread));
    mix(&gradient.start.x, sizeof(gradient.start.x));
    mix(&gradient.start.y, sizeof(gradient.start.y));
    mix(&gradient.end.x, sizeof(gradient.end.x));
    mix(&gradient.end.y, sizeof(gradient.end.y));
    mix(&gradient.radius, sizeof(gradient.radius));
    mix(&gradient.angle, sizeof(gradient.angle));
    const uint64_t count = gradient.stops.size();
    mix(&count, sizeof(count));
    for (const wy_gradient_stop& stop : gradient.stops) {
      mix(&stop.offset, sizeof(stop.offset));
      mix(&stop.color.r, sizeof(stop.color.r));
      mix(&stop.color.g, sizeof(stop.color.g));
      mix(&stop.color.b, sizeof(stop.color.b));
      mix(&stop.color.a, sizeof(stop.color.a));
    }
    return MixKey(hash);
  }

  SDL_GPUTexture* CreateGradientTexture(const PaintGradient& gradient) {
    if (gradient.stops.empty()) {
      return state_.white;
    }
    const uint64_t key = GradientKey(gradient);
    const auto cached = state_.gradient_textures.find(key);
    if (cached != state_.gradient_textures.end()) {
      return cached->second;
    }
    std::vector<uint8_t> pixels(256 * 4);
    for (int index = 0; index < 256; ++index) {
      const float t = static_cast<float>(index) / 255.0f;
      Color color = {};
      if (t <= gradient.stops.front().offset) {
        color = FromWy(gradient.stops.front().color);
      } else if (t >= gradient.stops.back().offset) {
        color = FromWy(gradient.stops.back().color);
      } else {
        for (size_t stop = 1; stop < gradient.stops.size(); ++stop) {
          if (t <= gradient.stops[stop].offset) {
            const float span = gradient.stops[stop].offset - gradient.stops[stop - 1].offset;
            const float factor =
                span <= 0.000001f ? 0.0f : (t - gradient.stops[stop - 1].offset) / span;
            const Color a = FromWy(gradient.stops[stop - 1].color);
            const Color b = FromWy(gradient.stops[stop].color);
            color = Color{a.r + (b.r - a.r) * factor, a.g + (b.g - a.g) * factor,
                          a.b + (b.b - a.b) * factor, a.a + (b.a - a.a) * factor};
            break;
          }
        }
      }
      pixels[index * 4 + 0] = static_cast<uint8_t>(std::clamp(color.r, 0.0f, 1.0f) * 255.0f);
      pixels[index * 4 + 1] = static_cast<uint8_t>(std::clamp(color.g, 0.0f, 1.0f) * 255.0f);
      pixels[index * 4 + 2] = static_cast<uint8_t>(std::clamp(color.b, 0.0f, 1.0f) * 255.0f);
      pixels[index * 4 + 3] = static_cast<uint8_t>(std::clamp(color.a, 0.0f, 1.0f) * 255.0f);
    }
    SDL_GPUTexture* texture = CreateTexture(state_, 256, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                            SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (texture == nullptr) {
      return state_.white;
    }
    if (!draws_.QueueTextureUpload(texture, 256, 1, pixels)) {
      SDL_ReleaseGPUTexture(state_.device, texture);
      return state_.white;
    }
    if (state_.gradient_textures.size() >= 256) {
      // Keep the live frame's textures valid; an uncached ramp is released
      // with the compiler after the command buffer is submitted.
      owned_textures_.push_back(texture);
    } else {
      state_.gradient_textures[key] = texture;
    }
    return texture;
  }

  SDL_GPUTexture* ImageTexture(wy_texture handle) {
    if (handle == 0) {
      return state_.white;
    }
    const auto found = state_.image_textures.find(handle);
    if (found != state_.image_textures.end()) {
      return found->second;
    }
    const TextureResource* resource = ctx_->textures.Get(handle);
    if (resource == nullptr || resource->width == 0 || resource->height == 0 ||
        resource->rgba.empty()) {
      return state_.white;
    }
    std::vector<uint8_t> tight(static_cast<size_t>(resource->width) * resource->height * 4);
    for (uint32_t y = 0; y < resource->height; ++y) {
      const uint8_t* row = resource->rgba.data() + static_cast<size_t>(y) * resource->stride;
      std::memcpy(tight.data() + static_cast<size_t>(y) * resource->width * 4, row,
                  static_cast<size_t>(resource->width) * 4);
    }
    SDL_GPUTexture* texture =
        CreateTexture(state_, resource->width, resource->height,
                      SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (texture == nullptr) {
      return state_.white;
    }
    if (!draws_.QueueTextureUpload(texture, resource->width, resource->height, tight)) {
      SDL_ReleaseGPUTexture(state_.device, texture);
      return state_.white;
    }
    state_.image_textures[handle] = texture;
    return texture;
  }

  void EmitClear(Target* target) {
    if (target == nullptr) {
      return;
    }
    Op op;
    op.kind = OpKind::kClear;
    op.target = target;
    draws_.ops().push_back(op);
  }

  void EmitClearRect(Target* target, const wy_rect& rect, wy_color clear) {
    if (target == nullptr || rect.w <= 0.0f || rect.h <= 0.0f) {
      return;
    }
    const float alpha = clear.a / 255.0f;
    const Color color{clear.r / 255.0f * alpha, clear.g / 255.0f * alpha, clear.b / 255.0f * alpha,
                      alpha};
    const uint32_t first = static_cast<uint32_t>(draws_.vertices().size());
    AppendWorldQuad(&draws_.vertices(), target, rect.x, rect.y, rect.x + rect.w, rect.y + rect.h,
                    color, static_cast<int>(width_), static_cast<int>(height_));
    std::array<uint8_t, 96> uniform = {};
    draws_.EmitDraw(target, PipelineKind::kClear, state_.white, state_.white, state_.white,
                    state_.white, first, 6, uniform, 0, state_.sampler_linear);
  }

  static wy_rect TargetRect(const Target* target) {
    if (target == nullptr) {
      return wy_rect{};
    }
    return wy_rect{static_cast<float>(target->x), static_cast<float>(target->y),
                   static_cast<float>(target->width), static_cast<float>(target->height)};
  }

  bool IsFullFrameTarget(const Target* target) const {
    return target != nullptr && target->x == 0 && target->y == 0 && target->width == width_ &&
           target->height == height_;
  }

  // Points the draw-list damage scissor at `target`'s required region. A
  // transient target is never scissored: it is cleared before use and its whole
  // content is sampled by its consumer (blur/shadow kernels read outside the
  // changed area), so clipping it at the damage edge would truncate the effect
  // source and make the incremental frame differ from a clean render.
  void SetEmissionRegion(const Target* target) {
    if (target == main_ && has_damage_) {
      region_ = damage_rects_;
      draws_.SetDamageRects(&region_);
    } else if (target == main_) {
      region_.clear();
      draws_.SetDamageRects(nullptr);
    } else {
      region_.assign(1, TargetRect(target));
      draws_.SetDamageRects(nullptr);
    }
  }

  // Enters/leaves a target for command compilation. The work region is the
  // region of the current destination that consumers actually need: the damage
  // rectangles for the retained main target, or the content rectangle of a
  // transient effect target.
  void EnterTarget(const Target* target) {
    region_stack_.push_back(region_);
    target_stack_.push_back(current_target_);
    current_target_ = target;
    SetEmissionRegion(target);
  }

  void LeaveTarget() {
    if (region_stack_.empty()) {
      return;
    }
    region_ = std::move(region_stack_.back());
    region_stack_.pop_back();
    current_target_ = target_stack_.back();
    target_stack_.pop_back();
    draws_.SetDamageRects(current_target_ == main_ && has_damage_ ? &region_ : nullptr);
  }

  // The retained frame target keeps its pixels and only the damage rectangles
  // are cleared. Every transient effect target (including an unbounded
  // full-frame layer) is cleared completely because a blur/shadow kernel may
  // read the target's whole content, and pooled textures carry stale pixels
  // outside the previous content rectangle.
  void ClearRegion(Target* target, wy_color clear) {
    if (target == nullptr) {
      return;
    }
    SetEmissionRegion(target);
    if (target == main_ && !target->mask && has_damage_) {
      target->needs_clear = false;
      for (const wy_rect& rect : damage_rects_) {
        EmitClearRect(target, rect, clear);
      }
      return;
    }
    target->needs_clear = true;
    EmitClear(target);
  }

  void EmitCopy(Target* source, Target* destination, int32_t source_x, int32_t source_y,
                uint32_t width, uint32_t height) {
    if (source == nullptr || destination == nullptr || width == 0 || height == 0) {
      return;
    }
    Op op;
    op.kind = OpKind::kCopy;
    op.copy_source = source->texture;
    op.copy_destination = destination->texture;
    op.copy_source_x = static_cast<uint32_t>(std::max(0, source_x));
    op.copy_source_y = static_cast<uint32_t>(std::max(0, source_y));
    op.copy_width = std::min(width, destination->width);
    op.copy_height = std::min(height, destination->height);
    draws_.ops().push_back(op);
  }

  // Union of `rect` with a region, but as the union of the per-rectangle
  // intersections instead of the bounding box of the whole region. Two disjoint
  // telemetry rectangles therefore do not inflate a layer/effect target across
  // the gap between them. `margin` keeps the AA/blur tail around each region
  // rectangle. An empty region means "nothing is needed".
  bool IntersectRegionUnion(const std::vector<wy_rect>& region, const wy_rect& rect, float margin,
                            wy_rect* out) const {
    if (out == nullptr) {
      return false;
    }
    if (!has_damage_) {
      *out = rect;
      return rect.w > 0.0f && rect.h > 0.0f;
    }
    float x0 = std::numeric_limits<float>::infinity();
    float y0 = std::numeric_limits<float>::infinity();
    float x1 = -std::numeric_limits<float>::infinity();
    float y1 = -std::numeric_limits<float>::infinity();
    bool any = false;
    for (const wy_rect& area : region) {
      const wy_rect expanded = margin > 0.0f ? ExpandRect(area, margin) : area;
      wy_rect intersection;
      if (!IntersectRects(rect, expanded, &intersection)) {
        continue;
      }
      x0 = std::min(x0, intersection.x);
      y0 = std::min(y0, intersection.y);
      x1 = std::max(x1, intersection.x + intersection.w);
      y1 = std::max(y1, intersection.y + intersection.h);
      any = true;
    }
    if (!any || x1 <= x0 || y1 <= y0) {
      return false;
    }
    *out = wy_rect{x0, y0, x1 - x0, y1 - y0};
    return true;
  }

  // Rounds a target rectangle outward to whole pixels and clamps it into the
  // frame and the enclosing mask content. A clip mask must never extend past
  // its parent mask: sampling the parent outside its content rectangle is
  // defined as fully clipped.
  bool AlignTargetRect(wy_rect* rect, const wy_rect& parent) const {
    if (rect == nullptr) {
      return false;
    }
    const float frame_x1 = static_cast<float>(width_);
    const float frame_y1 = static_cast<float>(height_);
    const float parent_x1 = parent.x + parent.w;
    const float parent_y1 = parent.y + parent.h;
    const float x0 = std::floor(std::max({rect->x, parent.x, 0.0f}));
    const float y0 = std::floor(std::max({rect->y, parent.y, 0.0f}));
    const float x1 = std::ceil(std::min({rect->x + rect->w, parent_x1, frame_x1}));
    const float y1 = std::ceil(std::min({rect->y + rect->h, parent_y1, frame_y1}));
    if (x1 <= x0 || y1 <= y0) {
      return false;
    }
    *rect = wy_rect{x0, y0, x1 - x0, y1 - y0};
    return true;
  }

  static wy_rect TransformBounds(const Affine2D& transform, const Bounds& bounds) {
    float x0 = std::numeric_limits<float>::infinity();
    float y0 = std::numeric_limits<float>::infinity();
    float x1 = -std::numeric_limits<float>::infinity();
    float y1 = -std::numeric_limits<float>::infinity();
    const float xs[4] = {bounds.min_x, bounds.max_x, bounds.min_x, bounds.max_x};
    const float ys[4] = {bounds.min_y, bounds.min_y, bounds.max_y, bounds.max_y};
    for (int index = 0; index < 4; ++index) {
      float x = 0.0f;
      float y = 0.0f;
      AffineApply(transform, xs[index], ys[index], &x, &y);
      x0 = std::min(x0, x);
      y0 = std::min(y0, y);
      x1 = std::max(x1, x);
      y1 = std::max(y1, y);
    }
    return wy_rect{x0, y0, x1 - x0, y1 - y0};
  }

  Target* EnsureZeroMask() {
    if (zero_mask_ != nullptr) {
      return zero_mask_;
    }
    const wy_rect one{0.0f, 0.0f, 1.0f, 1.0f};
    zero_mask_ = NewTarget(true, SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f}, &one);
    if (zero_mask_ != nullptr) {
      EmitClear(zero_mask_);
      ++state_.frame_fill_tiling.clip_mask_empty_targets;
    }
    return zero_mask_;
  }

  bool PrepareClips() {
    std::vector<const Target*>& stack = state_.frame_scratch.clip_stack;
    std::vector<wy_rect>& mask_region_stack = state_.frame_scratch.mask_region_stack;
    std::vector<std::vector<wy_rect>>& work_stack = state_.frame_scratch.clip_work_stack;
    std::vector<wy_rect>& work = state_.frame_scratch.clip_work;
    stack.clear();
    mask_region_stack.clear();
    work_stack.clear();
    work.clear();
    if (has_damage_) {
      work = damage_rects_;
    }
    const Target* current = nullptr;
    wy_rect mask_region{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_)};
    // Clip masks are transient targets: their whole content is sampled through
    // target-local UVs, so they are never damage-scissored. Their bounds follow
    // the enclosing target's work region (damage for the retained main target,
    // the layer content rectangle inside a rebuilt shadow/blur layer).
    draws_.SetDamageRects(nullptr);
    FillTilingStats& stats = state_.frame_fill_tiling;
    stats.clip_mask_fullframe_pixels =
        static_cast<uint64_t>(width_) * static_cast<uint64_t>(height_);
    for (size_t index = 0; index < frame_.commands.size(); ++index) {
      const PaintCommand& command = frame_.commands[index];
      clip_masks_[index] = current;
      if (command.kind == PaintCommandKind::kPushLayer) {
        const bool rebuild = !has_damage_ || !ShouldCullRegion(index, work);
        work_stack.push_back(work);
        if (rebuild) {
          wy_rect layer_bounds;
          const bool bounded = CommandLayerBounds(
              index, command.layer.blur, command.layer.shadow_blur, command.layer.shadow_offset_x,
              command.layer.shadow_offset_y, command.layer.shadow_ambient_blur,
              command.layer.shadow_ambient_offset_x, command.layer.shadow_ambient_offset_y,
              &layer_bounds);
          work.assign(1, bounded ? layer_bounds
                                 : wy_rect{0.0f, 0.0f, static_cast<float>(width_),
                                           static_cast<float>(height_)});
        } else {
          work.clear();
        }
        continue;
      }
      if (command.kind == PaintCommandKind::kPopLayer) {
        if (!work_stack.empty()) {
          work = std::move(work_stack.back());
          work_stack.pop_back();
        }
        continue;
      }
      if (command.kind == PaintCommandKind::kPushClipRect ||
          command.kind == PaintCommandKind::kPushClipPath) {
        if (has_damage_ && ShouldCullRegion(index, work)) {
          // The enclosing target already has these pixels; keep the parent mask
          // so skipped child commands have a valid conservative binding.
          stack.push_back(current);
          mask_region_stack.push_back(mask_region);
          continue;
        }
        const Target* parent = current;
        const wy_rect parent_region = mask_region;
        std::vector<PathVerb>& verbs = state_.frame_scratch.clip_verbs;
        verbs.clear();
        Affine2D transform = command.clip.transform;
        if (command.clip.rect) {
          const wy_rect rect = command.clip.rect_value;
          PathVerb move;
          move.kind = PathVerbKind::kMoveTo;
          move.values[0] = rect.x;
          move.values[1] = rect.y;
          verbs.push_back(move);
          PathVerb line;
          line.kind = PathVerbKind::kLineTo;
          line.values[0] = rect.x + rect.w;
          line.values[1] = rect.y;
          verbs.push_back(line);
          line.values[0] = rect.x + rect.w;
          line.values[1] = rect.y + rect.h;
          verbs.push_back(line);
          line.values[0] = rect.x;
          line.values[1] = rect.y + rect.h;
          verbs.push_back(line);
          PathVerb close;
          close.kind = PathVerbKind::kClose;
          verbs.push_back(close);
        } else {
          verbs.assign(command.clip.verbs.begin(), command.clip.verbs.end());
        }
        PaintPath path;
        path.stroke = false;
        path.fill_rule = command.clip.fill_rule;
        path.state.antialias = true;
        std::vector<GpuSegment>& segment_scratch = state_.frame_scratch.path_segments;
        const std::vector<GpuSegment>* segments = nullptr;
        Bounds bounds;
        const bool cacheable =
            analysis_ != nullptr && index < analysis_->size() && (*analysis_)[index].cacheable;
        const uint64_t cache_key =
            analysis_ != nullptr && index < analysis_->size() ? (*analysis_)[index].hash : 0;
        const bool built = ResolvePathGeometryCached(state_, cache_key, cacheable, verbs, path,
                                                     MaxTransformScale(transform), &segment_scratch,
                                                     &segments, &bounds);
        Target* mask = nullptr;
        wy_rect mask_bounds;
        bool have_bounds = built && bounds.valid();
        if (have_bounds) {
          // Two world pixels cover the analytic AA band and pixel snapping.
          mask_bounds = ExpandRect(TransformBounds(transform, bounds), kClipMaskPixelMargin);
          have_bounds = IntersectRects(mask_bounds, parent_region, &mask_bounds) &&
                        AlignTargetRect(&mask_bounds, parent_region);
        }
        if (have_bounds && has_damage_) {
          have_bounds = IntersectRegionUnion(work, mask_bounds, 0.0f, &mask_bounds) &&
                        AlignTargetRect(&mask_bounds, parent_region);
        }
        if (!have_bounds) {
          mask = EnsureZeroMask();
          if (mask == nullptr) {
            return false;
          }
          mask_region = wy_rect{};
        } else {
          mask = NewTarget(true, SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f}, &mask_bounds);
          if (mask == nullptr) {
            return false;
          }
          ++stats.clip_mask_targets;
          const uint64_t pixels =
              static_cast<uint64_t>(mask->width) * static_cast<uint64_t>(mask->height);
          stats.clip_mask_pixels += pixels;
          if (!IsFullFrameTarget(mask)) {
            ++stats.clip_mask_bounded_targets;
            stats.clip_mask_bounded_pixels += pixels;
          }
          mask_region = TargetRect(mask);
          EmitClear(mask);
          if (!draws_.EmitPathMaskPrimitives(*segments, bounds, transform,
                                             command.clip.fill_rule == WY_FILL_EVENODD, mask,
                                             parent)) {
            return false;
          }
        }
        clip_masks_[index] = mask;
        stack.push_back(parent);
        mask_region_stack.push_back(parent_region);
        current = mask;
      } else if (command.kind == PaintCommandKind::kPopClip) {
        if (!stack.empty()) {
          current = stack.back();
          stack.pop_back();
          mask_region = mask_region_stack.back();
          mask_region_stack.pop_back();
        } else {
          current = nullptr;
          mask_region =
              wy_rect{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_)};
        }
      }
    }
    return true;
  }

  // Full (damage-independent) effect rectangle a layer must cover. A layer that
  // is rebuilt for a partial update uses this same rectangle (see the note
  // below) so its raster geometry and content match a clean render byte for
  // byte; cache keys and placements also use it so an integer device-pixel
  // translation is the only difference between a cached layer and its later
  // placement.
  bool CommandLayerBounds(size_t index, float blur, float shadow_blur, float shadow_offset_x,
                          float shadow_offset_y, float ambient_blur, float ambient_offset_x,
                          float ambient_offset_y, wy_rect* out) const {
    if (out == nullptr || analysis_ == nullptr || index >= analysis_->size() ||
        !(*analysis_)[index].has_bounds) {
      return false;
    }
    const float margin = ShadowEffectMargin(blur, shadow_blur, shadow_offset_x, shadow_offset_y,
                                            ambient_blur, ambient_offset_x, ambient_offset_y);
    *out = ExpandRect((*analysis_)[index].bounds, margin);
    return out->w > 0.0f && out->h > 0.0f;
  }

  bool TryLayerCacheHit(size_t begin, uint64_t key, const wy_rect& bounds, Target* target) {
    if (!state_.layer_cache_enabled || analysis_ == nullptr || begin >= analysis_->size()) {
      return false;
    }
    auto it = state_.layer_cache.find(key);
    if (it == state_.layer_cache.end() || it->second.texture == nullptr) {
      ++state_.layer_frame_misses;
      return false;
    }
    const int origin_x = static_cast<int>(std::floor(bounds.x));
    const int origin_y = static_cast<int>(std::floor(bounds.y));
    Target cached;
    cached.texture = it->second.texture;
    cached.x = origin_x;
    cached.y = origin_y;
    cached.width = it->second.width;
    cached.height = it->second.height;
    cached.texture_width = it->second.width;
    cached.texture_height = it->second.height;
    cached.mask = false;
    cached.needs_clear = false;
    const PaintCommand& command = frame_.commands[begin];
    if (!ApplyEffects(&cached, command.layer.opacity, command.layer.blur, command.layer.blend,
                      command.layer.shadow_color, command.layer.shadow_offset_x,
                      command.layer.shadow_offset_y, command.layer.shadow_blur,
                      command.layer.shadow_ambient_color, command.layer.shadow_ambient_offset_x,
                      command.layer.shadow_ambient_offset_y, command.layer.shadow_ambient_blur,
                      target)) {
      return false;
    }
    it->second.last_used_frame = state_.layer_serial;
    ++state_.layer_frame_hits;
    return true;
  }

  void StoreLayerCache(uint64_t key, const wy_rect& bounds, Target* layer) {
    if (!state_.layer_cache_enabled || layer == nullptr || layer->texture == nullptr) {
      return;
    }
    const uint64_t entry_bytes = static_cast<uint64_t>(layer->width) * layer->height * 4ull;
    // Never exceed the byte or entry bound while recording. Older entries are
    // evicted at the next frame boundary, where releasing them cannot invalidate
    // the command buffer currently being recorded.
    if (state_.layer_cache.size() >= 96 ||
        state_.layer_cache_bytes + entry_bytes > LayerCacheCapacityBytes()) {
      return;
    }
    const int origin_x = static_cast<int>(std::floor(bounds.x));
    const int origin_y = static_cast<int>(std::floor(bounds.y));
    SDL_GPUTexture* texture =
        CreateTexture(state_, layer->width, layer->height, state_.target_format,
                      SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (texture == nullptr) {
      return;
    }
    Op copy;
    copy.kind = OpKind::kCopy;
    copy.copy_source = layer->texture;
    copy.copy_destination = texture;
    copy.copy_width = layer->width;
    copy.copy_height = layer->height;
    draws_.ops().push_back(copy);
    LayerCacheEntry entry;
    entry.texture = texture;
    entry.origin_x = origin_x;
    entry.origin_y = origin_y;
    entry.width = layer->width;
    entry.height = layer->height;
    entry.key = key;
    entry.last_used_frame = state_.layer_serial;
    entry.bytes = entry_bytes;
    state_.layer_cache_bytes += entry.bytes;
    state_.layer_cache.insert_or_assign(key, entry);
  }

  bool CompileRange(size_t begin, size_t end, Target* target, bool cull_static) {
    for (size_t index = begin; index < end; ++index) {
      const PaintCommand& command = frame_.commands[index];
      if (index >= clip_masks_.size()) {
        return false;
      }
      // The retained main target only needs commands that intersect the damage
      // region. A transient effect target is rebuilt from transparent and its
      // whole content is sampled by the parent blur/shadow, so inside it the
      // work region is the target content rectangle: commands outside the
      // damaged area but inside the layer must still be painted, or the effect
      // source would be truncated and the incremental frame would differ from a
      // clean render. Layers are all-or-nothing: if the group intersects the
      // work region it is rebuilt completely; if it does not, skip the whole
      // subtree.
      if (cull_static && ShouldCullRegion(index, region_)) {
        if (command.kind == PaintCommandKind::kPushLayer) {
          index = FindLayerEnd(index, end);
        }
        continue;
      }
      const Target* clip = clip_masks_[index];
      switch (command.kind) {
        case PaintCommandKind::kPushClipRect:
        case PaintCommandKind::kPushClipPath:
        case PaintCommandKind::kPopClip:
          break;
        case PaintCommandKind::kPushLayer: {
          const size_t match = FindLayerEnd(index, end);
          wy_rect full_bounds;
          const bool bounded = CommandLayerBounds(
              index, command.layer.blur, command.layer.shadow_blur, command.layer.shadow_offset_x,
              command.layer.shadow_offset_y, command.layer.shadow_ambient_blur,
              command.layer.shadow_ambient_offset_x, command.layer.shadow_ambient_offset_y,
              &full_bounds);
          // A cache texture is only reusable for opacity/shadow/blend layers:
          // blur is applied in place to the layer texture, which would mutate a
          // retained image. Clipped layers are excluded because their pixels
          // depend on a clip mask outside the subtree key.
          const bool cache_eligible = state_.layer_cache_enabled && bounded &&
                                      analysis_ != nullptr && index < analysis_->size() &&
                                      (*analysis_)[index].has_bounds &&
                                      clip_masks_[index] == nullptr && command.layer.blur <= 0.0f;
          // The key hashes the whole layer subtree. A layer whose command range
          // already contains a non-cacheable command cannot hit and skips the
          // hash entirely; a cold cache cannot hit either. On a miss the key is
          // computed once and reused for the store.
          uint64_t layer_key = 0;
          bool have_layer_key = false;
          bool layer_content_changed = false;
          if (cache_eligible && state_.frame_valid &&
              state_.frame_analysis.size() == analysis_->size()) {
            for (size_t scan = index; scan <= match && scan < analysis_->size(); ++scan) {
              if (!(*analysis_)[scan].cacheable) {
                layer_content_changed = true;
                break;
              }
            }
          }
          if (cache_eligible) {
            if (layer_content_changed) {
              ++state_.layer_frame_misses;
            } else if (layer_cache_cold_) {
              ++state_.layer_frame_misses;
            } else {
              layer_key = LayerCacheKeyFor(state_, frame_, *analysis_, width_, height_, index,
                                           match, full_bounds);
              have_layer_key = true;
              if (TryLayerCacheHit(index, layer_key, full_bounds, target)) {
                index = match;
                break;
              }
            }
          }
          Target* layer = NewTarget(false, SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f},
                                    bounded ? &full_bounds : nullptr);
          if (layer == nullptr) {
            return false;
          }
          if (bounded) {
            ++state_.frame_fill_tiling.layer_targets_bounded;
          }
          state_.frame_fill_tiling.layer_target_pixels +=
              static_cast<uint64_t>(layer->width) * layer->height;
          state_.frame_fill_tiling.layer_target_fullframe_pixels +=
              static_cast<uint64_t>(width_) * height_;
          EnterTarget(layer);
          ClearRegion(layer, wy_color{0, 0, 0, 0});
          if (!CompileRange(index + 1, match, layer, has_damage_)) {
            return false;
          }
          LeaveTarget();
          // A rebuilt layer covers its full effect rectangle, so its transparent
          // target holds the complete subtree content. Only a full compile
          // stores it: a damage-driven rebuild is usually one frame of an
          // animation and would fill the retained-cache budget with textures
          // that are never hit again (measured on the scenario demo: 64 MB of
          // one-shot chart layers). The next full compile warms the cache.
          if (cache_eligible && !has_damage_) {
            if (!have_layer_key) {
              layer_key = LayerCacheKeyFor(state_, frame_, *analysis_, width_, height_, index,
                                           match, full_bounds);
            }
            StoreLayerCache(layer_key, full_bounds, layer);
          }
          if (!ApplyEffects(layer, command.layer.opacity, command.layer.blur, command.layer.blend,
                            command.layer.shadow_color, command.layer.shadow_offset_x,
                            command.layer.shadow_offset_y, command.layer.shadow_blur,
                            command.layer.shadow_ambient_color,
                            command.layer.shadow_ambient_offset_x,
                            command.layer.shadow_ambient_offset_y,
                            command.layer.shadow_ambient_blur, target)) {
            return false;
          }
          index = match;
          break;
        }
        case PaintCommandKind::kPopLayer:
          break;
        case PaintCommandKind::kRect: {
          if (!CompilePaint(command, target, clip, command.rect.state, index)) {
            return false;
          }
          break;
        }
        case PaintCommandKind::kPath: {
          if (!CompilePaint(command, target, clip, command.path.state, index)) {
            return false;
          }
          break;
        }
        case PaintCommandKind::kImage: {
          if (!CompilePaint(command, target, clip, command.image.state, index)) {
            return false;
          }
          break;
        }
        case PaintCommandKind::kText: {
          if (!CompilePaint(command, target, clip, command.text.state, index)) {
            return false;
          }
          break;
        }
        case PaintCommandKind::kView3D:
          if (!CompilePaint(command, target, clip, command.view3d.state, index)) {
            return false;
          }
          break;
      }
    }
    return true;
  }

  bool ShouldCullRegion(size_t index, const std::vector<wy_rect>& region) const {
    if (!has_damage_ || analysis_ == nullptr || index >= analysis_->size()) {
      return false;
    }
    if (region.empty()) {
      return true;
    }
    const CommandAnalysis& info = (*analysis_)[index];
    if (!info.has_bounds) {
      return false;
    }
    float margin = 2.0f;
    const PaintCommand& command = frame_.commands[index];
    const PaintState* state = nullptr;
    switch (command.kind) {
      case PaintCommandKind::kRect:
        state = &command.rect.state;
        break;
      case PaintCommandKind::kPath:
        state = &command.path.state;
        break;
      case PaintCommandKind::kImage:
        state = &command.image.state;
        break;
      case PaintCommandKind::kText:
        state = &command.text.state;
        break;
      case PaintCommandKind::kView3D:
        state = &command.view3d.state;
        break;
      case PaintCommandKind::kPushLayer:
        margin += std::max(std::fabs(command.layer.shadow_offset_x),
                           std::fabs(command.layer.shadow_offset_y)) +
                  command.layer.shadow_blur + command.layer.blur;
        margin = std::max(margin, 2.0f +
                                      std::max(std::fabs(command.layer.shadow_ambient_offset_x),
                                               std::fabs(command.layer.shadow_ambient_offset_y)) +
                                      command.layer.shadow_ambient_blur + command.layer.blur);
        break;
      default:
        break;
    }
    if (state != nullptr) {
      margin += std::max(std::fabs(state->shadow_offset_x), std::fabs(state->shadow_offset_y)) +
                state->shadow_blur + state->blur;
      margin = std::max(margin, 2.0f +
                                    std::max(std::fabs(state->shadow_ambient_offset_x),
                                             std::fabs(state->shadow_ambient_offset_y)) +
                                    state->shadow_ambient_blur + state->blur);
    }
    const wy_rect bounds{info.bounds.x - margin, info.bounds.y - margin,
                         info.bounds.w + margin * 2.0f, info.bounds.h + margin * 2.0f};
    for (const wy_rect& rect : region) {
      if (bounds.x < rect.x + rect.w && rect.x < bounds.x + bounds.w &&
          bounds.y < rect.y + rect.h && rect.y < bounds.y + bounds.h) {
        return false;
      }
    }
    return true;
  }

  size_t FindLayerEnd(size_t start, size_t end) const {
    int depth = 1;
    for (size_t index = start + 1; index < end; ++index) {
      if (frame_.commands[index].kind == PaintCommandKind::kPushLayer) {
        ++depth;
      } else if (frame_.commands[index].kind == PaintCommandKind::kPopLayer) {
        --depth;
        if (depth == 0) {
          return index;
        }
      }
    }
    return end;
  }

  // Returns the effect rectangle a rebuilt layer must cover. A layer that
  // intersects damage is rebuilt exactly like the clean-render layer: its full
  // effect rectangle, not a damage-bounded sub-rectangle. Paint antialiasing and
  // glyph/image sampling interpolate target-local attributes, so rendering the
  // same geometry into a differently sized target rounds a few coverage values
  // differently from a clean render (observed as one-channel-step differences
  // at child edges inside a shadowed/effect layer). Rebuilding the full layer
  // keeps the raster geometry identical; only the final composite into the
  // retained frame target is damage-scissored. The layer stays bounded by its
  // own effect rectangle, never by the frame or by the union of disjoint damage.

  bool CompilePaint(const PaintCommand& command, Target* target, const Target* clip,
                    const PaintState& state, size_t index) {
    const bool needs_layer = state.blur > 0.0f || state.shadow_color.a != 0 ||
                             state.shadow_ambient_color.a != 0 || state.blend != WY_BLEND_SRC_OVER;
    if (!needs_layer) {
      return CompileBase(command, target, clip, state, state.opacity, index);
    }
    wy_rect layer_bounds;
    const bool bounded = CommandLayerBounds(
        index, state.blur, state.shadow_blur, state.shadow_offset_x, state.shadow_offset_y,
        state.shadow_ambient_blur, state.shadow_ambient_offset_x, state.shadow_ambient_offset_y,
        &layer_bounds);
    Target* layer =
        NewTarget(false, SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f}, bounded ? &layer_bounds : nullptr);
    if (layer == nullptr) {
      return false;
    }
    if (bounded) {
      ++state_.frame_fill_tiling.layer_targets_bounded;
    }
    state_.frame_fill_tiling.layer_target_pixels +=
        static_cast<uint64_t>(layer->width) * layer->height;
    state_.frame_fill_tiling.layer_target_fullframe_pixels +=
        static_cast<uint64_t>(width_) * height_;
    EnterTarget(layer);
    ClearRegion(layer, wy_color{0, 0, 0, 0});
    PaintState clean = state;
    clean.blur = 0.0f;
    clean.shadow_color = wy_color{0, 0, 0, 0};
    clean.shadow_blur = 0.0f;
    clean.shadow_ambient_color = wy_color{0, 0, 0, 0};
    clean.shadow_ambient_blur = 0.0f;
    clean.blend = WY_BLEND_SRC_OVER;
    if (!CompileBase(command, layer, clip, clean, 1.0f, index)) {
      return false;
    }
    LeaveTarget();
    return ApplyEffects(layer, state.opacity, state.blur, state.blend, state.shadow_color,
                        state.shadow_offset_x, state.shadow_offset_y, state.shadow_blur,
                        state.shadow_ambient_color, state.shadow_ambient_offset_x,
                        state.shadow_ambient_offset_y, state.shadow_ambient_blur, target);
  }

  bool CompileBase(const PaintCommand& command, Target* target, const Target* clip,
                   const PaintState& state, float opacity, size_t index) {
    switch (command.kind) {
      case PaintCommandKind::kRect:
        return EmitRect(command.rect, target, clip, state, opacity);
      case PaintCommandKind::kPath:
        return EmitPath(command.path, target, clip, state, opacity, index);
      case PaintCommandKind::kImage:
        return EmitImage(command.image, target, clip, state, opacity);
      case PaintCommandKind::kText:
        return draws_.EmitText(ctx_, command.text, target, clip, opacity);
      case PaintCommandKind::kView3D:
        return EmitView3D(command.view3d, target, clip, state, opacity);
      default:
        return true;
    }
  }

  bool EmitView3D(const PaintView3D& view, Target* target, const Target* clip,
                  const PaintState& state, float opacity) {
    if (view.instances.empty() || view.rect.w <= 0.0f || view.rect.h <= 0.0f) {
      return true;
    }
    const float det = std::fabs(state.transform.m[0] * state.transform.m[3] -
                                state.transform.m[1] * state.transform.m[2]);
    const float scale = std::max(0.01f, std::sqrt(det));
    const uint32_t view_width = std::max(1u, static_cast<uint32_t>(std::ceil(view.rect.w * scale)));
    const uint32_t view_height =
        std::max(1u, static_cast<uint32_t>(std::ceil(view.rect.h * scale)));
    const uint32_t samples = view.msaa >= 2 ? 4u : 1u;
    auto set = std::make_unique<View3DSet>();
    if (!BuildView3D(state_, ctx_, view, view_width, view_height, samples, set.get())) {
      DestroyView3D(state_, set.get());
      return false;
    }
    for (View3DDraw& draw : set->draws) {
      draw.texture = draw.source_texture != 0 ? ImageTexture(draw.source_texture) : state_.white;
    }
    auto holder = std::make_unique<Target>();
    holder->width = view_width;
    holder->height = view_height;
    holder->clear_color = SDL_FColor{view.clear_color.r / 255.0f, view.clear_color.g / 255.0f,
                                     view.clear_color.b / 255.0f, view.clear_color.a / 255.0f};
    if (!CreateView3DTargets(state_, *set, holder.get())) {
      return false;
    }
    Target* view_target = holder.get();
    view3d_targets_.push_back(std::move(holder));
    owned_textures_.push_back(view_target->texture);
    owned_textures_.push_back(view_target->depth_texture);
    owned_textures_.push_back(view_target->id_texture);
    if (view_target->resolve_texture != nullptr) {
      owned_textures_.push_back(view_target->resolve_texture);
    }
    Op pass;
    pass.kind = OpKind::kView3DPass;
    pass.target = view_target;
    pass.view3d = set.get();
    view3d_sets_.push_back(std::move(set));
    draws_.ops().push_back(pass);

    SDL_GPUTexture* sampled = view_target->resolve_texture != nullptr ? view_target->resolve_texture
                                                                      : view_target->texture;
    const uint32_t first = static_cast<uint32_t>(draws_.vertices().size());
    AppendQuadVertices(&draws_.vertices(), target, state.transform, view.rect.x, view.rect.y,
                       view.rect.x + view.rect.w, view.rect.y + view.rect.h, 0.0f, 0.0f, 1.0f, 1.0f,
                       Color{1.0f, 1.0f, 1.0f, opacity}, static_cast<int>(width_),
                       static_cast<int>(height_), nullptr, clip);
    std::array<uint8_t, 96> uniform = {};
    draws_.EmitDraw(target, PipelineKind::kQuad, sampled, state_.white,
                    clip != nullptr ? clip->texture : state_.white, state_.white, first, 6, uniform,
                    0, state_.sampler_linear);
    return true;
  }

  bool EmitRect(const PaintRect& rect, Target* target, const Target* clip, const PaintState& state,
                float opacity) {
    (void)state;
    if (rect.color.a == 0 || rect.rect.w <= 0.0f || rect.rect.h <= 0.0f) {
      return true;
    }
    const float pad = 2.0f;
    const float aa = rect.state.antialias ? 1.0f : 0.0f;
    const float radii[4] = {rect.radius[0], rect.radius[1], rect.radius[2], rect.radius[3]};
    float min_x = 0.0f;
    float min_y = 0.0f;
    float max_x = 0.0f;
    float max_y = 0.0f;
    const RectBatchInstance instance = BuildRectBatchInstance(
        target, rect.state.transform, rect.rect.x - pad, rect.rect.y - pad,
        rect.rect.x + rect.rect.w + pad, rect.rect.y + rect.rect.h + pad, FromWy(rect.color),
        opacity, aa, clip, rect.rect, radii, &min_x, &min_y, &max_x, &max_y);
    std::vector<RectBatchInstance>& instances = state_.frame_scratch.rect_instances;
    const uint32_t rect_index = static_cast<uint32_t>(instances.size());
    instances.push_back(instance);
    draws_.EmitRectBatch(target, clip != nullptr ? clip->texture : state_.white, rect_index, min_x,
                         min_y, max_x, max_y);
    return true;
  }

  bool EmitPath(const PaintPath& path, Target* target, const Target* clip, const PaintState& state,
                float opacity, size_t index) {
    (void)state;
    if (path.verbs.empty() || (path.color.a == 0 && !path.use_gradient)) {
      return true;
    }
    std::vector<GpuSegment>& segment_scratch = state_.frame_scratch.path_segments;
    const std::vector<GpuSegment>* segments = nullptr;
    Bounds bounds;
    const bool cacheable =
        analysis_ != nullptr && index < analysis_->size() && (*analysis_)[index].cacheable;
    const uint64_t cache_key =
        analysis_ != nullptr && index < analysis_->size() ? (*analysis_)[index].hash : 0;
    if (!ResolvePathGeometryCached(state_, cache_key, cacheable, path.verbs, path,
                                   MaxTransformScale(path.state.transform), &segment_scratch,
                                   &segments, &bounds)) {
      return true;
    }
    SDL_GPUTexture* gradient =
        path.use_gradient ? CreateGradientTexture(path.gradient) : state_.white;
    return draws_.EmitPathPrimitives(path, *segments, bounds, gradient, target, clip, opacity);
  }

  bool EmitImage(const PaintImage& image, Target* target, const Target* clip,
                 const PaintState& state, float opacity) {
    (void)state;
    if (image.texture == 0 || image.dst.w <= 0.0f || image.dst.h <= 0.0f) {
      return true;
    }
    const TextureResource* resource = ctx_->textures.Get(image.texture);
    if (resource == nullptr || resource->width == 0 || resource->height == 0) {
      return true;
    }
    SDL_GPUTexture* texture = ImageTexture(image.texture);
    wy_rect src = image.src;
    if (src.w <= 0.0f || src.h <= 0.0f) {
      src = wy_rect{0.0f, 0.0f, static_cast<float>(resource->width),
                    static_cast<float>(resource->height)};
    }
    const float u0 = src.x / static_cast<float>(resource->width);
    const float v0 = src.y / static_cast<float>(resource->height);
    const float u1 = (src.x + src.w) / static_cast<float>(resource->width);
    const float v1 = (src.y + src.h) / static_cast<float>(resource->height);
    Color tint = FromWy(image.tint);
    tint.a *= opacity;
    const uint32_t first = static_cast<uint32_t>(draws_.vertices().size());
    AppendQuadVertices(&draws_.vertices(), target, image.state.transform, image.dst.x, image.dst.y,
                       image.dst.x + image.dst.w, image.dst.y + image.dst.h, u0, v0, u1, v1, tint,
                       static_cast<int>(width_), static_cast<int>(height_), nullptr, clip);
    std::array<uint8_t, 96> uniform = {};
    draws_.EmitDraw(
        target, PipelineKind::kQuad, texture, state_.white,
        clip != nullptr ? clip->texture : state_.white, state_.white, first, 6, uniform, 0,
        image.filter == WY_IMAGE_NEAREST ? state_.sampler_nearest : state_.sampler_linear);
    return true;
  }

  static bool IntersectRects(const wy_rect& a, const wy_rect& b, wy_rect* out) {
    const float x0 = std::max(a.x, b.x);
    const float y0 = std::max(a.y, b.y);
    const float x1 = std::min(a.x + a.w, b.x + b.w);
    const float y1 = std::min(a.y + a.h, b.y + b.h);
    if (out == nullptr || x1 <= x0 || y1 <= y0) {
      return false;
    }
    *out = wy_rect{x0, y0, x1 - x0, y1 - y0};
    return true;
  }

  wy_rect ExpandRect(const wy_rect& rect, float margin) const {
    const float x0 = std::max(0.0f, rect.x - margin);
    const float y0 = std::max(0.0f, rect.y - margin);
    const float x1 = std::min(static_cast<float>(width_), rect.x + rect.w + margin);
    const float y1 = std::min(static_cast<float>(height_), rect.y + rect.h + margin);
    return wy_rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
  }

  bool ApplyShadow(Target* layer, float opacity, int32_t blend, wy_color shadow_color,
                   float shadow_offset_x, float shadow_offset_y, float shadow_blur,
                   Target* target) {
    // The shadow target samples at p - offset, so its blur reaches one radius
    // further; keep that full margin inside the bounded work region.
    const float blur_margin = std::ceil(std::max(0.0f, shadow_blur)) + 2.0f;
    const float offset_margin = std::max(std::fabs(shadow_offset_x), std::fabs(shadow_offset_y));
    wy_rect shadow_bounds = ExpandRect(TargetRect(layer), blur_margin);
    bool have_shadow = shadow_bounds.w > 0.0f && shadow_bounds.h > 0.0f;
    if (have_shadow && has_damage_) {
      // Bounding each work-region rectangle separately keeps disjoint damage
      // rectangles from inflating the target across the gap between them.
      const float source_margin = blur_margin + offset_margin;
      have_shadow = IntersectRegionUnion(region_, shadow_bounds, source_margin, &shadow_bounds);
    }
    if (!have_shadow) {
      return true;
    }
    Target* shadow = NewTarget(false, SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f}, &shadow_bounds);
    if (shadow == nullptr) {
      return false;
    }
    ClearRegion(shadow, wy_color{0, 0, 0, 0});
    EmitRecolor(layer, shadow, shadow_color);
    if (shadow_blur > 0.0f && !BlurTarget(shadow, shadow_blur)) {
      return false;
    }
    return Composite(layer, target, opacity, blend, shadow_offset_x, shadow_offset_y, shadow);
  }

  bool ApplyEffects(Target* layer, float opacity, float blur, int32_t blend, wy_color shadow_color,
                    float shadow_offset_x, float shadow_offset_y, float shadow_blur,
                    wy_color shadow_ambient_color, float shadow_ambient_offset_x,
                    float shadow_ambient_offset_y, float shadow_ambient_blur, Target* target) {
    if (layer == nullptr || target == nullptr) {
      return false;
    }
    if (shadow_ambient_color.a != 0 &&
        !ApplyShadow(layer, opacity, blend, shadow_ambient_color, shadow_ambient_offset_x,
                     shadow_ambient_offset_y, shadow_ambient_blur, target)) {
      return false;
    }
    if (shadow_color.a != 0 && !ApplyShadow(layer, opacity, blend, shadow_color, shadow_offset_x,
                                            shadow_offset_y, shadow_blur, target)) {
      return false;
    }
    if (blur > 0.0f && !BlurTarget(layer, blur)) {
      return false;
    }
    return Composite(layer, target, opacity, blend, 0.0f, 0.0f, layer);
  }

  bool Composite(Target* source, Target* destination, float opacity, int32_t blend, float offset_x,
                 float offset_y, Target* texture_source) {
    if (source == nullptr || destination == nullptr || texture_source == nullptr) {
      return false;
    }
    SetEmissionRegion(destination);
    const wy_rect source_rect = TargetRect(texture_source);
    const wy_rect placed{source_rect.x + offset_x, source_rect.y + offset_y, source_rect.w,
                         source_rect.h};
    wy_rect visible;
    if (!IntersectRects(placed, TargetRect(destination), &visible)) {
      return true;
    }
    if (blend == WY_BLEND_SRC_OVER) {
      const float uv_width = texture_source->texture_width != 0
                                 ? static_cast<float>(texture_source->texture_width)
                                 : placed.w;
      const float uv_height = texture_source->texture_height != 0
                                  ? static_cast<float>(texture_source->texture_height)
                                  : placed.h;
      const float u0 = (visible.x - placed.x) / uv_width;
      const float v0 = (visible.y - placed.y) / uv_height;
      const float u1 = (visible.x + visible.w - placed.x) / uv_width;
      const float v1 = (visible.y + visible.h - placed.y) / uv_height;
      const uint32_t first = static_cast<uint32_t>(draws_.vertices().size());
      AppendQuadVertices(&draws_.vertices(), destination, Affine2D{}, visible.x, visible.y,
                         visible.x + visible.w, visible.y + visible.h, u0, v0, u1, v1,
                         Color{1.0f, 1.0f, 1.0f, opacity}, static_cast<int>(width_),
                         static_cast<int>(height_));
      std::array<uint8_t, 96> uniform = {};
      draws_.EmitDraw(destination, PipelineKind::kLayer, texture_source->texture, state_.white,
                      state_.white, state_.white, first, 6, uniform, 0, state_.sampler_linear);
      return true;
    }
    // Non-src-over blending only reads the destination under `visible`. Keep
    // the snapshot to that sub-rectangle instead of allocating another
    // frame/layer-sized target, and copy the matching source region into it.
    Target* snapshot = NewTarget(false, SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f}, &visible);
    if (snapshot == nullptr) {
      return false;
    }
    snapshot->needs_clear = false;
    // Copy offsets are texture-local; the snapshot content rectangle is in
    // frame coordinates, so subtract the bounded destination origin.
    EmitCopy(destination, snapshot, snapshot->x - destination->x, snapshot->y - destination->y,
             snapshot->width, snapshot->height);
    const float uv_width = texture_source->texture_width != 0
                               ? static_cast<float>(texture_source->texture_width)
                               : placed.w;
    const float uv_height = texture_source->texture_height != 0
                                ? static_cast<float>(texture_source->texture_height)
                                : placed.h;
    const float u0 = (visible.x - placed.x) / uv_width;
    const float v0 = (visible.y - placed.y) / uv_height;
    const float u1 = (visible.x + visible.w - placed.x) / uv_width;
    const float v1 = (visible.y + visible.h - placed.y) / uv_height;
    const uint32_t first = static_cast<uint32_t>(draws_.vertices().size());
    const wy_rect snapshot_uv_rect{
        static_cast<float>(snapshot->x), static_cast<float>(snapshot->y),
        static_cast<float>(snapshot->texture_width != 0 ? snapshot->texture_width
                                                        : snapshot->width),
        static_cast<float>(snapshot->texture_height != 0 ? snapshot->texture_height
                                                         : snapshot->height)};
    AppendQuadVertices(&draws_.vertices(), destination, Affine2D{}, visible.x, visible.y,
                       visible.x + visible.w, visible.y + visible.h, u0, v0, u1, v1,
                       Color{1.0f, 1.0f, 1.0f, 1.0f}, static_cast<int>(width_),
                       static_cast<int>(height_), &snapshot_uv_rect);
    // The composite blend mode and opacity are constant per quad; pass them
    // through the otherwise unused clip-UV varying instead of a fragment
    // uniform buffer. Composite never samples a clip mask.
    for (uint32_t index = first; index < first + 6; ++index) {
      Vertex& vertex = draws_.vertices()[index];
      vertex.cu = static_cast<float>(blend);
      vertex.cv = opacity;
    }
    std::array<uint8_t, 96> uniform = {};
    draws_.EmitDraw(destination, PipelineKind::kComposite, texture_source->texture, state_.white,
                    state_.white, snapshot->texture, first, 6, uniform, 0, state_.sampler_linear);
    (void)source;
    return true;
  }

  bool BlurTarget(Target* target, float radius) {
    if (target == nullptr || radius <= 0.0f) {
      return true;
    }
    const wy_rect bounds = TargetRect(target);
    Target* temporary = NewTarget(false, SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f}, &bounds);
    if (temporary == nullptr) {
      return false;
    }
    ClearRegion(temporary, wy_color{0, 0, 0, 0});
    if (!EmitBlur(target, temporary, 1.0f, 0.0f, radius)) {
      return false;
    }
    return EmitBlur(temporary, target, 0.0f, 1.0f, radius);
  }

  bool EmitBlur(Target* source, Target* destination, float dx, float dy, float radius) {
    SetEmissionRegion(destination);
    const wy_rect source_rect = TargetRect(source);
    wy_rect visible;
    if (!IntersectRects(source_rect, TargetRect(destination), &visible)) {
      return true;
    }
    const uint32_t first = static_cast<uint32_t>(draws_.vertices().size());
    const float uv_width =
        source->texture_width != 0 ? static_cast<float>(source->texture_width) : source_rect.w;
    const float uv_height =
        source->texture_height != 0 ? static_cast<float>(source->texture_height) : source_rect.h;
    AppendQuadVertices(
        &draws_.vertices(), destination, Affine2D{}, visible.x, visible.y, visible.x + visible.w,
        visible.y + visible.h, (visible.x - source_rect.x) / uv_width,
        (visible.y - source_rect.y) / uv_height, (visible.x + visible.w - source_rect.x) / uv_width,
        (visible.y + visible.h - source_rect.y) / uv_height, Color{dx, dy, radius, 0.0f},
        static_cast<int>(width_), static_cast<int>(height_));
    std::array<uint8_t, 96> uniform = {};
    draws_.EmitDraw(destination, PipelineKind::kBlur, source->texture, state_.white, state_.white,
                    state_.white, first, 6, uniform, 0, state_.sampler_linear);
    return true;
  }

  void EmitRecolor(Target* source, Target* destination, wy_color color) {
    SetEmissionRegion(destination);
    const wy_rect source_rect = TargetRect(source);
    wy_rect visible;
    if (!IntersectRects(source_rect, TargetRect(destination), &visible)) {
      return;
    }
    const uint32_t first = static_cast<uint32_t>(draws_.vertices().size());
    const float uv_width =
        source->texture_width != 0 ? static_cast<float>(source->texture_width) : source_rect.w;
    const float uv_height =
        source->texture_height != 0 ? static_cast<float>(source->texture_height) : source_rect.h;
    AppendQuadVertices(
        &draws_.vertices(), destination, Affine2D{}, visible.x, visible.y, visible.x + visible.w,
        visible.y + visible.h, (visible.x - source_rect.x) / uv_width,
        (visible.y - source_rect.y) / uv_height, (visible.x + visible.w - source_rect.x) / uv_width,
        (visible.y + visible.h - source_rect.y) / uv_height, FromWy(color),
        static_cast<int>(width_), static_cast<int>(height_));
    std::array<uint8_t, 96> uniform = {};
    draws_.EmitDraw(destination, PipelineKind::kRecolor, source->texture, state_.white,
                    state_.white, state_.white, first, 6, uniform, 0, state_.sampler_linear);
  }

  wy_context* ctx_ = nullptr;
  const FrameSnapshot& frame_;
  GpuState& state_;
  const std::vector<CommandAnalysis>* analysis_ = nullptr;
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  DrawList draws_;
  std::vector<SDL_GPUTexture*>& owned_textures_;
  std::vector<std::unique_ptr<Target>>& target_pool_;
  size_t target_pool_used_ = 0;
  std::vector<std::unique_ptr<Target>> view3d_targets_;
  std::vector<std::unique_ptr<View3DSet>> view3d_sets_;
  std::vector<const Target*>& clip_masks_;
  // Region of the destination currently being recorded: the damage rectangles
  // for the retained main target, or the content rectangle of a transient
  // effect target. `region_` backs `DrawList`'s damage scissor pointer, so it
  // must keep a stable address while draws are emitted.
  std::vector<wy_rect>& region_;
  std::vector<std::vector<wy_rect>>& region_stack_;
  std::vector<const Target*>& target_stack_;
  const Target* current_target_ = nullptr;
  Target* zero_mask_ = nullptr;
  Target* main_ = nullptr;
  Target* main_override_ = nullptr;
  std::vector<wy_rect>& damage_rects_;
  bool has_damage_ = false;
  bool full_clear_ = true;
  bool layer_cache_cold_ = true;
};

}  // namespace

struct FrameCompiler::Impl {
  Impl(wy_context* ctx, const FrameSnapshot& frame, GpuState& state, Target* main_target,
       const std::vector<wy_rect>* damage, bool full_clear,
       const std::vector<CommandAnalysis>* analysis)
      : core(ctx, frame, state, main_target, damage, full_clear, analysis) {}
  FrameCompilerImpl core;
};

FrameCompiler::FrameCompiler(wy_context* ctx, const FrameSnapshot& frame, GpuState& state,
                             Target* main_target, const std::vector<wy_rect>* damage,
                             bool full_clear, const std::vector<wenyi::CommandAnalysis>* analysis)
    : impl_(std::make_unique<Impl>(ctx, frame, state, main_target, damage, full_clear, analysis)) {}

FrameCompiler::~FrameCompiler() = default;

bool FrameCompiler::Compile() { return impl_->core.Compile(); }
const std::vector<Vertex>& FrameCompiler::vertices() const { return impl_->core.vertices(); }
const std::vector<GpuSegment>& FrameCompiler::segments() const { return impl_->core.segments(); }
const std::vector<Op>& FrameCompiler::ops() const { return impl_->core.ops(); }
const std::vector<SDL_Rect>& FrameCompiler::scissors() const { return impl_->core.scissors(); }
const std::vector<UploadTexture>& FrameCompiler::uploads() const { return impl_->core.uploads(); }
Target* FrameCompiler::main_target() const { return impl_->core.main_target(); }
uint32_t FrameCompiler::width() const { return impl_->core.width(); }
uint32_t FrameCompiler::height() const { return impl_->core.height(); }
uint32_t FrameCompiler::draw_ops() const { return impl_->core.draw_ops(); }
uint32_t FrameCompiler::atlas_draws() const { return impl_->core.atlas_draws(); }
uint32_t FrameCompiler::atlas_glyphs() const { return impl_->core.atlas_glyphs(); }
uint32_t FrameCompiler::path_glyphs() const { return impl_->core.path_glyphs(); }
bool FrameCompiler::has_rect_batches() const { return impl_->core.has_rect_batches(); }
void FrameCompiler::ReleaseUploads() { impl_->core.ReleaseUploads(); }

}  // namespace wenyi::gpu
