// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * wenyi 3D resource C ABI tier.
 *
 * This header is a separately versioned public tier in the same permanent
 * additive-only lineage as wenyi.h. It owns the lifecycle of app-shared 3D
 * resources (mesh, material, texture and instance handles declared by
 * wenyi.h) and the View3D resource contract. Application code that composes
 * View3D component type 26 includes wenyi/wenyi.h, wenyi/wenyi_components.h and
 * this header.
 *
 * The tier is standard C99-compatible, has no C++ or GPU types, and exposes
 * no raw GPU command buffer, shader bytecode, IR, QML or asset DSL. Handles
 * are 64-bit generational IDs; stale handles are rejected with
 * WY_ERR_INVALID_HANDLE and are never dereferenced.
 */
#pragma once

#include <stdint.h>

#include "wenyi/wenyi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Separate 3D tier version. The product version remains WY_VERSION_* in
 * wenyi.h; this revision identifies the additive 3D resource/component tier. */
#define WY3D_VERSION_MAJOR 1
#define WY3D_VERSION_MINOR 0
#define WY3D_VERSION_PATCH 0
#define WY3D_VERSION_PACKED                                                                \
  ((uint32_t)(((uint32_t)WY3D_VERSION_MAJOR << 16) | ((uint32_t)WY3D_VERSION_MINOR << 8) | \
              (uint32_t)WY3D_VERSION_PATCH))

/* Capability bits reported by wy3d_capabilities(). */
enum {
  WY3D_CAPABILITY_MESH = 1u << 0,
  WY3D_CAPABILITY_MATERIAL = 1u << 1,
  WY3D_CAPABILITY_TEXTURE = 1u << 2,
  WY3D_CAPABILITY_INSTANCE = 1u << 3,
  WY3D_CAPABILITY_VIEW3D_COMPONENT = 1u << 4,
  WY3D_CAPABILITY_CAMERA = 1u << 5,
  WY3D_CAPABILITY_RAY_PICK = 1u << 6
};

/// Returns the packed 3D tier version (major<<16 | minor<<8 | patch).
WY_API uint32_t WY_CALL wy3d_version(void);
/// Returns the bit mask of 3D capabilities implemented by this library.
WY_API uint64_t WY_CALL wy3d_capabilities(void);

/// Initializes a camera descriptor with perspective defaults:
/// position (0,0,3), target (0,0,0), up (0,1,0), fov 45 degrees,
/// ortho_height 2, near 0.1 and far 100.
WY_API void WY_CALL wy3d_camera_init(wy_camera* camera);
/// Initializes an empty mesh descriptor for the current struct layout.
WY_API void WY_CALL wy3d_mesh_desc_init(wy_mesh_desc* desc);
/// Initializes a material descriptor with unlit white material and back-face
/// culling enabled.
WY_API void WY_CALL wy3d_material_desc_init(wy_material_desc* desc);
/// Initializes an instance descriptor with an identity column-major transform.
WY_API void WY_CALL wy3d_instance_desc_init(wy_instance_desc* desc);
/// Initializes a View3D descriptor with its default camera, transparent clear
/// color, 4x MSAA, depth enabled, continuous off and render scale 1.
WY_API void WY_CALL wy3d_view3d_desc_init(wy_view3d_desc* desc);

/// Copies vertices/indices into app-shared storage and returns a live mesh
/// handle. The descriptor must be structurally valid, finite, non-empty and
/// index every vertex in range. Returns WY_ERR_INVALID_ARGUMENT for malformed
/// input, WY_ERR_OUT_OF_MEMORY on allocation failure and sets *out to 0 on
/// failure.
WY_API wy_status WY_CALL wy3d_mesh_create(wy_context* ctx, const wy_mesh_desc* desc, wy_mesh* out);
/// Destroys a live mesh handle. Stale or invalid handles return
/// WY_ERR_INVALID_HANDLE; instances that referenced the mesh are skipped by
/// rendering and picking until they are replaced.
WY_API wy_status WY_CALL wy3d_mesh_destroy(wy_context* ctx, wy_mesh mesh);
/// Returns WY_OK when the mesh handle is live in this context, otherwise
/// WY_ERR_INVALID_HANDLE. A null context returns WY_ERR_INVALID_ARGUMENT.
WY_API wy_status WY_CALL wy3d_mesh_validate(wy_context* ctx, wy_mesh mesh);

/// Creates an app-shared material handle. The model must be a valid
/// wy_material_model, cull_backfaces must be 0 or 1, and a non-zero
/// base_texture must be a live texture handle.
WY_API wy_status WY_CALL wy3d_material_create(wy_context* ctx, const wy_material_desc* desc,
                                              wy_material* out);
