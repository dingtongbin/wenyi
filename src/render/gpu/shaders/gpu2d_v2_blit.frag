// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_source;

void main() {
  // A 1:1 SDR present samples the retained frame target at matching texel
  // centers with nearest filtering. The shader has no uniform buffer so the
  // present draw needs no per-frame descriptor-offset rebind.
  o_color = texture(u_source, v_uv);
}
