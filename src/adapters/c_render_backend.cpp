// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "adapters/c_render_backend.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <vector>

#include "core/internal.h"
#include "render/render_backend.h"
#include "text/font.h"

namespace wenyi {
namespace {

const Font* FontForHandle(wy_context* ctx, wy_font handle) {
  return ResolveContextFont(ctx, handle);
}

int TextureData(void* user, wy_texture handle, wy_backend_texture_info* out) {
  if (user == nullptr || out == nullptr) {
    return 1;
  }
  const auto* ctx = static_cast<wy_context*>(user);
  const TextureResource* texture = ctx->textures.Get(handle);
  if (texture == nullptr || texture->rgba.empty()) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->pixels = texture->rgba.data();
  out->width = texture->width;
  out->height = texture->height;
  out->stride = texture->stride;
  out->format = static_cast<int32_t>(texture->format);
  return 0;
}

int FontData(void* user, wy_font handle, wy_backend_font_info* out) {
  if (user == nullptr || out == nullptr) {
    return 1;
  }
  const Font* font = FontForHandle(static_cast<wy_context*>(user), handle);
  if (font == nullptr || !font->valid() || font->data() == nullptr || font->size() == 0) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->data = font->data();
  out->size = font->size();
  return 0;
}

int MeshData(void* user, wy_mesh handle, wy_backend_mesh_info* out) {
  if (user == nullptr || out == nullptr) {
    return 1;
  }
  const auto* ctx = static_cast<wy_context*>(user);
  const MeshResource* mesh = ctx->meshes.Get(handle);
  if (mesh == nullptr || mesh->vertices.empty()) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->vertices = mesh->vertices.data();
  out->vertex_count = static_cast<uint32_t>(mesh->vertices.size());
  out->indices = mesh->indices.empty() ? nullptr : mesh->indices.data();
  out->index_count = static_cast<uint32_t>(mesh->indices.size());
  return 0;
}

int MaterialData(void* user, wy_material handle, wy_backend_material_info* out) {
  if (user == nullptr || out == nullptr) {
    return 1;
  }
  const auto* ctx = static_cast<wy_context*>(user);
  const MaterialResource* material = ctx->materials.Get(handle);
  if (material == nullptr) {
    return 1;
  }
  out->struct_size = sizeof(*out);
  out->model = static_cast<int32_t>(material->model);
  out->base_color = material->base_color;
  out->base_texture = material->base_texture;
  out->cull_backfaces = material->cull_backfaces ? 1 : 0;
  return 0;
}

int32_t CommandKind(PaintCommandKind kind) {
  switch (kind) {
    case PaintCommandKind::kRect:
      return WY_BACKEND_COMMAND_RECT;
    case PaintCommandKind::kPath:
      return WY_BACKEND_COMMAND_PATH;
    case PaintCommandKind::kImage:
      return WY_BACKEND_COMMAND_IMAGE;
    case PaintCommandKind::kText:
      return WY_BACKEND_COMMAND_TEXT;
    case PaintCommandKind::kPushClipRect:
      return WY_BACKEND_COMMAND_PUSH_CLIP_RECT;
    case PaintCommandKind::kPushClipPath:
      return WY_BACKEND_COMMAND_PUSH_CLIP_PATH;
    case PaintCommandKind::kPopClip:
      return WY_BACKEND_COMMAND_POP_CLIP;
    case PaintCommandKind::kPushLayer:
      return WY_BACKEND_COMMAND_PUSH_LAYER;
    case PaintCommandKind::kPopLayer:
      return WY_BACKEND_COMMAND_POP_LAYER;
    case PaintCommandKind::kView3D:
      return WY_BACKEND_COMMAND_VIEW3D;
  }
  return WY_BACKEND_COMMAND_RECT;
}

int32_t VerbKind(PathVerbKind kind) {
  switch (kind) {
    case PathVerbKind::kMoveTo:
      return WY_BACKEND_PATH_MOVE_TO;
    case PathVerbKind::kLineTo:
      return WY_BACKEND_PATH_LINE_TO;
    case PathVerbKind::kQuadTo:
      return WY_BACKEND_PATH_QUAD_TO;
    case PathVerbKind::kCubicTo:
      return WY_BACKEND_PATH_CUBIC_TO;
    case PathVerbKind::kClose:
      return WY_BACKEND_PATH_CLOSE;
    case PathVerbKind::kRect:
      return WY_BACKEND_PATH_RECT;
    case PathVerbKind::kCircle:
      return WY_BACKEND_PATH_CIRCLE;
    case PathVerbKind::kEllipse:
      return WY_BACKEND_PATH_ELLIPSE;
  }
  return WY_BACKEND_PATH_MOVE_TO;
}

int32_t PathShape(PaintShapeKind shape) {
  switch (shape) {
    case PaintShapeKind::kNone:
      return WY_BACKEND_PATH_SHAPE_NONE;
    case PaintShapeKind::kRoundedRect:
      return WY_BACKEND_PATH_SHAPE_ROUNDED_RECT;
    case PaintShapeKind::kCircle:
      return WY_BACKEND_PATH_SHAPE_CIRCLE;
  }
  return WY_BACKEND_PATH_SHAPE_NONE;
}

void CopyState(const PaintState& source, wy_backend_paint_state* out) {
  std::memcpy(out->transform, source.transform.m, sizeof(out->transform));
  out->opacity = source.opacity;
  out->blend = source.blend;
  out->antialias = source.antialias ? 1 : 0;
  out->blur = source.blur;
  out->shadow_color = source.shadow_color;
  out->shadow_offset_x = source.shadow_offset_x;
  out->shadow_offset_y = source.shadow_offset_y;
  out->shadow_blur = source.shadow_blur;
  out->shadow_ambient_color = source.shadow_ambient_color;
  out->shadow_ambient_offset_x = source.shadow_ambient_offset_x;
  out->shadow_ambient_offset_y = source.shadow_ambient_offset_y;
  out->shadow_ambient_blur = source.shadow_ambient_blur;
}

void CopyGradient(const PaintGradient& source, wy_backend_gradient* out) {
  out->type = source.type;
  out->spread = source.spread;
  out->start = source.start;
  out->end = source.end;
  out->radius = source.radius;
  out->angle = source.angle;
  out->stops = source.stops.empty() ? nullptr : source.stops.data();
  out->stop_count = static_cast<uint32_t>(source.stops.size());
}

void CopyLayer(const PaintLayer& source, wy_backend_layer* out) {
  out->opacity = source.opacity;
  out->blend = source.blend;
  out->blur = source.blur;
  out->shadow_color = source.shadow_color;
  out->shadow_offset_x = source.shadow_offset_x;
  out->shadow_offset_y = source.shadow_offset_y;
  out->shadow_blur = source.shadow_blur;
  out->shadow_ambient_color = source.shadow_ambient_color;
  out->shadow_ambient_offset_x = source.shadow_ambient_offset_x;
  out->shadow_ambient_offset_y = source.shadow_ambient_offset_y;
  out->shadow_ambient_blur = source.shadow_ambient_blur;
}

// Converts one immutable FrameSnapshot into the frame-scoped C display list.
// Spans live in vectors reserved to their final size, so every pointer remains
// valid until present/render returns.
class FrameData {
 public:
  FrameData(wy_context* ctx, const FrameSnapshot& snapshot) : snapshot_(snapshot) {
    resources_.struct_size = sizeof(resources_);
    resources_.user = ctx;
    resources_.texture = &TextureData;
    resources_.font = &FontData;
    resources_.mesh = &MeshData;
    resources_.material = &MaterialData;
  }

