// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>
#include <utility>

#include "core/component_runtime.h"
#include "wenyi/wenyi_3d.h"

namespace {

constexpr uint32_t kMaxMeshVertices = 1000000u;
constexpr uint32_t kMaxMeshIndices = 3000000u;

wy_status Fail3D(wy_context* ctx, wy_status status, const char* message, int32_t code,
                 const char* operation) {
  wenyi::SetStructuredError(ctx, status, message, WY_DOMAIN_3D, code, 2, operation);
  return status;
}

bool FiniteVertex(const wy_vertex& vertex) {
  for (float value : vertex.position) {
    if (!std::isfinite(value)) {
      return false;
    }
  }
  for (float value : vertex.normal) {
    if (!std::isfinite(value)) {
      return false;
    }
  }
  for (float value : vertex.uv) {
    if (!std::isfinite(value)) {
      return false;
    }
  }
  return true;
}

}  // namespace

extern "C" {

uint32_t WY_CALL wy3d_version(void) { return WY3D_VERSION_PACKED; }

uint64_t WY_CALL wy3d_capabilities(void) {
  return static_cast<uint64_t>(WY3D_CAPABILITY_MESH | WY3D_CAPABILITY_MATERIAL |
                               WY3D_CAPABILITY_TEXTURE | WY3D_CAPABILITY_INSTANCE |
                               WY3D_CAPABILITY_VIEW3D_COMPONENT | WY3D_CAPABILITY_CAMERA |
                               WY3D_CAPABILITY_RAY_PICK);
}

void WY_CALL wy3d_camera_init(wy_camera* camera) {
  if (camera == nullptr) {
    return;
  }
  std::memset(camera, 0, sizeof(*camera));
  camera->struct_size = sizeof(*camera);
  camera->projection = WY_PROJECTION_PERSPECTIVE;
  camera->position[0] = 0.0f;
  camera->position[1] = 0.0f;
  camera->position[2] = 3.0f;
  camera->target[0] = 0.0f;
  camera->target[1] = 0.0f;
  camera->target[2] = 0.0f;
  camera->up[0] = 0.0f;
  camera->up[1] = 1.0f;
  camera->up[2] = 0.0f;
  camera->fov_y_degrees = 45.0f;
  camera->ortho_height = 2.0f;
  camera->near_z = 0.1f;
  camera->far_z = 100.0f;
}

void WY_CALL wy3d_mesh_desc_init(wy_mesh_desc* desc) {
  if (desc == nullptr) {
    return;
  }
  std::memset(desc, 0, sizeof(*desc));
  desc->struct_size = sizeof(*desc);
}

void WY_CALL wy3d_material_desc_init(wy_material_desc* desc) {
  if (desc == nullptr) {
    return;
  }
  std::memset(desc, 0, sizeof(*desc));
  desc->struct_size = sizeof(*desc);
  desc->model = WY_MATERIAL_UNLIT;
  desc->base_color = wy_color{255, 255, 255, 255};
  desc->base_texture = 0;
  desc->cull_backfaces = 1;
}

void WY_CALL wy3d_instance_desc_init(wy_instance_desc* desc) {
  if (desc == nullptr) {
    return;
  }
  std::memset(desc, 0, sizeof(*desc));
  desc->struct_size = sizeof(*desc);
  desc->transform[0] = 1.0f;
  desc->transform[5] = 1.0f;
  desc->transform[10] = 1.0f;
  desc->transform[15] = 1.0f;
}

void WY_CALL wy3d_view3d_desc_init(wy_view3d_desc* desc) {
  if (desc == nullptr) {
    return;
  }
  constexpr uint32_t kCurrentSize = static_cast<uint32_t>(sizeof(wy_view3d_desc));
  constexpr uint32_t kStyleSize = static_cast<uint32_t>(sizeof(wy_style));
  constexpr uint32_t kOverhead = kCurrentSize - kStyleSize;
  const uint32_t declared = desc->struct_size;
  uint32_t limit = kCurrentSize;
  if (declared == 344u || declared == 360u || declared == 376u || declared == kCurrentSize) {
    limit = declared;
  }
  auto* bytes = reinterpret_cast<uint8_t*>(desc);
  std::memset(bytes, 0, limit);
  std::memcpy(bytes, &limit, sizeof(limit));
  const uint32_t style_size = limit - kOverhead;
  auto* style = reinterpret_cast<wy_style*>(bytes + offsetof(wy_view3d_desc, style));
  wy_style_init_for_size(style, style_size);
  const uint32_t camera_offset =
      static_cast<uint32_t>(offsetof(wy_view3d_desc, style)) + style_size;
  wy_camera camera = {};
  wy3d_camera_init(&camera);
  std::memcpy(bytes + camera_offset, &camera, sizeof(camera));
  const wy_color clear_color = wy_color{0, 0, 0, 0};
  std::memcpy(bytes + limit - 12u, &clear_color, sizeof(clear_color));
  const uint8_t msaa = 4;
  const uint8_t depth = 1;
  const uint8_t continuous = 0;
  const float render_scale = 1.0f;
  std::memcpy(bytes + limit - 8u, &msaa, sizeof(msaa));
  std::memcpy(bytes + limit - 7u, &depth, sizeof(depth));
  std::memcpy(bytes + limit - 6u, &continuous, sizeof(continuous));
  std::memcpy(bytes + limit - 4u, &render_scale, sizeof(render_scale));
}

wy_status WY_CALL wy3d_mesh_create(wy_context* ctx, const wy_mesh_desc* desc, wy_mesh* out) {
  if (out != nullptr) {
    *out = 0;
  }
  if (ctx == nullptr || desc == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "3d.mesh.create");
  if (thread != WY_OK) {
    return thread;
  }
  if (!wenyi::ValidStruct(desc, sizeof(*desc))) {
    return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "mesh descriptor is invalid", 1, "3d.mesh.create");
  }
  if (desc->vertices == nullptr || desc->vertex_count == 0 || desc->indices == nullptr ||
      desc->index_count < 3 || desc->index_count % 3 != 0) {
    return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "mesh vertex or index data is invalid", 2,
                  "3d.mesh.create");
  }
  if (desc->vertex_count > kMaxMeshVertices || desc->index_count > kMaxMeshIndices) {
    return Fail3D(ctx, WY_ERR_LIMIT, "mesh size exceeds the supported limit", 3, "3d.mesh.create");
  }
  for (uint32_t index = 0; index < desc->vertex_count; ++index) {
    if (!FiniteVertex(desc->vertices[index])) {
      return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "mesh vertex contains a non-finite value", 4,
                    "3d.mesh.create");
    }
  }
  for (uint32_t index = 0; index < desc->index_count; ++index) {
    if (desc->indices[index] >= desc->vertex_count) {
      return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "mesh index is out of range", 5,
                    "3d.mesh.create");
    }
  }
  try {
    wenyi::MeshResource mesh;
    mesh.vertices.assign(desc->vertices, desc->vertices + desc->vertex_count);
    mesh.indices.assign(desc->indices, desc->indices + desc->index_count);
    *out = ctx->meshes.Create(std::move(mesh));
    ++ctx->content_generation;
    ctx->dirty = true;
    return WY_OK;
  } catch (...) {
    return Fail3D(ctx, WY_ERR_OUT_OF_MEMORY, "failed to create mesh", 6, "3d.mesh.create");
  }
}

