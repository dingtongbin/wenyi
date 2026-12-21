// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/component_runtime.h"
#include "core/internal.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_3d.h"
#include "wenyi/wenyi_components.h"

namespace wenyi::view3d {

struct View3DState {
  wy_context* ctx = nullptr;
  wy_node host = 0;
  wy_node view_node = 0;
  wy_view3d_desc desc = {};
  bool picking = true;
  std::vector<wy_instance> instances;
};

// Default camera, clear color, MSAA, depth, continuous and render-scale state
// matching wy3d_view3d_desc_init and the component registry defaults.
void InitDefaults(View3DState& state);

// Removes attached instance handles whose instance resource no longer exists.
void PruneDeadInstances(wy_context* ctx, View3DState& state);

// Viewport rectangle in scene layout coordinates. Uses the internal View3D
// child layout, falling back to the host content box before layout.
bool ViewportRect(wy_context* ctx, const View3DState& state, wy_rect* out);

// Synchronizes the internal WY_NODE_VIEW3D child node (camera, clear color,
// MSAA, depth, render scale, continuous and live instance list) and marks
// paint dirty. Also refreshes the generated accessibility description.
void SyncVisual(wy_context* ctx, View3DState& state);

// Updates the host node's default accessibility name/description.
void UpdateA11y(wy_context* ctx, View3DState& state);

// CPU triangle pick in viewport-local logical coordinates. Respects material
// backface culling and returns the nearest hit along the camera ray.
bool Pick(wy_context* ctx, const View3DState& state, float x, float y,
          wy_component_view3d_pick* out);

// Implemented View3D capability mask advertised through WY_QUERY_3D_CAPS.
uint64_t Capabilities();

// Marks the component and internal view node paint dirty and requests a frame.
void RequestRepaint(wy_context* ctx, View3DState& state);

}  // namespace wenyi::view3d