/// Destroys a live material handle. Stale or invalid handles return
/// WY_ERR_INVALID_HANDLE.
WY_API wy_status WY_CALL wy3d_material_destroy(wy_context* ctx, wy_material material);
/// Returns WY_OK when the material handle is live in this context, otherwise
/// WY_ERR_INVALID_HANDLE. A null context returns WY_ERR_INVALID_ARGUMENT.
WY_API wy_status WY_CALL wy3d_material_validate(wy_context* ctx, wy_material material);

/// Creates an app-shared instance handle binding a live mesh and material with
/// a finite 16-float column-major transform. Missing or stale mesh/material
/// handles return WY_ERR_INVALID_HANDLE; non-finite transforms return
/// WY_ERR_INVALID_ARGUMENT.
WY_API wy_status WY_CALL wy3d_instance_create(wy_context* ctx, const wy_instance_desc* desc,
                                              wy_instance* out);
/// Destroys a live instance handle. Stale or invalid handles return
/// WY_ERR_INVALID_HANDLE.
WY_API wy_status WY_CALL wy3d_instance_destroy(wy_context* ctx, wy_instance instance);
/// Returns WY_OK when the instance handle is live in this context, otherwise
/// WY_ERR_INVALID_HANDLE. A null context returns WY_ERR_INVALID_ARGUMENT.
WY_API wy_status WY_CALL wy3d_instance_validate(wy_context* ctx, wy_instance instance);
/// Replaces the column-major transform of a live instance. Non-finite
/// transforms return WY_ERR_INVALID_ARGUMENT; stale handles return
/// WY_ERR_INVALID_HANDLE.
WY_API wy_status WY_CALL wy3d_instance_set_transform(wy_context* ctx, wy_instance instance,
                                                     const float transform[16]);
/// Copies the column-major transform of a live instance to out_transform.
WY_API wy_status WY_CALL wy3d_instance_get_transform(wy_context* ctx, wy_instance instance,
                                                     float out_transform[16]);

static inline void wy3d_view3d_desc_init_for_size(wy_view3d_desc* desc, uint32_t bytes) {
  if (desc == NULL || bytes < 344u) {
    return;
  }
  if (bytes > (uint32_t)sizeof(wy_view3d_desc)) {
    bytes = (uint32_t)sizeof(wy_view3d_desc);
  }
  memset(desc, 0, bytes);
  desc->struct_size = bytes;
  const uint32_t style_bytes =
      bytes - ((uint32_t)sizeof(wy_view3d_desc) - (uint32_t)sizeof(wy_style));
  wy_style* style = (wy_style*)(void*)((uint8_t*)desc + offsetof(wy_view3d_desc, style));
  wy_style_init_for_size(style, style_bytes);
  wy_camera camera;
  memset(&camera, 0, sizeof(camera));
  wy3d_camera_init(&camera);
  const uint32_t camera_offset = (uint32_t)offsetof(wy_view3d_desc, style) + style_bytes;
  memcpy((uint8_t*)desc + camera_offset, &camera, sizeof(camera));
  const wy_color clear_color = {0, 0, 0, 0};
  memcpy((uint8_t*)desc + bytes - 12u, &clear_color, sizeof(clear_color));
  const uint8_t msaa = 4;
  const uint8_t depth = 1;
  const uint8_t continuous = 0;
  const float render_scale = 1.0f;
  memcpy((uint8_t*)desc + bytes - 8u, &msaa, sizeof(msaa));
  memcpy((uint8_t*)desc + bytes - 7u, &depth, sizeof(depth));
  memcpy((uint8_t*)desc + bytes - 6u, &continuous, sizeof(continuous));
  memcpy((uint8_t*)desc + bytes - 4u, &render_scale, sizeof(render_scale));
}

static inline uint32_t wy3d_view3d_desc_effective_size(wy_view3d_desc* desc, size_t known) {
  if (desc == NULL) {
    return (uint32_t)sizeof(wy_view3d_desc);
  }
  if (known != (size_t)-1 && known != 0) {
    if (known == (size_t)sizeof(wy_view3d_desc) || known >= (size_t)sizeof(wy_view3d_desc) + 32u) {
      const uint32_t declared = desc->struct_size;
      if (declared == 344u || declared == 360u || declared == 376u ||
          declared == (uint32_t)sizeof(wy_view3d_desc)) {
        return declared;
      }
      return (uint32_t)sizeof(wy_view3d_desc);
    }
    return 376u;
  }
  const uint32_t declared = desc->struct_size;
  if (declared == 344u || declared == 360u || declared == 376u ||
      declared == (uint32_t)sizeof(wy_view3d_desc)) {
    return declared;
  }
#if defined(_MSC_VER) && !defined(__clang__)
  return (uint32_t)sizeof(wy_view3d_desc);
#else
  return 376u;
#endif
}

#define wy3d_view3d_desc_init(desc) \
  wy3d_view3d_desc_init_for_size(   \
      (desc), wy3d_view3d_desc_effective_size(desc, WY_WENYI_OBJECT_SIZE_SIZE(desc)))

#ifdef __cplusplus
} /* extern "C" */
#endif