  bool Build(wy_backend_frame* out) {
    size_t verb_count = 0;
    size_t instance_count = 0;
    for (const PaintCommand& command : snapshot_.commands) {
      if (command.kind == PaintCommandKind::kPath) {
        verb_count += command.path.verbs.size();
      } else if (command.kind == PaintCommandKind::kPushClipPath) {
        verb_count += command.clip.verbs.size();
      } else if (command.kind == PaintCommandKind::kView3D) {
        instance_count += command.view3d.instances.size();
      }
    }
    if (verb_count > std::numeric_limits<uint32_t>::max() ||
        instance_count > std::numeric_limits<uint32_t>::max() ||
        snapshot_.commands.size() > std::numeric_limits<uint32_t>::max()) {
      return false;
    }
    commands_.clear();
    verbs_.clear();
    instances_.clear();
    commands_.reserve(snapshot_.commands.size());
    verbs_.reserve(verb_count);
    instances_.reserve(instance_count);

    for (const PaintCommand& source : snapshot_.commands) {
      wy_backend_command command = {};
      command.kind = CommandKind(source.kind);
      switch (source.kind) {
        case PaintCommandKind::kRect:
          command.rect.rect = source.rect.rect;
          command.rect.color = source.rect.color;
          std::memcpy(command.rect.radius, source.rect.radius, sizeof(command.rect.radius));
          CopyState(source.rect.state, &command.rect.state);
          break;
        case PaintCommandKind::kPath:
          command.path.color = source.path.color;
          command.path.fill_rule = source.path.fill_rule;
          command.path.stroke = source.path.stroke ? 1 : 0;
          command.path.stroke_width = source.path.stroke_width;
          command.path.cap = source.path.cap;
          command.path.join = source.path.join;
          command.path.miter_limit = source.path.miter_limit;
          command.path.dash = source.path.dash.empty() ? nullptr : source.path.dash.data();
          command.path.dash_count = static_cast<uint32_t>(source.path.dash.size());
          command.path.dash_offset = source.path.dash_offset;
          command.path.shape = PathShape(source.path.shape);
          command.path.shape_rect = source.path.shape_rect;
          std::memcpy(command.path.shape_radius, source.path.shape_radius,
                      sizeof(command.path.shape_radius));
          std::memcpy(command.path.shape_transform, source.path.shape_transform.m,
                      sizeof(command.path.shape_transform));
          command.path.use_gradient = source.path.use_gradient ? 1 : 0;
          CopyGradient(source.path.gradient, &command.path.gradient);
          command.path.verbs = AppendVerbs(source.path.verbs);
          command.path.verb_count = static_cast<uint32_t>(source.path.verbs.size());
          CopyState(source.path.state, &command.path.state);
          break;
        case PaintCommandKind::kImage:
          command.image.texture = source.image.texture;
          command.image.dst = source.image.dst;
          command.image.src = source.image.src;
          command.image.tint = source.image.tint;
          command.image.filter = source.image.filter;
          CopyState(source.image.state, &command.image.state);
          break;
        case PaintCommandKind::kText:
          command.text.text = source.text.text.c_str();
          command.text.text_len = static_cast<uint32_t>(source.text.text.size());
          command.text.style = source.text.style;
          command.text.position = source.text.position;
          command.text.box_width = source.text.box_width;
          command.text.wrap_width = source.text.wrap_width;
          CopyState(source.text.state, &command.text.state);
          break;
        case PaintCommandKind::kPushClipRect:
          command.clip.rect = 1;
          command.clip.rect_value = source.clip.rect_value;
          std::memcpy(command.clip.transform, source.clip.transform.m,
                      sizeof(command.clip.transform));
          break;
        case PaintCommandKind::kPushClipPath:
          command.clip.rect = 0;
          command.clip.fill_rule = source.clip.fill_rule;
          command.clip.verbs = AppendVerbs(source.clip.verbs);
          command.clip.verb_count = static_cast<uint32_t>(source.clip.verbs.size());
          std::memcpy(command.clip.transform, source.clip.transform.m,
                      sizeof(command.clip.transform));
          break;
        case PaintCommandKind::kPushLayer:
          CopyLayer(source.layer, &command.layer);
          break;
        case PaintCommandKind::kView3D:
          command.view3d.rect = source.view3d.rect;
          command.view3d.camera = source.view3d.camera;
          command.view3d.clear_color = source.view3d.clear_color;
          command.view3d.instances = AppendInstances(source.view3d.instances);
          command.view3d.instance_count = static_cast<uint32_t>(source.view3d.instances.size());
          CopyState(source.view3d.state, &command.view3d.state);
          command.view3d.msaa = source.view3d.msaa;
          command.view3d.depth = source.view3d.depth;
          command.view3d.render_scale = source.view3d.render_scale;
          break;
        case PaintCommandKind::kPopClip:
        case PaintCommandKind::kPopLayer:
          break;
      }
      commands_.push_back(command);
    }

    out->struct_size = sizeof(*out);
    out->abi_version = WY_VERSION_PACKED;
    out->kind = WY_BACKEND_FRAME_ACCELERATED;
    out->frame_id = snapshot_.frame_id;
    out->width = static_cast<int32_t>(snapshot_.width);
    out->height = static_cast<int32_t>(snapshot_.height);
    out->content_offset_x = snapshot_.content_offset_x;
    out->content_offset_y = snapshot_.content_offset_y;
    out->clear_color = snapshot_.clear_color;
    out->stride = 0;
    out->pixels = nullptr;
    out->commands = commands_.empty() ? nullptr : commands_.data();
    out->command_count = static_cast<uint32_t>(commands_.size());
    out->resources = &resources_;
    return true;
  }

