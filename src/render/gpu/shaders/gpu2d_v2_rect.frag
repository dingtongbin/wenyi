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

layout(set = 3, binding = 0) uniform RectU {
  vec4 rect;  // x, y, width, height in local space
  vec4 radii; // top-left, top-right, bottom-right, bottom-left
  vec4 meta;  // opacity, antialias, unused, unused
} u;

float RoundedRectDistance(vec2 p) {
  vec2 center = u.rect.xy + u.rect.zw * 0.5;
  vec2 half_size = u.rect.zw * 0.5;
  vec2 q = p - center;
  float r = u.radii.x;
  if (q.x >= 0.0 && q.y < 0.0) {
    r = u.radii.y;
  } else if (q.x >= 0.0 && q.y >= 0.0) {
    r = u.radii.z;
  } else if (q.x < 0.0 && q.y >= 0.0) {
    r = u.radii.w;
  }
  r = clamp(r, 0.0, min(half_size.x, half_size.y));
  vec2 distance_to_corner = abs(q) - half_size + vec2(r);
  return length(max(distance_to_corner, vec2(0.0))) +
         min(max(distance_to_corner.x, distance_to_corner.y), 0.0) - r;
}

// Coordinates outside a bounded clip target's content rectangle are clipped;
// clamp-to-edge sampling must not leak the mask edge.
float SampleClip(vec2 uv) {
  if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) {
    return 0.0;
  }
  return texture(u_clip, uv).r;
}

void main() {
  float distance = RoundedRectDistance(v_local);
  float coverage = 0.0;
  if (u.meta.y > 0.5) {
    float width = max(fwidth(distance), 0.0001);
    coverage = clamp(0.5 - distance / width, 0.0, 1.0);
  } else {
    coverage = distance <= 0.0 ? 1.0 : 0.0;
  }
  if (coverage <= 0.0) {
    discard;
  }
  float clip = SampleClip(v_clip_uv);
  float alpha = v_color.a * coverage * u.meta.x * clip;
  o_color = vec4(v_color.rgb * alpha, alpha);
}
