// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * wenyi render backend C ABI.
 *
 * This adapter header is separate from the app ABI in wenyi/wenyi.h but shares
 * the unified wenyi version. Only render backend implementations include this
 * header; applications and language bindings use wenyi/wenyi.h.
 *
 * It makes present mode and frames-in-flight explicit surface requests and adds
 * an optional present-mode capability query. It defines two explicit frame
 * tiers:
 * - software: a host-owned RGBA8 target written by render_software.
 * - accelerated: an immutable command stream plus resource accessors. The
 *   backend encodes and presents the frame to a native surface in present.
 *
 * An accelerated backend never receives a software pixel target, and a
 * software backend never receives a native surface. Adapter callbacks use
 * opaque handles, struct_size, and abi_version. No C++, STL, exception, OS, or
 * GPU type crosses this boundary.
 */
#pragma once

#include <stdint.h>

#include "wenyi/wenyi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* wy_render_backend_adapter.abi_version and wy_backend_frame.abi_version must
 * equal WY_VERSION_PACKED from wenyi.h. */

/* Tier flags stored in wy_render_backend_adapter.capabilities. They occupy the
 * high bits so the remaining bits can carry wy_render_capability features. */
#define WY_BACKEND_CAPABILITY_SOFTWARE 0x40000000u
#define WY_BACKEND_CAPABILITY_ACCELERATED 0x80000000u
#define WY_BACKEND_CAPABILITY_TIER_MASK 0xc0000000u

typedef enum wy_backend_frame_kind {
  WY_BACKEND_FRAME_SOFTWARE = 0,
  WY_BACKEND_FRAME_ACCELERATED = 1
} wy_backend_frame_kind;

/* Display-list command kinds. Values are stable for the render backend ABI. */
typedef enum wy_backend_command_kind {
  WY_BACKEND_COMMAND_RECT = 0,
  WY_BACKEND_COMMAND_PATH = 1,
  WY_BACKEND_COMMAND_IMAGE = 2,
  WY_BACKEND_COMMAND_TEXT = 3,
  WY_BACKEND_COMMAND_PUSH_CLIP_RECT = 4,
  WY_BACKEND_COMMAND_PUSH_CLIP_PATH = 5,
  WY_BACKEND_COMMAND_POP_CLIP = 6,
  WY_BACKEND_COMMAND_PUSH_LAYER = 7,
  WY_BACKEND_COMMAND_POP_LAYER = 8,
  WY_BACKEND_COMMAND_VIEW3D = 9
} wy_backend_command_kind;

typedef enum wy_backend_path_verb_kind {
  WY_BACKEND_PATH_MOVE_TO = 0,
  WY_BACKEND_PATH_LINE_TO = 1,
  WY_BACKEND_PATH_QUAD_TO = 2,
  WY_BACKEND_PATH_CUBIC_TO = 3,
  WY_BACKEND_PATH_CLOSE = 4,
  WY_BACKEND_PATH_RECT = 5,
  WY_BACKEND_PATH_CIRCLE = 6,
  WY_BACKEND_PATH_ELLIPSE = 7
} wy_backend_path_verb_kind;

typedef enum wy_backend_path_shape {
  WY_BACKEND_PATH_SHAPE_NONE = 0,
  WY_BACKEND_PATH_SHAPE_ROUNDED_RECT = 1,
  WY_BACKEND_PATH_SHAPE_CIRCLE = 2
} wy_backend_path_shape;

/* Paint state attached to a draw command. `transform` is a column-major 2D
 * affine matrix: x' = m[0]*x + m[2]*y + m[4]. */
typedef struct wy_backend_paint_state {
  float transform[6];
  float opacity;
  int32_t blend; /* wy_blend_mode */
  uint8_t antialias;
  uint8_t reserved[3];
  float blur;
  wy_color shadow_color;
  float shadow_offset_x;
  float shadow_offset_y;
  float shadow_blur;
  wy_color shadow_ambient_color;
  float shadow_ambient_offset_x;
  float shadow_ambient_offset_y;
  float shadow_ambient_blur;
} wy_backend_paint_state;

/* Gradient payload. `stops` is valid only during the callback that owns the
 * frame; a backend must copy anything it retains. */
typedef struct wy_backend_gradient {
  int32_t type;   /* wy_gradient_type */
  int32_t spread; /* wy_gradient_spread */
  wy_point start;
  wy_point end;
  float radius;
  float angle;
  const wy_gradient_stop* stops;
  uint32_t stop_count;
} wy_backend_gradient;

/* One path verb. `values` holds two coordinates per point in the order used by
 * the public Canvas path commands. */
typedef struct wy_backend_path_verb {
  int32_t kind; /* wy_backend_path_verb_kind */
  int32_t reserved;
  float values[6];
  wy_rect rect;
  float radius;
  float radius_y;
} wy_backend_path_verb;

typedef struct wy_backend_rect {
  wy_rect rect;
  wy_color color;
  float radius[4];
  wy_backend_paint_state state;
} wy_backend_rect;

