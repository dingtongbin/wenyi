// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "view3d_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <utility>

#include "wenyi/wenyi_3d.h"
#include "wenyi/wenyi_components.h"

namespace wenyi::view3d {
namespace {

constexpr uint32_t kMaxInstances = 65536u;

wy_status Fail(wy_context* ctx, wy_status status, const char* message, int32_t code,
               std::string_view operation) {
  SetStructuredError(ctx, status, message, WY_DOMAIN_3D, code, 2, operation);
  return status;
}

View3DState* StateOf(ComponentData& data) {
  return static_cast<View3DState*>(data.extension_state);
}

wy_value MakeI64(int64_t value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_I64;
  result.i64 = value;
  return result;
}

wy_value MakeF64(double value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_F64;
  result.f64 = value;
  return result;
}

wy_value MakeBool(bool value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_BOOL;
  result.u64 = value ? 1u : 0u;
  return result;
}

wy_value MakeColorValue(wy_color color) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_COLOR;
  result.color = color;
  return result;
}

wy_value MakeHandleValue(uint64_t handle, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_HANDLE;
  result.flags = flags;
  result.handle = handle;
  return result;
}

wy_value MakeU64Value(uint64_t value) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_U64;
  result.u64 = value;
  return result;
}

wy_value MakeRectValue(const wy_rect& rect, uint32_t flags = 0) {
  wy_value result = {};
  result.struct_size = WY_VALUE_MIN_SIZE;
  result.kind = WY_VALUE_RECT;
  result.flags = flags;
  result.rect = rect;
  return result;
}

bool ReadInteger(const wy_value& value, int64_t* out) {
  if (out == nullptr) {
    return false;
  }
  switch (value.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      *out = value.i64;
      return true;
    case WY_VALUE_U64:
      if (value.u64 > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return false;
      }
      *out = static_cast<int64_t>(value.u64);
      return true;
    case WY_VALUE_F64:
      if (!std::isfinite(value.f64) || value.f64 != std::floor(value.f64) ||
          value.f64 < static_cast<double>(std::numeric_limits<int64_t>::min()) ||
          value.f64 > static_cast<double>(std::numeric_limits<int64_t>::max())) {
        return false;
      }
      *out = static_cast<int64_t>(value.f64);
      return true;
    default:
      return false;
  }
}

bool ReadNumber(const wy_value& value, double* out) {
  if (out == nullptr) {
    return false;
  }
  switch (value.kind) {
    case WY_VALUE_I64:
    case WY_VALUE_DURATION_MS:
    case WY_VALUE_INDEX:
      *out = static_cast<double>(value.i64);
      return true;
    case WY_VALUE_U64:
      *out = static_cast<double>(value.u64);
      return true;
    case WY_VALUE_F64:
      *out = value.f64;
      return true;
    case WY_VALUE_BOOL:
      *out = value.u64 != 0 ? 1.0 : 0.0;
      return true;
    default:
      return false;
  }
}

bool ReadBool(const wy_value& value, bool* out) {
  if (out == nullptr) {
    return false;
  }
  if (value.kind == WY_VALUE_BOOL) {
    *out = value.u64 != 0;
    return true;
  }
  int64_t number = 0;
  if ((value.kind == WY_VALUE_I64 || value.kind == WY_VALUE_U64) && ReadInteger(value, &number) &&
      (number == 0 || number == 1)) {
    *out = number != 0;
    return true;
  }
  return false;
}

bool ReadHandle(const wy_value& value, uint64_t* out) {
  if (out == nullptr) {
    return false;
  }
  if (value.kind == WY_VALUE_HANDLE) {
    *out = value.handle;
    return true;
  }
  int64_t number = 0;
  if ((value.kind == WY_VALUE_I64 || value.kind == WY_VALUE_U64 || value.kind == WY_VALUE_F64) &&
      ReadInteger(value, &number) && number >= 0) {
    *out = static_cast<uint64_t>(number);
    return true;
  }
  return false;
}

