// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

// Rounded-rect batch vertex shader. Each instance carries the four padded-quad
// corners exactly as the CPU vertex builder would have produced them, so one
// uniform push and one instanced draw replace the per-rectangle vertex stream
// upload. Block size is 252 vec4s (28 instances * 9 vec4s = 4032 bytes), which
// stays inside SDL3's 4 KiB dynamic uniform section.
layout(set = 1, binding = 0) uniform RectBatchU {
  vec4 data[252];
} u;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) out vec2 v_local;
layout(location = 3) out vec2 v_screen_uv;
layout(location = 4) out vec2 v_clip_uv;
layout(location = 5) out vec4 v_rect;
layout(location = 6) out vec4 v_radii;

void main() {
  int base = gl_InstanceIndex * 9;
  vec4 ndc01 = u.data[base + 0];
  vec4 ndc23 = u.data[base + 1];
  vec4 quad = u.data[base + 2];
  vec4 clip01 = u.data[base + 3];
  vec4 clip23 = u.data[base + 4];
  vec4 color = u.data[base + 5];
  vec4 rect = u.data[base + 6];
  vec4 radii = u.data[base + 7];
  vec4 meta = u.data[base + 8];

  // Triangle-list order matching the shared vertex stream: A, B, C, A, C, D.
  int vertex = gl_VertexIndex;
  int corner = vertex == 0 ? 0 : vertex == 1 ? 1 : vertex == 2 ? 2 : vertex == 3 ? 0
             : vertex == 4 ? 2 : 3;
  vec2 position = corner == 0 ? ndc01.xy : corner == 1 ? ndc01.zw : corner == 2 ? ndc23.xy
                : ndc23.zw;
  vec2 clip = corner == 0 ? clip01.xy : corner == 1 ? clip01.zw : corner == 2 ? clip23.xy
            : clip23.zw;
  vec2 local = corner == 0 ? quad.xy : corner == 1 ? vec2(quad.z, quad.y)
             : corner == 2 ? quad.zw : vec2(quad.x, quad.w);

  gl_Position = vec4(position, 0.0, 1.0);
  v_uv = meta.xy;
  v_color = color;
  v_local = local;
  v_screen_uv = vec2(0.0);
  v_clip_uv = clip;
  v_rect = rect;
  v_radii = radii;
}