/* Path fill or stroke. `verbs` and `dash` are frame-scoped spans. */
typedef struct wy_backend_path {
  wy_color color;
  int32_t fill_rule; /* wy_fill_rule */
  int32_t stroke;
  float stroke_width;
  int32_t cap;  /* wy_stroke_cap */
  int32_t join; /* wy_stroke_join */
  float miter_limit;
  const float* dash;
  uint32_t dash_count;
  float dash_offset;
  int32_t shape; /* wy_backend_path_shape */
  wy_rect shape_rect;
  float shape_radius[4];
  float shape_transform[6];
  int32_t use_gradient;
  int32_t reserved;
  wy_backend_gradient gradient;
  const wy_backend_path_verb* verbs;
  uint32_t verb_count;
  uint32_t reserved2;
  wy_backend_paint_state state;
} wy_backend_path;

typedef struct wy_backend_image {
  wy_texture texture;
  wy_rect dst;
  wy_rect src;
  wy_color tint;
  int32_t filter; /* wy_image_filter */
  int32_t reserved;
  wy_backend_paint_state state;
} wy_backend_image;

/* UTF-8 text and its layout request. The backend resolves `style.font` through
 * wy_backend_resources.font; handle 0 is the embedded default face. Pointers
 * inside `style` are frame-scoped. */
typedef struct wy_backend_text {
  const char* text;
  uint32_t text_len;
  uint32_t reserved;
  wy_text_style style;
  wy_point position;
  float box_width;
  float wrap_width;
  wy_backend_paint_state state;
} wy_backend_text;

typedef struct wy_backend_clip {
  int32_t rect;
  int32_t fill_rule; /* wy_fill_rule */
  wy_rect rect_value;
  const wy_backend_path_verb* verbs;
  uint32_t verb_count;
  uint32_t reserved;
  float transform[6];
} wy_backend_clip;

typedef struct wy_backend_layer {
  float opacity;
  int32_t blend; /* wy_blend_mode */
  float blur;
  wy_color shadow_color;
  float shadow_offset_x;
  float shadow_offset_y;
  float shadow_blur;
  wy_color shadow_ambient_color;
  float shadow_ambient_offset_x;
  float shadow_ambient_offset_y;
  float shadow_ambient_blur;
} wy_backend_layer;

typedef struct wy_backend_instance {
  wy_mesh mesh;
  wy_material material;
  float transform[16];
} wy_backend_instance;

typedef struct wy_backend_view3d {
  wy_rect rect;
  wy_camera camera;
  wy_color clear_color;
  const wy_backend_instance* instances;
  uint32_t instance_count;
  uint32_t reserved;
  wy_backend_paint_state state;
  uint8_t msaa;
  uint8_t depth;
  uint8_t reserved2[2];
  float render_scale;
} wy_backend_view3d;

/* One immutable display-list command. Only the payload selected by `kind` is
 * valid; all pointers and spans are frame-scoped and must not be retained. */
typedef struct wy_backend_command {
  int32_t kind; /* wy_backend_command_kind */
  int32_t reserved;
  wy_backend_rect rect;
  wy_backend_path path;
  wy_backend_image image;
  wy_backend_text text;
  wy_backend_clip clip;
  wy_backend_layer layer;
  wy_backend_view3d view3d;
} wy_backend_command;

/* Resource accessors available during render_software/present. Pointers are
 * valid only for the duration of that callback. */
typedef struct wy_backend_texture_info {
  uint32_t struct_size;
  const void* pixels; /* RGBA8 rows */
  uint32_t width;
  uint32_t height;
  uint32_t stride;
  int32_t format; /* wy_texture_format */
} wy_backend_texture_info;

typedef struct wy_backend_font_info {
  uint32_t struct_size;
  const void* data; /* TTF/OTF bytes */
  uint64_t size;
} wy_backend_font_info;

typedef struct wy_backend_mesh_info {
  uint32_t struct_size;
  const wy_vertex* vertices;
  uint32_t vertex_count;
  uint32_t reserved;
  const uint32_t* indices;
  uint32_t index_count;
} wy_backend_mesh_info;

typedef struct wy_backend_material_info {
  uint32_t struct_size;
  int32_t model; /* wy_material_model */
  wy_color base_color;
  wy_texture base_texture;
  uint8_t cull_backfaces;
} wy_backend_material_info;

typedef int (*wy_backend_texture_data_fn)(void* user, wy_texture texture,
                                          wy_backend_texture_info* out);
typedef int (*wy_backend_font_data_fn)(void* user, wy_font font, wy_backend_font_info* out);
typedef int (*wy_backend_mesh_data_fn)(void* user, wy_mesh mesh, wy_backend_mesh_info* out);
typedef int (*wy_backend_material_data_fn)(void* user, wy_material material,
                                           wy_backend_material_info* out);

/* Frame-scoped resource provider. A callback returns 0 on success and nonzero
 * when the handle is unknown. `user` is opaque to the backend. */
