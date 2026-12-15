// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 a_position;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;
layout(location = 3) in vec2 a_local;
layout(location = 4) in vec2 a_screen_uv;
layout(location = 5) in vec2 a_clip_uv;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) out vec2 v_local;
layout(location = 3) out vec2 v_screen_uv;
layout(location = 4) out vec2 v_clip_uv;

void main() {
  gl_Position = vec4(a_position, 0.0, 1.0);
  v_uv = a_uv;
  v_color = a_color;
  v_local = a_local;
  v_screen_uv = a_screen_uv;
  v_clip_uv = a_clip_uv;
}
