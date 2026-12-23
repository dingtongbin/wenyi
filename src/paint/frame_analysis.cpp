// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "paint/frame_analysis.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace wenyi {
namespace {

// Word-at-a-time 64-bit content fingerprint. Hashing every command field byte
// by byte with a serial FNV chain dominated frame analysis and capture for
// command-heavy scenes; this mixer consumes eight bytes per step with a
// multiply/rotate chain and a final avalanche while preserving byte-sequence
// equality semantics.
struct Hasher {
  uint64_t value = 0x9e3779b97f4a7c15ull;

  uint64_t result() const {
    uint64_t hash = value;
    hash ^= hash >> 33;
    hash *= 0xff51afd7ed558ccdull;
    hash ^= hash >> 33;
    hash *= 0xc4ceb9fe1a85ec53ull;
    hash ^= hash >> 33;
    return hash;
  }

  void Bytes(const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    constexpr uint64_t kMul0 = 0x9e3779b185ebca87ull;
    constexpr uint64_t kMul1 = 0xc2b2ae3d27d4eb4full;
    constexpr uint64_t kMul2 = 0x165667b19e3779f9ull;
    constexpr uint64_t kMul3 = 0x85ebca77c2b2ae63ull;
    uint64_t hash = value;
    while (size >= 32) {
      uint64_t w0 = 0;
      uint64_t w1 = 0;
      uint64_t w2 = 0;
      uint64_t w3 = 0;
      std::memcpy(&w0, bytes, sizeof(w0));
      std::memcpy(&w1, bytes + 8, sizeof(w1));
      std::memcpy(&w2, bytes + 16, sizeof(w2));
      std::memcpy(&w3, bytes + 24, sizeof(w3));
      w0 *= kMul0;
      w1 *= kMul1;
      w2 *= kMul2;
      w3 *= kMul3;
      w0 = (w0 << 31) | (w0 >> 33);
      w1 = (w1 << 27) | (w1 >> 37);
      w2 = (w2 << 23) | (w2 >> 41);
      w3 = (w3 << 19) | (w3 >> 45);
      const uint64_t combined = (w0 ^ w1) + (w2 ^ w3);
      hash = ((hash ^ combined) << 29) | ((hash ^ combined) >> 35);
      hash *= kMul0;
      bytes += 32;
      size -= 32;
    }
    while (size >= sizeof(uint64_t)) {
      uint64_t word = 0;
      std::memcpy(&word, bytes, sizeof(word));
      hash ^= word * kMul1;
      hash = (hash << 27) | (hash >> 37);
      hash *= kMul2;
      bytes += sizeof(uint64_t);
      size -= sizeof(uint64_t);
    }
    if (size > 0) {
      uint64_t tail = 0;
      std::memcpy(&tail, bytes, size);
      hash ^= tail * kMul3;
      hash = (hash << 23) | (hash >> 41);
      hash *= kMul0;
    }
    value = hash;
  }

