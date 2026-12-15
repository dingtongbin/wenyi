// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec4 v_base;
layout(location = 3) flat out uint v_id;
layout(location = 4) out vec3 v_light;

// SDL3 requires vertex-stage uniform buffers in set 1 (space1 for DXIL).
layout(set = 1, binding = 0) uniform View3DVertU {
  mat4 mvp;        // projection * view * model, column major
  mat4 model;      // model transform, column major
  vec4 base_color; // straight RGBA material color
  vec4 light;      // xyz = normalized lambert light direction
  uvec4 info;      // x = 1-based instance id
} u;

void main() {
  gl_Position = u.mvp * vec4(a_position, 1.0);
  v_uv = a_uv;
  v_normal = mat3(u.model) * a_normal;
  v_base = u.base_color;
  v_id = u.info.x;
  v_light = u.light.xyz;
}