bool ReadCameraValue(const wy_value& value, wy_camera* out) {
  if (out == nullptr || value.kind != WY_VALUE_OPAQUE ||
      value.handle != WY_VIEW3D_VALUE_TYPE_CAMERA || value.ptr == nullptr ||
      value.u64 != sizeof(wy_camera)) {
    return false;
  }
  const auto* camera = static_cast<const wy_camera*>(value.ptr);
  if (!ValidStruct(camera, sizeof(*camera)) || !ValidateCamera(*camera)) {
    return false;
  }
  std::memcpy(out, camera, sizeof(*out));
  return true;
}

bool ReadTransformValue(const wy_value& value, float out[16]) {
  if (out == nullptr || value.kind != WY_VALUE_OPAQUE ||
      value.handle != WY_VIEW3D_VALUE_TYPE_TRANSFORM || value.ptr == nullptr ||
      value.u64 != 16u * sizeof(float)) {
    return false;
  }
  const auto* transform = static_cast<const float*>(value.ptr);
  if (!ValidateTransform(transform)) {
    return false;
  }
  std::memcpy(out, transform, 16u * sizeof(float));
  return true;
}

void EmitPicked(wy_context* ctx, wy_node host, const wy_component_view3d_pick& pick) {
  const wy_value payload =
      MakeHandleValue(pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT ? pick.instance : 0);
  const int32_t index =
      (pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) ? static_cast<int32_t>(pick.instance_index) : -1;
  DispatchComponentEvent(ctx, host, WY_COMPONENT_EVENT_PICKED, &payload, nullptr, nullptr, index,
                         0);
}

void EmitCameraChanged(wy_context* ctx, wy_node host) {
  DispatchComponentEvent(ctx, host, WY_COMPONENT_EVENT_CAMERA_CHANGED, nullptr, nullptr, nullptr, 0,
                         0);
}

void EmitTransformChanged(wy_context* ctx, wy_node host, wy_instance instance) {
  const wy_value payload = MakeHandleValue(instance);
  DispatchComponentEvent(ctx, host, WY_COMPONENT_EVENT_TRANSFORM_CHANGED, &payload, nullptr,
                         nullptr, 0, 0);
}

bool PickLocal(wy_context* ctx, View3DState& state, float x, float y,
               wy_component_view3d_pick* out) {
  PruneDeadInstances(ctx, state);
  return Pick(ctx, state, x, y, out);
}

}  // namespace

void InitDefaults(View3DState& state) {
  wy3d_view3d_desc_init(&state.desc, sizeof(state.desc));
  state.picking = true;
}

void PruneDeadInstances(wy_context* ctx, View3DState& state) {
  if (ctx == nullptr) {
    return;
  }
  state.instances.erase(
      std::remove_if(state.instances.begin(), state.instances.end(),
                     [&](wy_instance handle) { return ctx->instances.Get(handle) == nullptr; }),
      state.instances.end());
}

bool ViewportRect(wy_context* ctx, const View3DState& state, wy_rect* out) {
  if (out == nullptr) {
    return false;
  }
  if (ctx == nullptr) {
    return false;
  }
  if (state.view_node != 0) {
    const Node* view = FindNode(ctx, state.view_node);
    if (view != nullptr && view->layout.w > 0.0f && view->layout.h > 0.0f) {
      *out = view->layout;
      return true;
    }
  }
  const Node* host = FindNode(ctx, state.host);
  if (host == nullptr) {
    return false;
  }
  const float left = host->layout.x + host->style.border_width[3] + host->style.padding[3];
  const float top = host->layout.y + host->style.border_width[0] + host->style.padding[0];
  const float width = host->layout.w - host->style.border_width[1] - host->style.border_width[3] -
                      host->style.padding[1] - host->style.padding[3];
  const float height = host->layout.h - host->style.border_width[0] - host->style.border_width[2] -
                       host->style.padding[0] - host->style.padding[2];
  *out = wy_rect{left, top, std::max(0.0f, width), std::max(0.0f, height)};
  return out->w > 0.0f && out->h > 0.0f;
}

