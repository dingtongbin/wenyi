// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <cmath>

namespace wenyi::software {

bool PointInStroke(float x, float y, const StrokeGeometry& geometry, float half) {
  for (const Segment& segment : geometry.segments) {
    if (PointInSegmentRect(x, y, segment, half)) {
      return true;
    }
  }
  for (const Circle& circle : geometry.circles) {
    if (std::hypot(x - circle.x, y - circle.y) <= circle.r) {
      return true;
    }
  }
  for (const Triangle& triangle : geometry.triangles) {
    if (PointInTriangle(x, y, triangle)) {
      return true;
    }
  }
  return false;
}

}  // namespace wenyi::software
