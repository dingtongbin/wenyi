// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;      // meta: opacity, antialias
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec2 v_local;
layout(location = 3) in vec2 v_screen_uv;
layout(location = 4) in vec2 v_clip_uv;
layout(location = 5) in vec4 v_rect;    // x, y, width, height in local space
layout(location = 6) in vec4 v_radii;   // top-left, top-right, bottom-right, bottom-left
layout(location = 0) out vec4 o_color;

float RoundedRectDistance(vec2 p) {
  vec2 center = v_rect.xy + v_rect.zw * 0.5;
  vec2 half_size = v_rect.zw * 0.5;
  vec2 q = p - center;
  float r = v_radii.x;
  if (q.x >= 0.0 && q.y < 0.0) {
    r = v_radii.y;
  } else if (q.x >= 0.0 && q.y >= 0.0) {
    r = v_radii.z;
  } else if (q.x < 0.0 && q.y >= 0.0) {
    r = v_radii.w;
  }
  r = clamp(r, 0.0, min(half_size.x, half_size.y));
  vec2 distance_to_corner = abs(q) - half_size + vec2(r);
  return length(max(distance_to_corner, vec2(0.0))) +
         min(max(distance_to_corner.x, distance_to_corner.y), 0.0) - r;
}

void main() {
  // Unclipped rect variant: no clip mask sampler binding is needed, so the
  // pipeline declares zero fragment samplers and the executor binds none.
  float distance = RoundedRectDistance(v_local);
  float coverage = 0.0;
  if (v_uv.y > 0.5) {
    float width = max(fwidth(distance), 0.0001);
    coverage = clamp(0.5 - distance / width, 0.0, 1.0);
  } else {
    coverage = distance <= 0.0 ? 1.0 : 0.0;
  }
  if (coverage <= 0.0) {
    discard;
  }
  float alpha = v_color.a * coverage * v_uv.x;
  o_color = vec4(v_color.rgb * alpha, alpha);
}
