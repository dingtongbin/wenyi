# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
#
# Built-in MediaView component (type 29) and the optional external media-core
# plugin loader. The implementation lives in this directory with its own
# object library; core integrates it through the additive ComponentExtensionOps
# hook and dispatches only type 29. No codec, audio device or platform media
# library is linked into wenyi; external cores are dynamically loaded.

add_library(wenyi_media OBJECT
  src/media_core_loader.cpp
  src/media_component.cpp
  src/media_render.cpp)
wenyi_configure_object(wenyi_media)
target_include_directories(wenyi_media PRIVATE
  "${PROJECT_SOURCE_DIR}/src"
  "${PROJECT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(wenyi_media PRIVATE WY_ENABLE_DIAGNOSTICS=1)