void UpdateA11y(wy_context* ctx, View3DState& state) {
  if (ctx == nullptr || state.host == 0) {
    return;
  }
  Node* node = FindNode(ctx, state.host);
  if (node == nullptr) {
    return;
  }
  if (node->A11yName().empty()) {
    node->MutableA11yName() = "View3D";
  }
  std::string description = "3D viewport, ";
  description +=
      state.desc.camera.projection == WY_PROJECTION_ORTHOGRAPHIC ? "orthographic" : "perspective";
  description += " camera, ";
  description += std::to_string(state.instances.size());
  description += state.instances.size() == 1 ? " instance" : " instances";
  node->MutableA11yDescription() = std::move(description);
}

void SyncVisual(wy_context* ctx, View3DState& state) {
  if (ctx == nullptr) {
    return;
  }
  PruneDeadInstances(ctx, state);
  Node* view = state.view_node != 0 ? FindNode(ctx, state.view_node) : nullptr;
  if (view != nullptr) {
    view->Extras().view3d = state.desc;
    view->Extras().view3d.struct_size = sizeof(wy_view3d_desc);
    view->Extras().view3d_instances = state.instances;
    MarkPaintDirty(ctx, state.view_node);
  }
  if (state.host != 0) {
    MarkPaintDirty(ctx, state.host);
  }
  UpdateA11y(ctx, state);
}

void RequestRepaint(wy_context* ctx, View3DState& state) {
  if (ctx == nullptr) {
    return;
  }
  if (state.view_node != 0) {
    MarkPaintDirty(ctx, state.view_node);
  }
  if (state.host != 0) {
    MarkPaintDirty(ctx, state.host);
  }
  ctx->dirty = true;
}

uint64_t Capabilities() {
  return static_cast<uint64_t>(WY_VIEW3D_CAP_VIEW3D_COMPONENT | WY_VIEW3D_CAP_TEXTURE_SAMPLING |
                               WY_VIEW3D_CAP_CAMERA | WY_VIEW3D_CAP_RAY_PICK |
                               WY_VIEW3D_CAP_DPI_RESIZE | WY_VIEW3D_CAP_MULTI_WINDOW);
}

