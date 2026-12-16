// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec2 v_local;
layout(location = 3) in vec2 v_screen_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_texture;

void main() {
  vec4 source = texture(u_texture, v_uv); // premultiplied coverage
  float alpha = source.a * v_color.a;
  o_color = vec4(v_color.rgb * alpha, alpha);
}
