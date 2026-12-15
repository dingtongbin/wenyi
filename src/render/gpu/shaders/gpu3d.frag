// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec4 v_base;
layout(location = 3) flat in uint v_id;
layout(location = 4) in vec3 v_light;

layout(location = 0) out vec4 o_color;
layout(location = 1) out uvec4 o_id;

layout(set = 2, binding = 0) uniform sampler2D u_texture;
layout(set = 2, binding = 1) uniform sampler2D u_padding1;
layout(set = 2, binding = 2) uniform sampler2D u_padding2;
layout(set = 2, binding = 3) uniform sampler2D u_padding3;

layout(set = 3, binding = 0) uniform View3DFragU {
  vec4 meta; // x = lambert model, y = base texture present
} fu;

void main() {
  vec4 color = v_base;
  if (fu.meta.y > 0.5) {
    color *= texture(u_texture, v_uv);
  }
  if (fu.meta.x > 0.5) {
    vec3 normal = normalize(v_normal);
    float diffuse = max(0.0, dot(normal, normalize(v_light)));
    color.rgb *= 0.22 + 0.78 * diffuse;
  }
  color.a = 1.0;
  o_color = color;
  o_id = uvec4(v_id, 0u, 0u, 1u);
}