namespace {

wy_status CreateView3D(wy_context* ctx, wy_node host, ComponentData& data,
                       std::string_view operation) {
  (void)operation;
  View3DState* state = new (std::nothrow) View3DState();
  if (state == nullptr) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  state->ctx = ctx;
  state->host = host;
  InitDefaults(*state);
  data.extension_state = state;

  wy_style view_style = {};
  wy_style_init(&view_style, sizeof(view_style));
  view_style.position = WY_POSITION_ABSOLUTE;
  view_style.display = WY_DISPLAY_BLOCK;
  view_style.left.kind = WY_LENGTH_PX;
  view_style.left.value = 0.0f;
  view_style.top.kind = WY_LENGTH_PX;
  view_style.top.value = 0.0f;
  view_style.width.kind = WY_LENGTH_PERCENT;
  view_style.width.value = 100.0f;
  view_style.height.kind = WY_LENGTH_PERCENT;
  view_style.height.value = 100.0f;
  view_style.flex_shrink = 0.0f;
  const wy_node view_id = CreateNode(ctx, host, WY_NODE_VIEW3D, &view_style);
  if (view_id == 0) {
    data.extension_state = nullptr;
    delete state;
    return WY_ERR_OUT_OF_MEMORY;
  }
  Node* view_node = FindNode(ctx, view_id);
  if (view_node != nullptr) {
    view_node->a11y_flags = WY_A11Y_HIDDEN;
    view_node->a11y_role = WY_A11Y_ROLE_NONE;
  }
  state->view_node = view_id;
  SyncVisual(ctx, *state);
  return WY_OK;
}

bool SetView3DProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                       const wy_value& value, std::string_view operation, wy_status* out_status) {
  if (prop < 0x0C00 || prop > 0x0CFF) {
    return false;
  }
  View3DState* state = StateOf(data);
  if (state == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  switch (prop) {
    case WY_PROP_CAMERA: {
      wy_camera camera = {};
      if (!ReadCameraValue(value, &camera)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT,
                           "camera property expects an opaque wy_camera", 101, operation);
        return true;
      }
      state->desc.camera = camera;
      SyncVisual(ctx, *state);
      EmitCameraChanged(ctx, host);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_INSTANCE: {
      uint64_t handle = 0;
      if (!ReadHandle(value, &handle)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "instance property expects a handle", 102,
                           operation);
        return true;
      }
      if (handle == 0) {
        state->instances.clear();
        SyncVisual(ctx, *state);
        *out_status = WY_OK;
        return true;
      }
      if (ctx->instances.Get(handle) == nullptr) {
        *out_status =
            Fail(ctx, WY_ERR_INVALID_HANDLE, "instance handle is invalid or stale", 103, operation);
        return true;
      }
      if (state->instances.size() >= kMaxInstances) {
        *out_status = Fail(ctx, WY_ERR_LIMIT, "view instance limit reached", 104, operation);
        return true;
      }
      state->instances.push_back(handle);
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_PICKING: {
      bool parsed = false;
      if (!ReadBool(value, &parsed)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "picking expects bool", 105, operation);
        return true;
      }
      state->picking = parsed;
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_CLEAR_COLOR: {
      if (value.kind != WY_VALUE_COLOR) {
        *out_status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT, "clear_color expects a color", 106, operation);
        return true;
      }
      state->desc.clear_color = value.color;
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_MSAA: {
      int64_t samples = 0;
      if (!ReadInteger(value, &samples) || (samples != 1 && samples != 4)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "msaa must be 1 or 4", 107, operation);
        return true;
      }
      state->desc.msaa = static_cast<uint8_t>(samples);
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_DEPTH: {
      bool parsed = false;
      if (!ReadBool(value, &parsed)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "depth expects bool", 108, operation);
        return true;
      }
      state->desc.depth = parsed ? 1 : 0;
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_RENDER_SCALE: {
      double scale = 0.0;
      if (!ReadNumber(value, &scale) || !std::isfinite(scale) || scale < 0.1 || scale > 4.0) {
        *out_status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT, "render_scale is out of range", 109, operation);
        return true;
      }
      state->desc.render_scale = static_cast<float>(scale);
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_CONTINUOUS: {
      bool parsed = false;
      if (!ReadBool(value, &parsed)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "continuous expects bool", 110, operation);
        return true;
      }
      state->desc.continuous = parsed ? 1 : 0;
      SyncVisual(ctx, *state);
      if (parsed) {
        wy_context_request_frame(ctx);
      }
      *out_status = WY_OK;
      return true;
    }
    case WY_PROP_INSTANCE_COUNT:
      *out_status = Fail(ctx, WY_ERR_READ_ONLY, "instance_count is read-only", 111, operation);
      return true;
    default:
      *out_status = WY_ERR_UNSUPPORTED;
      return true;
  }
}