wy_status WY_CALL wy3d_mesh_destroy(wy_context* ctx, wy_mesh mesh) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "3d.mesh.destroy");
  if (thread != WY_OK) {
    return thread;
  }
  if (mesh == 0 || ctx->meshes.Get(mesh) == nullptr) {
    return Fail3D(ctx, WY_ERR_INVALID_HANDLE, "mesh handle is invalid or stale", 7,
                  "3d.mesh.destroy");
  }
  ctx->meshes.Destroy(mesh);
  ++ctx->content_generation;
  ctx->dirty = true;
  return WY_OK;
}

wy_status WY_CALL wy3d_mesh_validate(wy_context* ctx, wy_mesh mesh) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (mesh == 0 || ctx->meshes.Get(mesh) == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return WY_OK;
}

wy_status WY_CALL wy3d_material_create(wy_context* ctx, const wy_material_desc* desc,
                                       wy_material* out) {
  if (out != nullptr) {
    *out = 0;
  }
  if (ctx == nullptr || desc == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "3d.material.create");
  if (thread != WY_OK) {
    return thread;
  }
  if (!wenyi::ValidStruct(desc, sizeof(*desc))) {
    return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "material descriptor is invalid", 11,
                  "3d.material.create");
  }
  if (desc->model < WY_MATERIAL_UNLIT || desc->model > WY_MATERIAL_LAMBERT ||
      desc->cull_backfaces > 1) {
    return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "material model or cull flag is invalid", 12,
                  "3d.material.create");
  }
  if (desc->base_texture != 0 && ctx->textures.Get(desc->base_texture) == nullptr) {
    return Fail3D(ctx, WY_ERR_INVALID_HANDLE, "material base texture is invalid", 13,
                  "3d.material.create");
  }
  try {
    wenyi::MaterialResource material;
    material.model = static_cast<wy_material_model>(desc->model);
    material.base_color = desc->base_color;
    material.base_texture = desc->base_texture;
    material.cull_backfaces = desc->cull_backfaces != 0;
    *out = ctx->materials.Create(std::move(material));
    ++ctx->content_generation;
    ctx->dirty = true;
    return WY_OK;
  } catch (...) {
    return Fail3D(ctx, WY_ERR_OUT_OF_MEMORY, "failed to create material", 14, "3d.material.create");
  }
}

