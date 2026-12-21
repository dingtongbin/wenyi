// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "wenyi/wenyi.h"

namespace wenyi {

// Column-major 2D affine transform:
// x' = m[0]*x + m[2]*y + m[4]
// y' = m[1]*x + m[3]*y + m[5]
struct Affine2D {
  float m[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
};

inline Affine2D AffineIdentity() { return Affine2D{}; }

inline Affine2D AffineMultiply(const Affine2D& a, const Affine2D& b) {
  Affine2D result;
  result.m[0] = a.m[0] * b.m[0] + a.m[2] * b.m[1];
  result.m[1] = a.m[1] * b.m[0] + a.m[3] * b.m[1];
  result.m[2] = a.m[0] * b.m[2] + a.m[2] * b.m[3];
  result.m[3] = a.m[1] * b.m[2] + a.m[3] * b.m[3];
  result.m[4] = a.m[0] * b.m[4] + a.m[2] * b.m[5] + a.m[4];
  result.m[5] = a.m[1] * b.m[4] + a.m[3] * b.m[5] + a.m[5];
  return result;
}

inline Affine2D AffineTranslate(float x, float y) {
  Affine2D result;
  result.m[4] = x;
  result.m[5] = y;
  return result;
}

inline Affine2D AffineScale(float x, float y) {
  Affine2D result;
  result.m[0] = x;
  result.m[3] = y;
  return result;
}

inline Affine2D AffineRotate(float radians) {
  Affine2D result;
  result.m[0] = std::cos(radians);
  result.m[1] = std::sin(radians);
  result.m[2] = -std::sin(radians);
  result.m[3] = std::cos(radians);
  return result;
}

inline bool AffineInvert(const Affine2D& value, Affine2D* out) {
  const float det = value.m[0] * value.m[3] - value.m[1] * value.m[2];
  if (std::fabs(det) <= 0.0000001f) {
    return false;
  }
  const float inv = 1.0f / det;
  Affine2D result;
  result.m[0] = value.m[3] * inv;
  result.m[1] = -value.m[1] * inv;
  result.m[2] = -value.m[2] * inv;
  result.m[3] = value.m[0] * inv;
  result.m[4] = -(result.m[0] * value.m[4] + result.m[2] * value.m[5]);
  result.m[5] = -(result.m[1] * value.m[4] + result.m[3] * value.m[5]);
  *out = result;
  return true;
}

inline void AffineApply(const Affine2D& value, float x, float y, float* out_x, float* out_y) {
  *out_x = value.m[0] * x + value.m[2] * y + value.m[4];
  *out_y = value.m[1] * x + value.m[3] * y + value.m[5];
}

struct PaintState {
  Affine2D transform;
  float opacity = 1.0f;
  int32_t blend = WY_BLEND_SRC_OVER;
  float blur = 0.0f;
  wy_color shadow_color = {};
  float shadow_offset_x = 0.0f;
  float shadow_offset_y = 0.0f;
  float shadow_blur = 0.0f;
  wy_color shadow_ambient_color = {};
  float shadow_ambient_offset_x = 0.0f;
  float shadow_ambient_offset_y = 0.0f;
  float shadow_ambient_blur = 0.0f;
  bool antialias = true;
  // Explicit tail padding keeps the full state fingerprint deterministic when
  // hashed as one contiguous block.
  uint8_t reserved[3] = {};
};

struct PaintGradient {
  int32_t type = WY_GRADIENT_LINEAR;
  int32_t spread = WY_GRADIENT_PAD;
  wy_point start = {};
  wy_point end = {};
  float radius = 0.0f;
  float angle = 0.0f;
  std::vector<wy_gradient_stop> stops;
};

enum class PaintCommandKind : uint8_t {
  kRect = 0,
  kView3D = 1,
  kPath = 2,
  kImage = 3,
  kText = 4,
  kPushClipRect = 5,
  kPushClipPath = 6,
  kPopClip = 7,
  kPushLayer = 8,
  kPopLayer = 9,
};

struct PaintRect {
  wy_rect rect = {};
  wy_color color = {};
  float radius[4] = {};
  PaintState state;
};

enum class PathVerbKind : uint8_t {
  kMoveTo = 0,
  kLineTo,
  kQuadTo,
  kCubicTo,
  kClose,
  kRect,
  kCircle,
  kEllipse,
};

struct PathVerb {
  // Fields are contiguous with explicit zero tail padding so a verb range can
  // be fingerprinted as one byte block without touching indeterminate padding.
  float values[6] = {};
  wy_rect rect = {};
  float radius = 0.0f;
  float radius_y = 0.0f;
  PathVerbKind kind = PathVerbKind::kMoveTo;
  uint8_t reserved[3] = {};
};

enum class PaintShapeKind : uint8_t {
  kNone = 0,
  kRoundedRect,
  kCircle,
};

struct PaintPath {
  std::vector<PathVerb> verbs;
  wy_color color = {};
  wy_fill_rule fill_rule = WY_FILL_NONZERO;
  PaintShapeKind shape = PaintShapeKind::kNone;
  wy_rect shape_rect = {};
  float shape_radius[4] = {};
  Affine2D shape_transform;
  bool stroke = false;
  float stroke_width = 1.0f;
  int32_t cap = WY_CAP_BUTT;
  int32_t join = WY_JOIN_MITER;
  float miter_limit = 4.0f;
  std::vector<float> dash;
  float dash_offset = 0.0f;
  bool use_gradient = false;
  PaintGradient gradient;
  PaintState state;
};

struct PaintImage {
  wy_texture texture = 0;
  wy_rect dst = {};
  wy_rect src = {};
  wy_color tint = {255, 255, 255, 255};
  int32_t filter = WY_IMAGE_NEAREST;
  PaintState state;
};

struct PaintText {
  std::string text;
  wy_text_style style = {};
  wy_point position = {};
  float box_width = 0.0f;
  // Non-zero only when the text node has an explicit width constraint. A
  // natural auto-width text box must not wrap at its own measured width.
  float wrap_width = 0.0f;
  // Layout-owned text snaps every glyph origin to the physical pixel grid
  // before rasterization, because a logical origin at 1x/1.5x can otherwise
  // leave stems between two physical columns. Immediate Canvas text keeps
  // explicit subpixel positioning and leaves this false.
  bool snap_origin = false;
  PaintState state;
};

struct PaintClip {
  bool rect = false;
  wy_rect rect_value = {};
  wy_fill_rule fill_rule = WY_FILL_NONZERO;
  std::vector<PathVerb> verbs;
  Affine2D transform;
  // Analytic rounded-rect metadata for rounded overflow clips. Backends that
  // support analytic rounded clips can skip flattening the contour verbs; the
  // verbs remain populated for lossless adapters and fallback renderers.
  bool rounded = false;
  wy_rect rounded_rect = {};
  float rounded_radius_x[4] = {};
  float rounded_radius_y[4] = {};
};

struct PaintLayer {
  // Stable node identity of the layer's owner. The GPU layer raster cache keys
  // retained layer textures by this identity, so a layer whose content and
  // device-space transform are unchanged can be re-composited without rebuilding
  // its subtree.
  uint64_t identity = 0;
  float opacity = 1.0f;
  int32_t blend = WY_BLEND_SRC_OVER;
  float blur = 0.0f;
  wy_color shadow_color = {};
  float shadow_offset_x = 0.0f;
  float shadow_offset_y = 0.0f;
  float shadow_blur = 0.0f;
  wy_color shadow_ambient_color = {};
  float shadow_ambient_offset_x = 0.0f;
  float shadow_ambient_offset_y = 0.0f;
  float shadow_ambient_blur = 0.0f;
};

struct PaintInstance {
  wy_mesh mesh = 0;
  wy_material material = 0;
  float transform[16] = {};
};

struct PaintView3D {
  wy_rect rect = {};
  wy_camera camera = {};
  wy_color clear_color = {};
  std::vector<PaintInstance> instances;
  PaintState state;
  // Sample count requested by the node (0/1 disables multisampling). The GPU
  // path renders 4x MSAA when this is >= 2; software reference uses 4x4
  // supersampling for the same request and a single center sample otherwise.
  uint8_t msaa = 4;
  uint8_t depth = 1;
  float render_scale = 0.0f;
};

struct PaintCommand {
  PaintCommandKind kind = PaintCommandKind::kPath;
  union {
    PaintRect rect;
    PaintView3D view3d;
    PaintPath path;
    PaintImage image;
    PaintText text;
    PaintClip clip;
    PaintLayer layer;
  };