 private:
  const wy_backend_path_verb* AppendVerbs(const std::vector<PathVerb>& source) {
    if (source.empty()) {
      return nullptr;
    }
    const size_t base = verbs_.size();
    for (const PathVerb& verb : source) {
      wy_backend_path_verb out = {};
      out.kind = VerbKind(verb.kind);
      std::memcpy(out.values, verb.values, sizeof(out.values));
      out.rect = verb.rect;
      out.radius = verb.radius;
      out.radius_y = verb.radius_y;
      verbs_.push_back(out);
    }
    return verbs_.data() + base;
  }

  const wy_backend_instance* AppendInstances(const std::vector<PaintInstance>& source) {
    if (source.empty()) {
      return nullptr;
    }
    const size_t base = instances_.size();
    for (const PaintInstance& instance : source) {
      wy_backend_instance out = {};
      out.mesh = instance.mesh;
      out.material = instance.material;
      std::memcpy(out.transform, instance.transform, sizeof(out.transform));
      instances_.push_back(out);
    }
    return instances_.data() + base;
  }

  const FrameSnapshot& snapshot_;
  wy_backend_resources resources_ = {};
  std::vector<wy_backend_command> commands_;
  std::vector<wy_backend_path_verb> verbs_;
  std::vector<wy_backend_instance> instances_;
};

wy_backend_surface MakeSurface(const SurfaceNative& surface) {
  wy_backend_surface out = {};
  out.struct_size = sizeof(out);
  out.native_window = surface.window;
  out.native_display = surface.display;
  out.width = surface.width;
  out.height = surface.height;
  out.scale = surface.scale;
  out.present_mode = surface.present_mode;
  out.max_frames_in_flight = surface.max_frames_in_flight;
  return out;
}

class CRenderBackend final : public RenderBackend {
 public:
  explicit CRenderBackend(const wy_render_backend_adapter& adapter)
      : adapter_(adapter),
        id_(adapter.id != nullptr ? adapter.id : ""),
        accelerated_((adapter.capabilities & WY_BACKEND_CAPABILITY_ACCELERATED) != 0),
        has_software_((adapter.capabilities & WY_BACKEND_CAPABILITY_SOFTWARE) != 0) {}

