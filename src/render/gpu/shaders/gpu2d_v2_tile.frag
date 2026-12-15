// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec2 v_local;
layout(location = 3) in vec2 v_screen_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_source;

// rect = content origin and size in source device pixels.
// meta = source/destination scale x/y, replicate border in pixels, unused.
// The source coordinate is derived from gl_FragCoord, so every tile of one
// frame shares the same global frame-pixel mapping; only the tile content
// origin and its one-pixel replicate border differ. The common vertex
// attributes are consumed with neutral values so the D3D12 input signature
// stays compatible with the shared 2D vertex layout.
layout(set = 3, binding = 0) uniform TileU {
  vec4 rect;
  vec4 meta;
} u;

void main() {
  vec2 frame = gl_FragCoord.xy * u.meta.xy;
  vec2 local = frame - u.rect.xy;
  vec2 size = u.rect.zw + vec2(2.0, 2.0) * u.meta.z;
  vec2 uv = (local + vec2(u.meta.z, u.meta.z)) / size;
  vec4 texel = texture(u_source, uv);
  // v_color is white and v_local/v_screen_uv are unused for present composition;
  // reading them keeps the shared vertex interface intact on D3D12.
  float neutral = v_color.a + v_local.x * 0.0 + v_screen_uv.x * 0.0 + v_uv.x * 0.0;
  o_color = texel * v_color * (neutral > 0.0 ? 1.0 : 0.0);
}