  // The default state owns an empty path payload so legacy callers that tag
  // PaintCommandKind::kPath before filling fields keep a valid active member.
  // Hot snapshot emission uses the explicit kind constructor to construct only
  // the active payload instead of zero-initializing every variant.
  PaintCommand() { new (&path) PaintPath(); }
  explicit PaintCommand(PaintCommandKind command_kind) : kind(command_kind) { Construct(kind); }
  ~PaintCommand() { Destroy(); }
  PaintCommand(const PaintCommand& other) : kind(other.kind) { ConstructFrom(other); }
  PaintCommand(PaintCommand&& other) noexcept : kind(other.kind) { MoveFrom(other); }
  PaintCommand& operator=(const PaintCommand& other) {
    if (this == &other) {
      return *this;
    }
    Destroy();
    kind = PaintCommandKind::kRect;
    new (&rect) PaintRect();
    ConstructFrom(other);
    kind = other.kind;
    return *this;
  }
  PaintCommand& operator=(PaintCommand&& other) noexcept {
    if (this == &other) {
      return *this;
    }
    Destroy();
    kind = other.kind;
    MoveFrom(other);
    return *this;
  }

  // Resets the command to the freshly constructed state of `command_kind`.
  // Heap payloads (strings, path verbs, gradients) keep their capacity when the
  // kind is unchanged so a recycled frame snapshot can rebuild the same command
  // sequence without per-command allocations.
  void Prepare(PaintCommandKind command_kind) {
    if (kind != command_kind) {
      Destroy();
      kind = command_kind;
      Construct(command_kind);
      return;
    }
    switch (kind) {
      case PaintCommandKind::kRect:
      case PaintCommandKind::kPopClip:
        rect = PaintRect{};
        break;
      case PaintCommandKind::kView3D:
        view3d.rect = {};
        view3d.camera = {};
        view3d.clear_color = {};
        view3d.instances.clear();
        view3d.state = PaintState{};
        view3d.msaa = 4;
        view3d.depth = 1;
        view3d.render_scale = 0.0f;
        break;
      case PaintCommandKind::kPath:
        path.verbs.clear();
        path.color = {};
        path.fill_rule = WY_FILL_NONZERO;
        path.shape = PaintShapeKind::kNone;
        path.shape_rect = {};
        path.shape_radius[0] = 0.0f;
        path.shape_radius[1] = 0.0f;
        path.shape_radius[2] = 0.0f;
        path.shape_radius[3] = 0.0f;
        path.shape_transform = Affine2D{};
        path.stroke = false;
        path.stroke_width = 1.0f;
        path.cap = WY_CAP_BUTT;
        path.join = WY_JOIN_MITER;
        path.miter_limit = 4.0f;
        path.dash.clear();
        path.dash_offset = 0.0f;
        path.use_gradient = false;
        path.gradient.type = WY_GRADIENT_LINEAR;
        path.gradient.spread = WY_GRADIENT_PAD;
        path.gradient.start = {};
        path.gradient.end = {};
        path.gradient.radius = 0.0f;
        path.gradient.angle = 0.0f;
        path.gradient.stops.clear();
        path.state = PaintState{};
        break;
      case PaintCommandKind::kImage:
        image = PaintImage{};
        break;
      case PaintCommandKind::kText:
        text.text.clear();
        text.style = wy_text_style{};
        text.position = {};
        text.box_width = 0.0f;
        text.wrap_width = 0.0f;
        text.snap_origin = false;
        text.state = PaintState{};
        break;
      case PaintCommandKind::kPushClipRect:
      case PaintCommandKind::kPushClipPath:
        clip.rect = false;
        clip.rect_value = {};
        clip.fill_rule = WY_FILL_NONZERO;
        clip.verbs.clear();
        clip.transform = Affine2D{};
        clip.rounded = false;
        clip.rounded_rect = {};
        clip.rounded_radius_x[0] = 0.0f;
        clip.rounded_radius_x[1] = 0.0f;
        clip.rounded_radius_x[2] = 0.0f;
        clip.rounded_radius_x[3] = 0.0f;
        clip.rounded_radius_y[0] = 0.0f;
        clip.rounded_radius_y[1] = 0.0f;
        clip.rounded_radius_y[2] = 0.0f;
        clip.rounded_radius_y[3] = 0.0f;
        break;
      case PaintCommandKind::kPushLayer:
      case PaintCommandKind::kPopLayer:
        layer = PaintLayer{};
        break;
    }
  }