  ~CRenderBackend() override {
    if (handle_ != nullptr && adapter_.destroy != nullptr) {
      adapter_.destroy(handle_);
    }
  }

  RenderBackendKind kind() const override {
    return accelerated_ ? RenderBackendKind::kGpu : RenderBackendKind::kSoftware;
  }

  bool available() const override {
    if (handle_ != nullptr) {
      return true;
    }
    if (adapter_.create == nullptr) {
      return true;
    }
    wy_backend_config config = {};
    config.struct_size = sizeof(config);
    config.renderer = accelerated_ ? WY_RENDERER_GPU : WY_RENDERER_SOFTWARE;
    config.allow_software_fallback = 0;
    handle_ = adapter_.create(&config);
    return handle_ != nullptr;
  }

  const char* driver() const override { return id_.c_str(); }
  const char* adapter() const override { return "external"; }

  uint32_t capabilities() const override {
    uint32_t result = adapter_.capabilities & ~WY_BACKEND_CAPABILITY_TIER_MASK;
    if (accelerated_) {
      result |= WY_RENDER_CAP_PRESENT;
    }
    return result;
  }

  bool render(wy_context* ctx, const FrameSnapshot& frame, Image* out) override {
    if (out == nullptr) {
      return false;
    }
    if (!has_software_ || adapter_.render_software == nullptr) {
      SetError(ctx, WY_ERR_UNSUPPORTED,
               "accelerated C backend does not provide CPU capture/readback");
      return false;
    }
    if (!available()) {
      return false;
    }
    out->width = frame.width;
    out->height = frame.height;
    out->stride = out->width * 4;
    try {
      out->rgba.assign(static_cast<size_t>(out->stride) * out->height, 0);
    } catch (...) {
      SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to allocate C backend software target");
      return false;
    }
    wy_backend_frame c_frame = {};
    c_frame.struct_size = sizeof(c_frame);
    c_frame.abi_version = WY_VERSION_PACKED;
    c_frame.kind = WY_BACKEND_FRAME_SOFTWARE;
    c_frame.frame_id = frame.frame_id;
    c_frame.width = static_cast<int32_t>(frame.width);
    c_frame.height = static_cast<int32_t>(frame.height);
    c_frame.content_offset_x = frame.content_offset_x;
    c_frame.content_offset_y = frame.content_offset_y;
    c_frame.clear_color = frame.clear_color;
    c_frame.stride = out->stride;
    c_frame.pixels = out->rgba.data();
    const bool rendered = adapter_.render_software(handle_, &c_frame) == 0;
    if (!rendered) {
      out->width = 0;
      out->height = 0;
      out->stride = 0;
      out->rgba.clear();
    }
    return rendered;
  }

