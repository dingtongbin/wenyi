// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec2 v_local;
layout(location = 3) in vec2 v_screen_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_texture;
layout(set = 2, binding = 1) uniform sampler2D u_gradient;
layout(set = 2, binding = 2) uniform sampler2D u_clip;
layout(set = 2, binding = 3) uniform sampler2D u_dst;

layout(set = 3, binding = 0) uniform BlurU {
  vec4 meta; // direction.xy, radius, unused
} u;

void main() {
  vec2 texel = 1.0 / vec2(textureSize(u_texture, 0));
  int radius = int(clamp(ceil(u.meta.z), 1.0, 64.0));
  vec4 sum = vec4(0.0);
  float count = 0.0;
  for (int i = -radius; i <= radius; ++i) {
    sum += texture(u_texture, v_uv + u.meta.xy * texel * float(i));
    count += 1.0;
  }
  o_color = sum / max(count, 1.0);
}