 private:
  void Construct(PaintCommandKind command_kind) {
    switch (command_kind) {
      case PaintCommandKind::kRect:
        new (&rect) PaintRect();
        break;
      case PaintCommandKind::kView3D:
        new (&view3d) PaintView3D();
        break;
      case PaintCommandKind::kPath:
        new (&path) PaintPath();
        break;
      case PaintCommandKind::kImage:
        new (&image) PaintImage();
        break;
      case PaintCommandKind::kText:
        new (&text) PaintText();
        break;
      case PaintCommandKind::kPushClipRect:
      case PaintCommandKind::kPushClipPath:
        new (&clip) PaintClip();
        break;
      case PaintCommandKind::kPushLayer:
      case PaintCommandKind::kPopLayer:
        new (&layer) PaintLayer();
        break;
      case PaintCommandKind::kPopClip:
        new (&rect) PaintRect();
        break;
    }
  }

  void Destroy() noexcept {
    switch (kind) {
      case PaintCommandKind::kRect:
      case PaintCommandKind::kPopClip:
        rect.~PaintRect();
        break;
      case PaintCommandKind::kView3D:
        view3d.~PaintView3D();
        break;
      case PaintCommandKind::kPath:
        path.~PaintPath();
        break;
      case PaintCommandKind::kImage:
        image.~PaintImage();
        break;
      case PaintCommandKind::kText:
        text.~PaintText();
        break;
      case PaintCommandKind::kPushClipRect:
      case PaintCommandKind::kPushClipPath:
        clip.~PaintClip();
        break;
      case PaintCommandKind::kPushLayer:
      case PaintCommandKind::kPopLayer:
        layer.~PaintLayer();
        break;
    }
  }