bool GetView3DProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                       wy_value* out, std::string_view operation, wy_status* out_status) {
  (void)host;
  (void)operation;
  if (prop < 0x0C00 || prop > 0x0CFF) {
    return false;
  }
  View3DState* state = StateOf(data);
  if (state == nullptr || out == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  *out_status = WY_OK;
  switch (prop) {
    case WY_PROP_CAMERA:
      *out = wy_value_opaque(WY_VIEW3D_VALUE_TYPE_CAMERA, &state->desc.camera,
                             sizeof(state->desc.camera));
      out->flags |= WY_VALUE_FLAG_BORROWED;
      break;
    case WY_PROP_INSTANCE:
      PruneDeadInstances(ctx, *state);
      *out = MakeHandleValue(state->instances.empty() ? 0 : state->instances.back());
      break;
    case WY_PROP_PICKING:
      *out = MakeBool(state->picking);
      break;
    case WY_PROP_CLEAR_COLOR:
      *out = MakeColorValue(state->desc.clear_color);
      break;
    case WY_PROP_MSAA:
      *out = MakeI64(state->desc.msaa);
      break;
    case WY_PROP_DEPTH:
      *out = MakeBool(state->desc.depth != 0);
      break;
    case WY_PROP_RENDER_SCALE:
      *out = MakeF64(static_cast<double>(state->desc.render_scale));
      break;
    case WY_PROP_CONTINUOUS:
      *out = MakeBool(state->desc.continuous != 0);
      break;
    case WY_PROP_INSTANCE_COUNT:
      PruneDeadInstances(ctx, *state);
      *out = MakeI64(static_cast<int64_t>(state->instances.size()));
      out->flags |= WY_VALUE_FLAG_READ_ONLY;
      break;
    default:
      *out_status = WY_ERR_UNSUPPORTED;
      break;
  }
  return true;
}

bool ResetView3DProperty(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                         std::string_view operation, wy_status* out_status) {
  if (prop < 0x0C00 || prop > 0x0CFF) {
    return false;
  }
  View3DState* state = StateOf(data);
  if (state == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  View3DState defaults;
  InitDefaults(defaults);
  switch (prop) {
    case WY_PROP_CAMERA:
      state->desc.camera = defaults.desc.camera;
      SyncVisual(ctx, *state);
      EmitCameraChanged(ctx, host);
      *out_status = WY_OK;
      return true;
    case WY_PROP_INSTANCE:
      state->instances.clear();
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    case WY_PROP_PICKING:
      state->picking = defaults.picking;
      *out_status = WY_OK;
      return true;
    case WY_PROP_CLEAR_COLOR:
      state->desc.clear_color = defaults.desc.clear_color;
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    case WY_PROP_MSAA:
      state->desc.msaa = defaults.desc.msaa;
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    case WY_PROP_DEPTH:
      state->desc.depth = defaults.desc.depth;
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    case WY_PROP_RENDER_SCALE:
      state->desc.render_scale = defaults.desc.render_scale;
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    case WY_PROP_CONTINUOUS:
      state->desc.continuous = defaults.desc.continuous;
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    case WY_PROP_INSTANCE_COUNT:
      *out_status = Fail(ctx, WY_ERR_READ_ONLY, "instance_count is read-only", 112, operation);
      return true;
    default:
      *out_status = WY_ERR_UNSUPPORTED;
      return true;
  }
}

wy_status EmitQueryItem(wy_query_fn fn, void* user, const wy_query_item& item) {
  const int32_t decision = fn(user, &item);
  if (decision < 0) {
    return static_cast<wy_status>(decision);
  }
  return WY_OK;
}

wy_query_item MakeQueryItem(uint32_t query_id) {
  wy_query_item item = {};
  item.struct_size = WY_QUERY_ITEM_MIN_SIZE;
  item.query_id = query_id;
  item.value.struct_size = WY_VALUE_MIN_SIZE;
  item.value.kind = WY_VALUE_NONE;
  return item;
}

bool InvokeView3D(wy_context* ctx, wy_node host, ComponentData& data, uint32_t action,
                  const wy_value* args, uint32_t argc, wy_value* result, wy_status* out_status) {
  const bool is_3d_action = action >= WY_ACTION_CAMERA_SET && action <= WY_ACTION_REPAINT;
  if (!is_3d_action) {
    return false;
  }
  View3DState* state = StateOf(data);
  if (state == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  auto require_args = [&](uint32_t minimum, uint32_t maximum) {
    if (argc < minimum || argc > maximum || (args == nullptr && argc != 0)) {
      *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "action argument count is invalid", 120,
                         "component.invoke");
      return false;
    }
    return true;
  };
  switch (action) {
    case WY_ACTION_CAMERA_SET: {
      if (!require_args(1, 1)) {
        return true;
      }
      wy_camera camera = {};
      if (!ReadCameraValue(args[0], &camera)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "camera_set expects an opaque wy_camera",
                           121, "component.invoke");
        return true;
      }
      state->desc.camera = camera;
      SyncVisual(ctx, *state);
      EmitCameraChanged(ctx, host);
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_TRANSFORM_SET: {
      if (!require_args(2, 2)) {
        return true;
      }
      uint64_t handle = 0;
      if (!ReadHandle(args[0], &handle)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "transform_set expects an instance handle",
                           122, "component.invoke");
        return true;
      }
      InstanceResource* instance = ctx->instances.Get(handle);
      if (instance == nullptr) {
        *out_status = Fail(ctx, WY_ERR_INVALID_HANDLE, "instance handle is invalid or stale", 123,
                           "component.invoke");
        return true;
      }
      float transform[16] = {};
      if (!ReadTransformValue(args[1], transform)) {
        *out_status =
            Fail(ctx, WY_ERR_INVALID_ARGUMENT,
                 "transform_set expects an opaque float[16] transform", 135, "component.invoke");
        return true;
      }
      std::memcpy(instance->transform, transform, sizeof(instance->transform));
      ++ctx->content_generation;
      RequestRepaint(ctx, *state);
      EmitTransformChanged(ctx, host, handle);
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_PICK_AT: {
      if (!require_args(2, 2)) {
        return true;
      }
      double x = 0.0;
      double y = 0.0;
      if (!ReadNumber(args[0], &x) || !ReadNumber(args[1], &y) || !std::isfinite(x) ||
          !std::isfinite(y)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "pick_at expects finite x and y", 124,
                           "component.invoke");
        return true;
      }
      wy_component_view3d_pick pick = {};
      pick.struct_size = WY_COMPONENT_VIEW3D_PICK_MIN_SIZE;
      PickLocal(ctx, *state, static_cast<float>(x), static_cast<float>(y), &pick);
      if (result != nullptr) {
        *result = MakeHandleValue(pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT ? pick.instance : 0, 0);
      }
      EmitPicked(ctx, host, pick);
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_INSTANCE_ADD: {
      if (!require_args(1, 1)) {
        return true;
      }
      uint64_t handle = 0;
      if (!ReadHandle(args[0], &handle) || handle == 0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "instance_add expects an instance handle",
                           125, "component.invoke");
        return true;
      }
      if (ctx->instances.Get(handle) == nullptr) {
        *out_status = Fail(ctx, WY_ERR_INVALID_HANDLE, "instance handle is invalid or stale", 126,
                           "component.invoke");
        return true;
      }
      if (state->instances.size() >= kMaxInstances) {
        *out_status =
            Fail(ctx, WY_ERR_LIMIT, "view instance limit reached", 127, "component.invoke");
        return true;
      }
      state->instances.push_back(handle);
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_INSTANCE_REMOVE: {
      if (!require_args(1, 1)) {
        return true;
      }
      uint64_t handle = 0;
      if (!ReadHandle(args[0], &handle) || handle == 0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT,
                           "instance_remove expects an instance handle", 128, "component.invoke");
        return true;
      }
      if (ctx->instances.Get(handle) == nullptr) {
        *out_status = Fail(ctx, WY_ERR_INVALID_HANDLE, "instance handle is invalid or stale", 129,
                           "component.invoke");
        return true;
      }
      state->instances.erase(std::remove(state->instances.begin(), state->instances.end(), handle),
                             state->instances.end());
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_INSTANCE_CLEAR: {
      if (!require_args(0, 0)) {
        return true;
      }
      state->instances.clear();
      SyncVisual(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    case WY_ACTION_REPAINT: {
      if (!require_args(0, 0)) {
        return true;
      }
      RequestRepaint(ctx, *state);
      *out_status = WY_OK;
      return true;
    }
    default:
      *out_status = WY_ERR_UNSUPPORTED;
      return true;
  }
}

bool QueryView3D(wy_context* ctx, wy_node host, ComponentData& data, uint32_t query,
                 const wy_value* args, uint32_t argc, wy_query_fn fn, void* user,
                 wy_status* out_status) {
  (void)host;
  const bool is_3d_query = query == WY_QUERY_RAY_PICK || query == WY_QUERY_CAMERA ||
                           query == WY_QUERY_VIEW_BOUNDS || query == WY_QUERY_3D_CAPS;
  if (!is_3d_query) {
    return false;
  }
  View3DState* state = StateOf(data);
  if (state == nullptr) {
    *out_status = WY_ERR_INVALID_STATE;
    return true;
  }
  switch (query) {
    case WY_QUERY_RAY_PICK: {
      if (argc != 2 || args == nullptr) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "ray_pick expects two coordinates", 130,
                           "component.query");
        return true;
      }
      double x = 0.0;
      double y = 0.0;
      if (!ReadNumber(args[0], &x) || !ReadNumber(args[1], &y) || !std::isfinite(x) ||
          !std::isfinite(y)) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "ray_pick coordinates are invalid", 131,
                           "component.query");
        return true;
      }
      wy_component_view3d_pick pick = {};
      pick.struct_size = WY_COMPONENT_VIEW3D_PICK_MIN_SIZE;
      PickLocal(ctx, *state, static_cast<float>(x), static_cast<float>(y), &pick);
      wy_query_item item = MakeQueryItem(query);
      item.data = &pick;
      item.data_size = sizeof(pick);
      item.value = MakeHandleValue(pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT ? pick.instance : 0,
                                   WY_VALUE_FLAG_READ_ONLY);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_CAMERA: {
      if (argc != 0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "camera query takes no arguments", 132,
                           "component.query");
        return true;
      }
      wy_query_item item = MakeQueryItem(query);
      item.data = &state->desc.camera;
      item.data_size = sizeof(state->desc.camera);
      item.value = wy_value_opaque(WY_VIEW3D_VALUE_TYPE_CAMERA, &state->desc.camera,
                                   sizeof(state->desc.camera));
      item.value.flags |= WY_VALUE_FLAG_BORROWED;
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_VIEW_BOUNDS: {
      if (argc != 0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "view_bounds query takes no arguments",
                           133, "component.query");
        return true;
      }
      wy_rect bounds = {};
      if (!ViewportRect(ctx, *state, &bounds)) {
        bounds = wy_rect{};
      }
      wy_query_item item = MakeQueryItem(query);
      item.value = MakeRectValue(bounds, WY_VALUE_FLAG_READ_ONLY);
      item.data = &bounds;
      item.data_size = sizeof(bounds);
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    case WY_QUERY_3D_CAPS: {
      if (argc != 0) {
        *out_status = Fail(ctx, WY_ERR_INVALID_ARGUMENT, "3d_caps query takes no arguments", 134,
                           "component.query");
        return true;
      }
      wy_query_item item = MakeQueryItem(query);
      item.value = MakeU64Value(Capabilities());
      *out_status = EmitQueryItem(fn, user, item);
      return true;
    }
    default:
      *out_status = WY_ERR_UNSUPPORTED;
      return true;
  }
}

void SyncView3DLayout(wy_context* ctx, wy_node host, ComponentData& data) {
  (void)host;
  View3DState* state = StateOf(data);
  if (state != nullptr) {
    SyncVisual(ctx, *state);
  }
}

bool View3DPointerEvent(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event,
                        bool* out_capture) {
  if (out_capture != nullptr) {
    *out_capture = false;
  }
  View3DState* state = StateOf(data);
  if (state == nullptr || !state->picking) {
    return false;
  }
  const bool primary_pointer =
      event.button == WY_POINTER_BUTTON_LEFT || event.pointer_type == WY_POINTER_TYPE_TOUCH ||
      event.pointer_type == WY_POINTER_TYPE_PEN;
  if (event.type != WY_EVENT_POINTER_DOWN || !primary_pointer) {
    return false;
  }
  const Node* host_node = FindNode(ctx, host);
  if (host_node == nullptr || !host_node->enabled || !host_node->visible) {
    return false;
  }
  float layout_x = 0.0f;
  float layout_y = 0.0f;
  if (!MapScenePointToNodeLayout(ctx, *host_node, event.x, event.y, &layout_x, &layout_y)) {
    return false;
  }
  wy_rect viewport = {};
  if (!ViewportRect(ctx, *state, &viewport)) {
    return false;
  }
  const float local_x = layout_x - viewport.x;
  const float local_y = layout_y - viewport.y;
  if (local_x < 0.0f || local_y < 0.0f || local_x >= viewport.w || local_y >= viewport.h) {
    return false;
  }
  wy_component_view3d_pick pick = {};
  pick.struct_size = WY_COMPONENT_VIEW3D_PICK_MIN_SIZE;
  PickLocal(ctx, *state, local_x, local_y, &pick);
  EmitPicked(ctx, host, pick);
  return true;
}

void View3DA11yAction(wy_context* ctx, wy_node host, ComponentData& data, int32_t action,
                      float value) {
  (void)value;
  if (action != WY_A11Y_ACTION_ACTIVATE) {
    return;
  }
  View3DState* state = StateOf(data);
  if (state == nullptr) {
    return;
  }
  wy_rect viewport = {};
  if (!ViewportRect(ctx, *state, &viewport)) {
    return;
  }
  wy_component_view3d_pick pick = {};
  pick.struct_size = WY_COMPONENT_VIEW3D_PICK_MIN_SIZE;
  PickLocal(ctx, *state, viewport.w * 0.5f, viewport.h * 0.5f, &pick);
  EmitPicked(ctx, host, pick);
}

bool View3DHasMotion(wy_context* ctx, wy_node host, ComponentData& data) {
  (void)ctx;
  (void)host;
  const View3DState* state = StateOf(data);
  return state != nullptr && state->desc.continuous != 0;
}

void DestroyView3DState(void* state) { delete static_cast<View3DState*>(state); }

ComponentExtensionOps MakeOps() {
  ComponentExtensionOps ops = {};
  ops.create = [](wy_context* ctx, wy_node host, ComponentData& data,
                  std::string_view operation) -> wy_status {
    try {
      return CreateView3D(ctx, host, data, operation);
    } catch (...) {
      return WY_ERR_OUT_OF_MEMORY;
    }
  };
  ops.destroy = [](void* state) {
    try {
      DestroyView3DState(state);
    } catch (...) {
    }
  };
  ops.set_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                        const wy_value& value, std::string_view operation,
                        wy_status* out_status) -> bool {
    try {
      return SetView3DProperty(ctx, host, data, prop, value, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.get_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                        wy_value* out, std::string_view operation, wy_status* out_status) -> bool {
    try {
      return GetView3DProperty(ctx, host, data, prop, out, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.reset_property = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                          std::string_view operation, wy_status* out_status) -> bool {
    try {
      return ResetView3DProperty(ctx, host, data, prop, operation, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.invoke = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t action,
                  const wy_value* args, uint32_t argc, wy_value* result,
                  wy_status* out_status) -> bool {
    try {
      return InvokeView3D(ctx, host, data, action, args, argc, result, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.query = [](wy_context* ctx, wy_node host, ComponentData& data, uint32_t query,
                 const wy_value* args, uint32_t argc, wy_query_fn fn, void* user,
                 wy_status* out_status) -> bool {
    try {
      return QueryView3D(ctx, host, data, query, args, argc, fn, user, out_status);
    } catch (...) {
      if (out_status != nullptr) {
        *out_status = WY_ERR_OUT_OF_MEMORY;
      }
      return true;
    }
  };
  ops.sync_layout = [](wy_context* ctx, wy_node host, ComponentData& data) {
    try {
      SyncView3DLayout(ctx, host, data);
    } catch (...) {
    }
  };
  ops.pointer_event = [](wy_context* ctx, wy_node host, ComponentData& data,
                         const DebugEvent& event, bool* out_capture) -> bool {
    try {
      return View3DPointerEvent(ctx, host, data, event, out_capture);
    } catch (...) {
      if (out_capture != nullptr) {
        *out_capture = false;
      }
      return false;
    }
  };
  ops.a11y_action = [](wy_context* ctx, wy_node host, ComponentData& data, int32_t action,
                       float value) {
    try {
      View3DA11yAction(ctx, host, data, action, value);
    } catch (...) {
    }
  };
  ops.has_motion = [](wy_context* ctx, wy_node host, ComponentData& data) -> bool {
    try {
      return View3DHasMotion(ctx, host, data);
    } catch (...) {
      return false;
    }
  };
  return ops;
}

}  // namespace
}  // namespace wenyi::view3d

namespace wenyi {

const ComponentExtensionOps* View3DComponentExtensionOps() {
  static const ComponentExtensionOps ops = view3d::MakeOps();
  return &ops;
}

}  // namespace wenyi
