# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
#
# Built-in View3D component (type 26) and the additive wy3d_ resource tier.
# The implementation lives in this directory with its own object library;
# core integrates the component through the additive ComponentExtensionOps
# hook and the existing PaintView3D software/GPU renderer paths.

add_library(wenyi_view3d OBJECT
  src/view3d_resources.cpp
  src/view3d_pick.cpp
  src/view3d_component.cpp)
wenyi_configure_object(wenyi_view3d)
target_include_directories(wenyi_view3d PRIVATE
  "${PROJECT_SOURCE_DIR}/src"
  "${PROJECT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(wenyi_view3d PRIVATE WY_ENABLE_DIAGNOSTICS=1)
