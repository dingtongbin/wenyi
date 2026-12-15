// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstdio>
#include <vector>

#include "render/software/software_internal.h"

namespace {

bool Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "stroke join check failed: %s\n", label);
  }
  return condition;
}

wenyi::PaintPath MakePath(int32_t join, float miter_limit) {
  wenyi::PaintPath path;
  path.stroke = true;
  path.stroke_width = 10.0f;
  path.cap = WY_CAP_BUTT;
  path.join = join;
  path.miter_limit = miter_limit;
  return path;
}

std::vector<wenyi::Segment> MakeFlatten() {
  return {
      wenyi::Segment{0.0f, 0.0f, 10.0f, 0.0f},
      wenyi::Segment{10.0f, 0.0f, 10.0f, 10.0f},
  };
}

}  // namespace

int main() {
  bool ok = true;
  const float half = 5.0f;
  const auto flatten = MakeFlatten();
  const auto miter = wenyi::software::BuildStroke(MakePath(WY_JOIN_MITER, 4.0f), flatten);
  const auto bevel = wenyi::software::BuildStroke(MakePath(WY_JOIN_BEVEL, 4.0f), flatten);
  const auto round = wenyi::software::BuildStroke(MakePath(WY_JOIN_ROUND, 4.0f), flatten);
  const auto limited = wenyi::software::BuildStroke(MakePath(WY_JOIN_MITER, 1.0f), flatten);

  // Outside both butt-ended segment rectangles. Only the exact miter wedge
  // reaches this point; bevel and round do not.
  const float x = 14.9f;
  const float y = -4.9f;
  ok = Check(wenyi::software::PointInStroke(x, y, miter, half), "miter wedge") && ok;
  ok = Check(!wenyi::software::PointInStroke(x, y, bevel, half), "bevel corner") && ok;
  ok = Check(!wenyi::software::PointInStroke(x, y, round, half), "round corner") && ok;
  ok = Check(!wenyi::software::PointInStroke(x, y, limited, half), "miter limit") && ok;

  if (ok) {
    std::printf("stroke joins: exact bevel/miter/round coverage and miter limit ok\n");
    return 0;
  }
  return 1;
}