  void ConstructFrom(const PaintCommand& other) {
    switch (other.kind) {
      case PaintCommandKind::kRect:
        new (&rect) PaintRect(other.rect);
        break;
      case PaintCommandKind::kView3D:
        new (&view3d) PaintView3D(other.view3d);
        break;
      case PaintCommandKind::kPath:
        new (&path) PaintPath(other.path);
        break;
      case PaintCommandKind::kImage:
        new (&image) PaintImage(other.image);
        break;
      case PaintCommandKind::kText:
        new (&text) PaintText(other.text);
        break;
      case PaintCommandKind::kPushClipRect:
      case PaintCommandKind::kPushClipPath:
        new (&clip) PaintClip(other.clip);
        break;
      case PaintCommandKind::kPushLayer:
      case PaintCommandKind::kPopLayer:
        new (&layer) PaintLayer(other.layer);
        break;
      case PaintCommandKind::kPopClip:
        new (&rect) PaintRect(other.rect);
        break;
    }
  }

  void MoveFrom(PaintCommand& other) noexcept {
    switch (other.kind) {
      case PaintCommandKind::kRect:
        new (&rect) PaintRect(other.rect);
        break;
      case PaintCommandKind::kView3D:
        new (&view3d) PaintView3D(std::move(other.view3d));
        break;
      case PaintCommandKind::kPath:
        new (&path) PaintPath(std::move(other.path));
        break;
      case PaintCommandKind::kImage:
        new (&image) PaintImage(other.image);
        break;
      case PaintCommandKind::kText:
        new (&text) PaintText(std::move(other.text));
        break;
      case PaintCommandKind::kPushClipRect:
      case PaintCommandKind::kPushClipPath:
        new (&clip) PaintClip(std::move(other.clip));
        break;
      case PaintCommandKind::kPushLayer:
      case PaintCommandKind::kPopLayer:
        new (&layer) PaintLayer(other.layer);
        break;
      case PaintCommandKind::kPopClip:
        new (&rect) PaintRect(other.rect);
        break;
    }
  }
};

struct CommandAnalysis {
  uint64_t hash = 0;
  wy_rect bounds = {};
  PaintCommandKind kind = PaintCommandKind::kRect;
  bool has_bounds = false;
  bool control = false;
  // True when the same index had the same content hash on the previous frame.
  // Backends may retain compiled geometry/encoding for such commands.
  bool cacheable = false;
};

struct FrameDamage {
  bool full = false;
  bool has_damage = false;
  // Disjoint conservative rectangles. Callers that need a single scissor may
  // use their bounding union; capture/present expose the list directly.
  std::vector<wy_rect> rects;
};

// Immutable CPU frame consumed by software and GPU presenters. The scene tree is
// never traversed during rendering.
struct FrameSnapshot {
  uint64_t frame_id = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  float content_offset_x = 0.0f;
  float content_offset_y = 0.0f;
  // Combined scale identity used by glyph, path, layer and tile caches. Device,
  // page and pinch are kept separately for diagnostics; render_scale is their
  // product and is the factor actually applied to paint commands.
  float device_scale = 1.0f;
  float page_zoom = 1.0f;
  float pinch_zoom = 1.0f;
  float render_scale = 1.0f;
  uint64_t scale_epoch = 0;
  wy_color clear_color = {0, 0, 0, 255};
  std::vector<PaintCommand> commands;
  // Repeated renders of the same immutable frame (cached capture, idle GPU
  // present) reuse the command analysis and effect margin instead of hashing
  // every command again. BuildFrameSnapshotInto invalidates both caches.
  mutable std::vector<CommandAnalysis> analysis_cache;
  mutable bool analysis_cache_valid = false;
  mutable int effect_margin_cache = 0;
  mutable bool effect_margin_valid = false;
};

std::unique_ptr<FrameSnapshot> BuildFrameSnapshot(wy_context* ctx);
// Rebuilds `snapshot` in place, preserving the command vector's capacity.
void BuildFrameSnapshotInto(wy_context* ctx, FrameSnapshot& snapshot);

// Diagnostic offscreen 3D result shared by the GPU and software reference
// paths. Color is straight RGBA8 with a top-left origin, depth is normalized
// device depth in [0, 1] (0 = near plane, 1 = far/clear), and ids are 1-based
// indices into PaintView3D::instances with 0 meaning "no instance". The
// diagnostic path is for tests and debugging only; production frames render
// directly to the retained target without a readback.
struct View3DTargets {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> color;
  std::vector<float> depth;
  std::vector<uint32_t> ids;
};

inline uint32_t View3DPickId(const View3DTargets& targets, int x, int y) {
  if (x < 0 || y < 0 || x >= static_cast<int>(targets.width) ||
      y >= static_cast<int>(targets.height)) {
    return 0;
  }
  const size_t index = static_cast<size_t>(y) * targets.width + static_cast<size_t>(x);
  return index < targets.ids.size() ? targets.ids[index] : 0;
}

}  // namespace wenyi
