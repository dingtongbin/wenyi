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

layout(set = 3, binding = 0) uniform CompositeU {
  vec4 meta; // mode, opacity, offset_x, offset_y
} u;

float BlendChannel(float dst, float src, int mode) {
  if (mode == 1) {
    return clamp(dst + src, 0.0, 1.0);
  }
  if (mode == 2) {
    return dst * src;
  }
  if (mode == 3) {
    return 1.0 - (1.0 - dst) * (1.0 - src);
  }
  if (mode == 4) {
    return dst < 0.5 ? 2.0 * dst * src : 1.0 - 2.0 * (1.0 - dst) * (1.0 - src);
  }
  return src;
}

void main() {
  // The vertex UV already includes the layer placement offset and covers only
  // the bounded source rectangle; screen UV addresses the destination snapshot.
  vec2 source_uv = v_uv;
  vec4 src = vec4(0.0);
  if (source_uv.x >= 0.0 && source_uv.x <= 1.0 &&
      source_uv.y >= 0.0 && source_uv.y <= 1.0) {
    src = texture(u_texture, source_uv);
  }
  vec4 dst = texture(u_dst, v_screen_uv);
  float src_a = src.a * u.meta.y;
  float dst_a = dst.a;
  float out_a = src_a + dst_a * (1.0 - src_a);
  if (out_a <= 0.000001) {
    o_color = vec4(0.0);
    return;
  }
  vec3 src_rgb = src.a > 0.000001 ? src.rgb / src.a : vec3(0.0);
  vec3 dst_rgb = dst.a > 0.000001 ? dst.rgb / dst.a : vec3(0.0);
  int mode = int(u.meta.x);
  vec3 blended = vec3(
      BlendChannel(dst_rgb.r, src_rgb.r, mode),
      BlendChannel(dst_rgb.g, src_rgb.g, mode),
      BlendChannel(dst_rgb.b, src_rgb.b, mode));
  vec3 out_rgb = ((1.0 - dst_a) * src_rgb * src_a + dst_a * blended * src_a +
                  dst_rgb * dst_a * (1.0 - src_a)) / out_a;
  o_color = vec4(out_rgb * out_a, out_a);
}
