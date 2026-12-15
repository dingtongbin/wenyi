// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <vector>

#include "paint/frame_snapshot.h"

namespace wenyi {

// Exact stroke geometry shared by the software reference and the GPU backend.
// The stroke area is the union of butt-ended segment rectangles, round caps or
// joins (circles), and bevel/miter wedges (triangles).
struct Segment {
  float ax = 0.0f;
  float ay = 0.0f;
  float bx = 0.0f;
  float by = 0.0f;
};

struct Circle {
  float x = 0.0f;
  float y = 0.0f;
  float r = 0.0f;
};

struct Triangle {
  float ax = 0.0f;
  float ay = 0.0f;
  float bx = 0.0f;
  float by = 0.0f;
  float cx = 0.0f;
  float cy = 0.0f;
};

struct StrokeGeometry {
  std::vector<Segment> segments;
  std::vector<Circle> circles;
  std::vector<Triangle> triangles;
};

// Builds the exact stroke area from a flattened polyline. Caps are applied only
// at open contour endpoints; joins honor round/bevel/miter and miter_limit.
StrokeGeometry BuildStrokeGeometry(const PaintPath& path,
                                   const std::vector<Segment>& flatten);

}  // namespace wenyi
