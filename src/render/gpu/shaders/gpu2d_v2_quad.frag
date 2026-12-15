// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec2 v_local;
layout(location = 3) in vec2 v_screen_uv;
layout(location = 4) in vec2 v_clip_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_texture;
layout(set = 2, binding = 1) uniform sampler2D u_gradient;
layout(set = 2, binding = 2) uniform sampler2D u_clip;
layout(set = 2, binding = 3) uniform sampler2D u_dst;

layout(set = 3, binding = 0) uniform QuadU {
  vec4 meta; // opacity, unused, unused, unused
} u;

// A bounded clip mask only owns clip ∩ damage. Coordinates outside its content
// rectangle are fully clipped; the clamp-to-edge sampler must not bleed the
// mask edge into them.
float SampleClip(vec2 uv) {
  if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) {
    return 0.0;
  }
  return texture(u_clip, uv).r;
}

void main() {
  vec4 texel = texture(u_texture, v_uv);
  float clip = SampleClip(v_clip_uv);
  float alpha = texel.a * v_color.a * u.meta.x * clip;
  o_color = vec4(texel.rgb * v_color.rgb * alpha, alpha);
}