  template <typename T>
  void Pod(const T& pod) {
    Bytes(&pod, sizeof(pod));
  }
};

void HashString(Hasher& hash, const std::string& text) {
  const uint64_t size = text.size();
  hash.Pod(size);
  hash.Bytes(text.data(), text.size());
}

void HashState(Hasher& hash, const PaintState& state) { hash.Bytes(&state, sizeof(PaintState)); }

void HashGradient(Hasher& hash, const PaintGradient& gradient) {
  constexpr size_t kHeaderBytes = sizeof(gradient.type) + sizeof(gradient.spread) +
                                  sizeof(gradient.start) + sizeof(gradient.end) +
                                  sizeof(gradient.radius) + sizeof(gradient.angle);
  hash.Bytes(&gradient.type, kHeaderBytes);
  const uint64_t count = gradient.stops.size();
  hash.Pod(count);
  if (count != 0) {
    hash.Bytes(gradient.stops.data(), static_cast<size_t>(count) * sizeof(wy_gradient_stop));
  }
}

void ShiftRect(wy_rect* rect, float translate_dx, float translate_dy) {
  rect->x += translate_dx;
  rect->y += translate_dy;
}

void ShiftVerb(PathVerb* verb, float translate_dx, float translate_dy) {
  const int count = verb->kind == PathVerbKind::kCubicTo  ? 6
                    : verb->kind == PathVerbKind::kQuadTo ? 4
                    : verb->kind == PathVerbKind::kMoveTo || verb->kind == PathVerbKind::kLineTo
                        ? 2
                        : 0;
  for (int index = 0; index + 1 < count; index += 2) {
    verb->values[index] += translate_dx;
    verb->values[index + 1] += translate_dy;
  }
  ShiftRect(&verb->rect, translate_dx, translate_dy);
}

void HashPathVerbs(Hasher& hash, const std::vector<PathVerb>& verbs, float translate_dx,
                   float translate_dy) {
  const uint64_t count = verbs.size();
  hash.Pod(count);
  if (count == 0) {
    return;
  }
  if (translate_dx == 0.0f && translate_dy == 0.0f) {
    hash.Bytes(verbs.data(), static_cast<size_t>(count) * sizeof(PathVerb));
    return;
  }
  for (const PathVerb& source : verbs) {
    PathVerb verb = source;
    ShiftVerb(&verb, translate_dx, translate_dy);
    hash.Bytes(&verb, sizeof(PathVerb));
  }
}

void HashInstances(Hasher& hash, const std::vector<PaintInstance>& instances) {
  const uint64_t count = instances.size();
  hash.Pod(count);
  for (const PaintInstance& instance : instances) {
    hash.Pod(instance.mesh);
    hash.Pod(instance.material);
    hash.Pod(instance.transform);
  }
}

uint64_t HashCommand(const PaintCommand& command, float translate_dx, float translate_dy) {
  Hasher hash;
  hash.Pod(command.kind);
  switch (command.kind) {
    case PaintCommandKind::kRect: {
      if (translate_dx == 0.0f && translate_dy == 0.0f) {
        hash.Bytes(&command.rect, sizeof(PaintRect));
      } else {
        wy_rect rect = command.rect.rect;
        ShiftRect(&rect, translate_dx, translate_dy);
        hash.Pod(rect);
        hash.Pod(command.rect.color);
        hash.Pod(command.rect.radius);
        HashState(hash, command.rect.state);
      }
      break;
    }
    case PaintCommandKind::kPath: {
      HashPathVerbs(hash, command.path.verbs, translate_dx, translate_dy);
      hash.Pod(command.path.color);
      hash.Pod(command.path.fill_rule);
      hash.Pod(command.path.shape);
      hash.Pod(command.path.shape_rect);
      hash.Pod(command.path.shape_radius);
      hash.Pod(command.path.shape_transform);
      hash.Pod(command.path.stroke);
      hash.Pod(command.path.stroke_width);
      hash.Pod(command.path.cap);
      hash.Pod(command.path.join);
      hash.Pod(command.path.miter_limit);
      const uint64_t dash_count = command.path.dash.size();
      hash.Pod(dash_count);
      if (dash_count != 0) {
        hash.Bytes(command.path.dash.data(), static_cast<size_t>(dash_count) * sizeof(float));
      }
      hash.Pod(command.path.dash_offset);
      hash.Pod(command.path.use_gradient);
      HashGradient(hash, command.path.gradient);
      HashState(hash, command.path.state);
      break;
    }
    case PaintCommandKind::kImage: {
      wy_rect dst = command.image.dst;
      ShiftRect(&dst, translate_dx, translate_dy);
      hash.Pod(command.image.texture);
      hash.Pod(dst);
      hash.Pod(command.image.src);
      hash.Pod(command.image.tint);
      hash.Pod(command.image.filter);
      HashState(hash, command.image.state);
      break;
    }
    case PaintCommandKind::kText: {
      wy_point position = command.text.position;
      position.x += translate_dx;
      position.y += translate_dy;
      HashString(hash, command.text.text);
      hash.Pod(command.text.style);
      hash.Pod(position);
      hash.Pod(command.text.box_width);
      HashState(hash, command.text.state);
      break;
    }
    case PaintCommandKind::kView3D: {
      wy_rect rect = command.view3d.rect;
      ShiftRect(&rect, translate_dx, translate_dy);
      hash.Pod(rect);
      hash.Pod(command.view3d.camera);
      hash.Pod(command.view3d.clear_color);
      HashInstances(hash, command.view3d.instances);
      HashState(hash, command.view3d.state);
      break;
    }
    case PaintCommandKind::kPushClipRect:
    case PaintCommandKind::kPushClipPath: {
      wy_rect rect_value = command.clip.rect_value;
      ShiftRect(&rect_value, translate_dx, translate_dy);
      hash.Pod(command.clip.rect);
      hash.Pod(rect_value);
      hash.Pod(command.clip.fill_rule);
      HashPathVerbs(hash, command.clip.verbs, translate_dx, translate_dy);
      hash.Pod(command.clip.transform);
      hash.Pod(command.clip.rounded);
      wy_rect rounded_rect = command.clip.rounded_rect;
      ShiftRect(&rounded_rect, translate_dx, translate_dy);
      hash.Pod(rounded_rect);
      hash.Pod(command.clip.rounded_radius_x);
      hash.Pod(command.clip.rounded_radius_y);
      break;
    }
    case PaintCommandKind::kPopClip:
      break;
    case PaintCommandKind::kPushLayer:
    case PaintCommandKind::kPopLayer:
      hash.Pod(command.layer.opacity);
      hash.Pod(command.layer.blend);
      hash.Pod(command.layer.blur);
      hash.Pod(command.layer.shadow_color);
      hash.Pod(command.layer.shadow_offset_x);
      hash.Pod(command.layer.shadow_offset_y);
      hash.Pod(command.layer.shadow_blur);
      hash.Pod(command.layer.shadow_ambient_color);
      hash.Pod(command.layer.shadow_ambient_offset_x);
      hash.Pod(command.layer.shadow_ambient_offset_y);
      hash.Pod(command.layer.shadow_ambient_blur);
      break;
  }
  return hash.result();
}

bool IsControl(PaintCommandKind kind) {
  return kind == PaintCommandKind::kPushClipRect || kind == PaintCommandKind::kPushClipPath ||
         kind == PaintCommandKind::kPopClip || kind == PaintCommandKind::kPushLayer ||
         kind == PaintCommandKind::kPopLayer;
}

struct Bounds {
  float min_x = 1.0e30f;
  float min_y = 1.0e30f;
  float max_x = -1.0e30f;
  float max_y = -1.0e30f;
  bool valid() const { return min_x <= max_x && min_y <= max_y; }
  void Include(float x, float y) {
    min_x = std::min(min_x, x);
    min_y = std::min(min_y, y);
    max_x = std::max(max_x, x);
    max_y = std::max(max_y, y);
  }
};

Bounds TransformBounds(const Affine2D& transform, const Bounds& local) {
  Bounds out;
  const float xs[4] = {local.min_x, local.max_x, local.min_x, local.max_x};
  const float ys[4] = {local.min_y, local.min_y, local.max_y, local.max_y};
  for (int index = 0; index < 4; ++index) {
    float x = 0.0f;
    float y = 0.0f;
    AffineApply(transform, xs[index], ys[index], &x, &y);
    out.Include(x, y);
  }
  return out;
}

void IncludeVerb(const PathVerb& verb, Bounds* bounds) {
  switch (verb.kind) {
    case PathVerbKind::kMoveTo:
    case PathVerbKind::kLineTo:
      bounds->Include(verb.values[0], verb.values[1]);
      break;
    case PathVerbKind::kQuadTo:
      bounds->Include(verb.values[0], verb.values[1]);
      bounds->Include(verb.values[2], verb.values[3]);
      break;
    case PathVerbKind::kCubicTo:
      bounds->Include(verb.values[0], verb.values[1]);
      bounds->Include(verb.values[2], verb.values[3]);
      bounds->Include(verb.values[4], verb.values[5]);
      break;
    case PathVerbKind::kClose:
      break;
    case PathVerbKind::kRect:
    case PathVerbKind::kCircle:
    case PathVerbKind::kEllipse:
      bounds->Include(verb.rect.x, verb.rect.y);
      bounds->Include(verb.rect.x + verb.rect.w, verb.rect.y + verb.rect.h);
      break;
  }
}

bool CommandBounds(const PaintCommand& command, wy_rect* out, bool* has_bounds) {
  *has_bounds = false;
  Bounds local;
  Bounds world;
  switch (command.kind) {
    case PaintCommandKind::kRect:
      local.Include(command.rect.rect.x, command.rect.rect.y);
      local.Include(command.rect.rect.x + command.rect.rect.w,
                    command.rect.rect.y + command.rect.rect.h);
      world = TransformBounds(command.rect.state.transform, local);
      break;
    case PaintCommandKind::kPath: {
      Bounds verb_local;
      for (const PathVerb& verb : command.path.verbs) {
        IncludeVerb(verb, &verb_local);
      }
      const float half =
          command.path.stroke ? std::max(0.25f, command.path.stroke_width * 0.5f) : 0.0f;
      if (verb_local.valid() && half > 0.0f) {
        verb_local.min_x -= half;
        verb_local.min_y -= half;
        verb_local.max_x += half;
        verb_local.max_y += half;
      }
      bool has_world = false;
      if (verb_local.valid()) {
        world = TransformBounds(command.path.state.transform, verb_local);
        has_world = true;
      }
      if (command.path.shape != PaintShapeKind::kNone) {
        // shape_rect is in the shape's local space and is mapped by
        // shape_transform, not by the path-state transform alone. Mixing the
        // two inflates damage for canvas circles/rounded rects.
        Bounds shape_local;
        shape_local.Include(command.path.shape_rect.x, command.path.shape_rect.y);
        shape_local.Include(command.path.shape_rect.x + command.path.shape_rect.w,
                            command.path.shape_rect.y + command.path.shape_rect.h);
        if (half > 0.0f) {
          shape_local.min_x -= half;
          shape_local.min_y -= half;
          shape_local.max_x += half;
          shape_local.max_y += half;
        }
        const Bounds shape_world = TransformBounds(
            AffineMultiply(command.path.state.transform, command.path.shape_transform),
            shape_local);
        if (shape_world.valid()) {
          if (has_world) {
            world.Include(shape_world.min_x, shape_world.min_y);
            world.Include(shape_world.max_x, shape_world.max_y);
          } else {
            world = shape_world;
            has_world = true;
          }
        }
      }
      if (!has_world) {
        return false;
      }
      break;
    }
    case PaintCommandKind::kImage:
      local.Include(command.image.dst.x, command.image.dst.y);
      local.Include(command.image.dst.x + command.image.dst.w,
                    command.image.dst.y + command.image.dst.h);
      world = TransformBounds(command.image.state.transform, local);
      break;
    case PaintCommandKind::kText: {
      const float height = command.text.style.line_height > 0.0f ? command.text.style.line_height
                                                                 : command.text.style.size * 1.2f;
      const float width =
          std::max(command.text.box_width,
                   static_cast<float>(command.text.text.size()) * command.text.style.size * 1.1f);
      local.Include(command.text.position.x, command.text.position.y - command.text.style.size);
      local.Include(command.text.position.x + width, command.text.position.y + height);
      world = TransformBounds(command.text.state.transform, local);
      break;
    }
    case PaintCommandKind::kView3D:
      local.Include(command.view3d.rect.x, command.view3d.rect.y);
      local.Include(command.view3d.rect.x + command.view3d.rect.w,
                    command.view3d.rect.y + command.view3d.rect.h);
      world = TransformBounds(command.view3d.state.transform, local);
      break;
    default:
      return false;
  }
  if (!world.valid()) {
    return false;
  }
  *out = wy_rect{world.min_x, world.min_y, world.max_x - world.min_x, world.max_y - world.min_y};
  *has_bounds = true;
  return true;
}

wy_rect Expand(wy_rect rect, float margin) {
  return wy_rect{rect.x - margin, rect.y - margin, rect.w + margin * 2.0f, rect.h + margin * 2.0f};
}

wy_rect Union(const wy_rect& a, const wy_rect& b) {
  const float x0 = std::min(a.x, b.x);
  const float y0 = std::min(a.y, b.y);
  const float x1 = std::max(a.x + a.w, b.x + b.w);
  const float y1 = std::max(a.y + a.h, b.y + b.h);
  return wy_rect{x0, y0, x1 - x0, y1 - y0};
}

wy_rect Clamp(wy_rect rect, uint32_t width, uint32_t height) {
  const float x0 = std::max(0.0f, rect.x);
  const float y0 = std::max(0.0f, rect.y);
  const float x1 = std::min(static_cast<float>(width), rect.x + rect.w);
  const float y1 = std::min(static_cast<float>(height), rect.y + rect.h);
  return wy_rect{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
}

bool Overlaps(const wy_rect& a, const wy_rect& b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

void AddDamageRect(std::vector<wy_rect>* rects, wy_rect rect) {
  // Keep enough disjoint rects that a telemetry refresh (KPI text, sparklines,
  // table rows, footer) does not collapse into one large main-column repaint.
  constexpr size_t kMaxDisjointRects = 32;
  for (size_t index = 0; index < rects->size();) {
    if (Overlaps((*rects)[index], rect)) {
      rect = Union((*rects)[index], rect);
      rects->erase(rects->begin() + static_cast<std::ptrdiff_t>(index));
      index = 0;
      continue;
    }
    ++index;
  }
  rects->push_back(rect);
  if (rects->size() > kMaxDisjointRects) {
    wy_rect collapsed = (*rects)[0];
    for (size_t index = 1; index < rects->size(); ++index) {
      collapsed = Union(collapsed, (*rects)[index]);
    }
    rects->assign(1, collapsed);
  }
}

struct AnalysisGroup {
  size_t push = 0;
  Bounds bounds;
};

std::vector<CommandAnalysis>& AnalyzeFrameInternal(const FrameSnapshot& frame) {
  if (frame.analysis_cache_valid) {
    return frame.analysis_cache;
  }
  std::vector<CommandAnalysis>& result = frame.analysis_cache;
  result.clear();
  result.reserve(frame.commands.size());
  for (const PaintCommand& command : frame.commands) {
    CommandAnalysis info;
    info.hash = HashCommand(command, 0.0f, 0.0f);
    info.kind = command.kind;
    info.control = IsControl(command.kind);
    CommandBounds(command, &info.bounds, &info.has_bounds);
    result.push_back(info);
  }

  // Clip and layer control commands have no geometry of their own. Their
  // damage must cover every command enclosed by the group, otherwise changing
  // an opacity/layer effect or clip path leaves stale pixels outside the
  // changed child command bounds.
  thread_local std::vector<AnalysisGroup> groups;
  groups.clear();
  for (size_t index = 0; index < frame.commands.size(); ++index) {
    const PaintCommandKind kind = frame.commands[index].kind;
    if (kind == PaintCommandKind::kPushClipRect || kind == PaintCommandKind::kPushClipPath ||
        kind == PaintCommandKind::kPushLayer) {
      groups.push_back(AnalysisGroup{index, Bounds{}});
      continue;
    }
    if (kind == PaintCommandKind::kPopClip || kind == PaintCommandKind::kPopLayer) {
      if (groups.empty()) {
        continue;
      }
      const AnalysisGroup group = groups.back();
      groups.pop_back();
      if (group.bounds.valid()) {
        const wy_rect bounds{group.bounds.min_x, group.bounds.min_y,
                             group.bounds.max_x - group.bounds.min_x,
                             group.bounds.max_y - group.bounds.min_y};
        result[group.push].bounds = bounds;
        result[group.push].has_bounds = true;
        result[index].bounds = bounds;
        result[index].has_bounds = true;
        for (AnalysisGroup& parent : groups) {
          parent.bounds.Include(bounds.x, bounds.y);
          parent.bounds.Include(bounds.x + bounds.w, bounds.y + bounds.h);
        }
      }
      continue;
    }
    if (!result[index].has_bounds) {
      continue;
    }
    const wy_rect& bounds = result[index].bounds;
    for (AnalysisGroup& group : groups) {
      group.bounds.Include(bounds.x, bounds.y);
      group.bounds.Include(bounds.x + bounds.w, bounds.y + bounds.h);
    }
  }
  frame.analysis_cache_valid = true;
  return result;
}

}  // namespace

uint64_t CommandContentHash(const PaintCommand& command, float translate_dx, float translate_dy) {
  return HashCommand(command, translate_dx, translate_dy);
}

const std::vector<CommandAnalysis>& AnalyzeFrame(const FrameSnapshot& frame) {
  return AnalyzeFrameInternal(frame);
}

std::vector<CommandAnalysis>& AnalyzeFrameMutable(const FrameSnapshot& frame) {
  return AnalyzeFrameInternal(frame);
}

void InvalidateFrameAnalysisCache(const FrameSnapshot& frame) {
  frame.analysis_cache_valid = false;
}

int FrameEffectMargin(const FrameSnapshot& frame) {
  if (frame.effect_margin_valid) {
    return frame.effect_margin_cache;
  }
  float margin = 0.0f;
  auto include_state = [&](const PaintState& state) {
    margin = std::max(margin, std::fabs(state.shadow_offset_x) + state.shadow_blur + 2.0f);
    margin = std::max(margin, std::fabs(state.shadow_offset_y) + state.shadow_blur + 2.0f);
    margin = std::max(margin,
                      std::fabs(state.shadow_ambient_offset_x) + state.shadow_ambient_blur + 2.0f);
    margin = std::max(margin,
                      std::fabs(state.shadow_ambient_offset_y) + state.shadow_ambient_blur + 2.0f);
    margin = std::max(margin, state.blur + 2.0f);
  };
  for (const PaintCommand& command : frame.commands) {
    switch (command.kind) {
      case PaintCommandKind::kRect:
        include_state(command.rect.state);
        break;
      case PaintCommandKind::kPath:
        include_state(command.path.state);
        break;
      case PaintCommandKind::kImage:
        include_state(command.image.state);
        break;
      case PaintCommandKind::kText:
        include_state(command.text.state);
        break;
      case PaintCommandKind::kView3D:
        include_state(command.view3d.state);
        break;
      case PaintCommandKind::kPushLayer:
        margin = std::max(margin, std::fabs(command.layer.shadow_offset_x) +
                                      command.layer.shadow_blur + command.layer.blur + 2.0f);
        margin = std::max(margin, std::fabs(command.layer.shadow_offset_y) +
                                      command.layer.shadow_blur + command.layer.blur + 2.0f);
        margin =
            std::max(margin, std::fabs(command.layer.shadow_ambient_offset_x) +
                                 command.layer.shadow_ambient_blur + command.layer.blur + 2.0f);
        margin =
            std::max(margin, std::fabs(command.layer.shadow_ambient_offset_y) +
                                 command.layer.shadow_ambient_blur + command.layer.blur + 2.0f);
        break;
      default:
        break;
    }
  }
  const int result = static_cast<int>(std::ceil(margin));
  frame.effect_margin_cache = result;
  frame.effect_margin_valid = true;
  return result;
}

bool HasEffectMargin(const FrameSnapshot& frame) { return FrameEffectMargin(frame) > 0; }

FrameDamage ComputeFrameDamage(const std::vector<CommandAnalysis>& previous,
                               const std::vector<CommandAnalysis>& current, bool previous_valid,
                               uint32_t previous_width, uint32_t previous_height,
                               wy_color previous_clear, const FrameSnapshot& frame, int margin) {
  FrameDamage result;
  if (!previous_valid || previous_width != frame.width || previous_height != frame.height ||
      previous_clear.r != frame.clear_color.r || previous_clear.g != frame.clear_color.g ||
      previous_clear.b != frame.clear_color.b || previous_clear.a != frame.clear_color.a ||
      previous.size() != current.size()) {
    result.full = true;
    result.has_damage = true;
    result.rects.push_back(
        wy_rect{0.0f, 0.0f, static_cast<float>(frame.width), static_cast<float>(frame.height)});
    return result;
  }
  // Two pixels cover antialiased edges of clips/layers and the half-open
  // sampling footprint of the sparse rasterizer, in addition to blur/shadow.
  const float expansion = std::max(2.0f, static_cast<float>(std::max(0, margin)));
  for (size_t index = 0; index < current.size(); ++index) {
    if (previous[index].hash == current[index].hash) {
      continue;
    }
    if (!current[index].has_bounds || !previous[index].has_bounds) {
      result.full = true;
      result.has_damage = true;
      result.rects.clear();
      result.rects.push_back(
          wy_rect{0.0f, 0.0f, static_cast<float>(frame.width), static_cast<float>(frame.height)});
      return result;
    }
    const wy_rect combined = Union(previous[index].bounds, current[index].bounds);
    const wy_rect clamped = Clamp(Expand(combined, expansion), frame.width, frame.height);
    if (clamped.w > 0.0f && clamped.h > 0.0f) {
      AddDamageRect(&result.rects, clamped);
    }
  }
  result.has_damage = !result.rects.empty();
  return result;
}

}  // namespace wenyi