  bool supports_present_mode(wy_context* ctx, const SurfaceNative& surface,
                             int32_t present_mode) override {
    (void)ctx;
    if (!accelerated_ || surface.window == nullptr) {
      return false;
    }
    if (present_mode == WY_PRESENT_MODE_DEFAULT || present_mode == WY_PRESENT_MODE_VSYNC) {
      return true;
    }
    if (adapter_.present_mode_supported == nullptr || !available()) {
      return false;
    }
    return adapter_.present_mode_supported(handle_, surface.window, present_mode) != 0;
  }

  bool attach_surface(wy_context* ctx, const SurfaceNative& surface) override {
    if (!accelerated_ || adapter_.attach_surface == nullptr) {
      SetError(ctx, WY_ERR_UNSUPPORTED, "C backend has no accelerated surface path");
      return false;
    }
    if (!available()) {
      SetError(ctx, WY_ERR_GPU, "C backend handle is unavailable");
      return false;
    }
    if (surface.present_mode != WY_PRESENT_MODE_DEFAULT &&
        surface.present_mode != WY_PRESENT_MODE_VSYNC) {
      if (adapter_.present_mode_supported == nullptr ||
          adapter_.present_mode_supported(handle_, surface.window, surface.present_mode) == 0) {
        SetError(ctx, WY_ERR_UNSUPPORTED, "C backend does not support the requested present mode");
        return false;
      }
    }
    const wy_backend_surface c_surface = MakeSurface(surface);
    return adapter_.attach_surface(handle_, &c_surface) == 0;
  }

  void detach_surface(wy_context* ctx, void* window) override {
    (void)ctx;
    if (accelerated_ && adapter_.detach_surface != nullptr && window != nullptr) {
      adapter_.detach_surface(handle_, window);
    }
  }

  bool present(wy_context* ctx, const FrameSnapshot& frame, const SurfaceNative& surface) override {
    if (!accelerated_ || adapter_.present == nullptr) {
      SetError(ctx, WY_ERR_UNSUPPORTED, "C backend has no accelerated present path");
      return false;
    }
    if (surface.window == nullptr || !available()) {
      SetError(ctx, WY_ERR_GPU, "C backend present target is unavailable");
      return false;
    }
    FrameData data(ctx, frame);
    wy_backend_frame c_frame = {};
    bool built = false;
    try {
      built = data.Build(&c_frame);
    } catch (...) {
      SetError(ctx, WY_ERR_OUT_OF_MEMORY, "failed to build the C backend display list");
      return false;
    }
    if (!built) {
      SetError(ctx, WY_ERR_UNSUPPORTED, "display list exceeds C backend ABI span limits");
      return false;
    }
    const wy_backend_surface c_surface = MakeSurface(surface);
    return adapter_.present(handle_, &c_frame, &c_surface) == 0;
  }

 private:
  const wy_render_backend_adapter& adapter_;
  std::string id_;
  bool accelerated_ = false;
  bool has_software_ = false;
  mutable void* handle_ = nullptr;
};

}  // namespace

std::unique_ptr<RenderBackend> CreateCRenderBackend(const wy_render_backend_adapter& adapter) {
  return std::make_unique<CRenderBackend>(adapter);
}

}  // namespace wenyi