wy_status WY_CALL wy3d_material_destroy(wy_context* ctx, wy_material material) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "3d.material.destroy");
  if (thread != WY_OK) {
    return thread;
  }
  if (material == 0 || ctx->materials.Get(material) == nullptr) {
    return Fail3D(ctx, WY_ERR_INVALID_HANDLE, "material handle is invalid or stale", 15,
                  "3d.material.destroy");
  }
  ctx->materials.Destroy(material);
  ++ctx->content_generation;
  ctx->dirty = true;
  return WY_OK;
}

wy_status WY_CALL wy3d_material_validate(wy_context* ctx, wy_material material) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (material == 0 || ctx->materials.Get(material) == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return WY_OK;
}

wy_status WY_CALL wy3d_instance_create(wy_context* ctx, const wy_instance_desc* desc,
                                       wy_instance* out) {
  if (out != nullptr) {
    *out = 0;
  }
  if (ctx == nullptr || desc == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "3d.instance.create");
  if (thread != WY_OK) {
    return thread;
  }
  if (!wenyi::ValidStruct(desc, sizeof(*desc))) {
    return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "instance descriptor is invalid", 21,
                  "3d.instance.create");
  }
  if (desc->mesh == 0 || ctx->meshes.Get(desc->mesh) == nullptr) {
    return Fail3D(ctx, WY_ERR_INVALID_HANDLE, "instance mesh is invalid or stale", 22,
                  "3d.instance.create");
  }
  if (desc->material == 0 || ctx->materials.Get(desc->material) == nullptr) {
    return Fail3D(ctx, WY_ERR_INVALID_HANDLE, "instance material is invalid or stale", 23,
                  "3d.instance.create");
  }
  if (!wenyi::ValidateTransform(desc->transform)) {
    return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "instance transform is invalid", 24,
                  "3d.instance.create");
  }
  try {
    wenyi::InstanceResource instance;
    instance.mesh = desc->mesh;
    instance.material = desc->material;
    std::memcpy(instance.transform, desc->transform, sizeof(instance.transform));
    *out = ctx->instances.Create(std::move(instance));
    ++ctx->content_generation;
    ctx->dirty = true;
    return WY_OK;
  } catch (...) {
    return Fail3D(ctx, WY_ERR_OUT_OF_MEMORY, "failed to create instance", 25, "3d.instance.create");
  }
}

wy_status WY_CALL wy3d_instance_destroy(wy_context* ctx, wy_instance instance) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "3d.instance.destroy");
  if (thread != WY_OK) {
    return thread;
  }
  if (instance == 0 || ctx->instances.Get(instance) == nullptr) {
    return Fail3D(ctx, WY_ERR_INVALID_HANDLE, "instance handle is invalid or stale", 26,
                  "3d.instance.destroy");
  }
  ctx->instances.Destroy(instance);
  ++ctx->content_generation;
  ctx->dirty = true;
  return WY_OK;
}

wy_status WY_CALL wy3d_instance_validate(wy_context* ctx, wy_instance instance) {
  if (ctx == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (instance == 0 || ctx->instances.Get(instance) == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  return WY_OK;
}

wy_status WY_CALL wy3d_instance_set_transform(wy_context* ctx, wy_instance instance,
                                              const float transform[16]) {
  if (ctx == nullptr || transform == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status thread = wenyi::RequireOwnerThread(ctx, "3d.instance.set_transform");
  if (thread != WY_OK) {
    return thread;
  }
  wenyi::InstanceResource* resource = ctx->instances.Get(instance);
  if (resource == nullptr) {
    return Fail3D(ctx, WY_ERR_INVALID_HANDLE, "instance handle is invalid or stale", 27,
                  "3d.instance.set_transform");
  }
  if (!wenyi::ValidateTransform(transform)) {
    return Fail3D(ctx, WY_ERR_INVALID_ARGUMENT, "instance transform is invalid", 28,
                  "3d.instance.set_transform");
  }
  std::memcpy(resource->transform, transform, sizeof(resource->transform));
  ++ctx->content_generation;
  ctx->dirty = true;
  return WY_OK;
}

wy_status WY_CALL wy3d_instance_get_transform(wy_context* ctx, wy_instance instance,
                                              float out_transform[16]) {
  if (ctx == nullptr || out_transform == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wenyi::InstanceResource* resource = ctx->instances.Get(instance);
  if (resource == nullptr) {
    return WY_ERR_INVALID_HANDLE;
  }
  std::memcpy(out_transform, resource->transform, sizeof(resource->transform));
  return WY_OK;
}

}  // extern "C"
