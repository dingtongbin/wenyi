// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_source;

layout(set = 3, binding = 0) uniform OutputU {
  vec4 meta; // mode: 1 = HDR10/PQ
} u;

vec3 SrgbToLinear(vec3 c) {
  bvec3 cutoff = lessThanEqual(c, vec3(0.04045));
  vec3 low = c / 12.92;
  vec3 high = pow((c + 0.055) / 1.055, vec3(2.4));
  return mix(high, low, vec3(cutoff));
}

vec3 LinearToPq(vec3 c) {
  const float m1 = 2610.0 / 16384.0;
  const float m2 = 2523.0 / 4096.0 * 128.0;
  const float c1 = 3424.0 / 4096.0;
  const float c2 = 2413.0 / 4096.0 * 32.0;
  const float c3 = 2392.0 / 4096.0 * 32.0;
  vec3 p = pow(max(c, vec3(0.0)), vec3(m1));
  return pow((c1 + c2 * p) / (1.0 + c3 * p), vec3(m2));
}

vec3 Bt709ToBt2020(vec3 c) {
  return vec3(dot(c, vec3(0.6274, 0.3293, 0.0433)),
              dot(c, vec3(0.0691, 0.9195, 0.0114)),
              dot(c, vec3(0.0164, 0.0880, 0.8956)));
}

void main() {
  vec4 src = texture(u_source, v_uv);
  vec3 rgb = src.a > 0.0001 ? src.rgb / src.a : vec3(0.0);
  rgb = SrgbToLinear(clamp(rgb, 0.0, 1.0));
  int mode = int(u.meta.x);
  if (mode == 1) {
    // SDR white maps to 203 nits under BT.2408; PQ encodes absolute luminance.
    rgb = Bt709ToBt2020(rgb) * (203.0 / 10000.0);
    o_color = vec4(LinearToPq(rgb), 1.0);
  } else {
    o_color = src;
  }
}