typedef struct wy_backend_resources {
  uint32_t struct_size;
  uint32_t reserved;
  void* user;
  wy_backend_texture_data_fn texture;
  wy_backend_font_data_fn font;
  wy_backend_mesh_data_fn mesh;
  wy_backend_material_data_fn material;
} wy_backend_resources;

/* Configuration handed to a registered C render backend. `gpu_driver` may be
 * null. `allow_software_fallback` is always 0 for C backends: fallback is a
 * core policy decision, not a backend-owned fallback. */
typedef struct wy_backend_config {
  uint32_t struct_size;
  wy_renderer renderer;
  const char* gpu_driver;
  uint8_t allow_software_fallback;
} wy_backend_config;

/* Immutable frame handed to a C render backend.
 *
 * SOFTWARE tier: `pixels` is host-owned RGBA8, valid only during
 * render_software; `stride` is the row pitch. Commands and resources are null.
 *
 * ACCELERATED tier: `pixels` is null; `commands`/`command_count` and
 * `resources` describe the immutable display list. The backend may build GPU
 * work only from this public contract.
 *
 * `struct_size`, `abi_version`, and `kind` are mandatory. Offsets and command
 * payloads are frozen with the wenyi version. */
typedef struct wy_backend_frame {
  uint32_t struct_size;
  uint32_t abi_version;
  int32_t kind; /* wy_backend_frame_kind */
  int32_t reserved;
  wy_frame_id frame_id;
  int32_t width;
  int32_t height;
  float content_offset_x;
  float content_offset_y;
  wy_color clear_color;
  uint32_t stride;
  void* pixels;
  const wy_backend_command* commands;
  uint32_t command_count;
  uint32_t reserved2;
  const wy_backend_resources* resources;
} wy_backend_frame;

/* Presentation target supplied to an accelerated backend. `native_window` and
 * `native_display` are opaque platform handles owned by the embedder; a
 * backend must not dereference them as a framework-owned object. */
typedef struct wy_backend_surface {
  uint32_t struct_size;
  void* native_window;
  void* native_display;
  int32_t width;
  int32_t height;
  float scale;
  /* Resolved wy_present_mode. DEFAULT is resolved before attach; an explicit
   * unsupported mode is rejected with WY_ERR_UNSUPPORTED and never silently
   * replaced. */
  int32_t present_mode;
  /* Bounded submitted-frame budget for this surface (1..3). */
  uint32_t max_frames_in_flight;
} wy_backend_surface;

/* Optional capability query called before attach_surface. Returns nonzero when
 * the backend can present `present_mode` to `native_window`. A backend that
 * leaves this NULL supports DEFAULT and VSYNC only; MAILBOX/IMMEDIATE then fail
 * with WY_ERR_UNSUPPORTED instead of falling back. */
typedef int (*wy_backend_present_mode_supported_fn)(void* handle, void* native_window,
                                                    int32_t present_mode);

/* Callback signatures for the render backend ABI.
 *
 * render_software writes a complete RGBA8 frame into frame->pixels. It must not
 * invoke display-list callbacks and must not present.
 *
 * attach_surface/detach_surface own the accelerated swapchain lifetime.
 * present consumes the accelerated frame and presents it to the native surface.
 * All int callbacks return 0 on success and nonzero on failure. */
typedef void* (*wy_backend_create_fn)(const wy_backend_config* config);
typedef void (*wy_backend_destroy_fn)(void* handle);
typedef int (*wy_backend_render_software_fn)(void* handle, const wy_backend_frame* frame);
typedef int (*wy_backend_attach_surface_fn)(void* handle, const wy_backend_surface* surface);
typedef void (*wy_backend_detach_surface_fn)(void* handle, void* native_window);
typedef int (*wy_backend_present_fn)(void* handle, const wy_backend_frame* frame,
                                     const wy_backend_surface* surface);

/* Render backend ABI. struct_size/abi_version are mandatory; abi_version must
 * equal WY_VERSION_PACKED from wenyi.h.
 *
 * A SOFTWARE-tier adapter requires render_software. An ACCELERATED-tier adapter
 * requires attach_surface, detach_surface, and present; it never receives a
 * software pixel target. An adapter may declare both tiers, in which case core
 * uses render_software only for explicit diagnostic capture and present for
 * normal presentation. */
typedef struct wy_render_backend_adapter {
  uint32_t struct_size;
  uint32_t abi_version;
  const char* id;
  uint32_t capabilities;
  wy_backend_create_fn create;
  wy_backend_destroy_fn destroy;
  wy_backend_render_software_fn render_software;
  wy_backend_attach_surface_fn attach_surface;
  wy_backend_detach_surface_fn detach_surface;
  wy_backend_present_fn present;
  wy_backend_present_mode_supported_fn present_mode_supported;
} wy_render_backend_adapter;

/// Registers a process-wide C render backend before context creation. The
/// struct is copied; `id` is copied and may be freed after this call.
WY_API wy_status wy_register_render_backend_adapter(const wy_render_backend_adapter* adapter);

#ifdef __cplusplus
} /* extern "C" */
#endif
