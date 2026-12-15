// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "core/internal.h"

namespace wenyi {

// Lays out the node tree into absolute viewport coordinates.
// The root border box is exactly the viewport; root width/height style is
// intentionally ignored so the scene always covers the drawable surface.
void LayoutTree(wy_context* ctx, float viewport_width, float viewport_height);

}  // namespace wenyi
