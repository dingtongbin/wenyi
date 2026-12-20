# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
#
# Built-in Term component (type 27). The implementation lives in this
# directory with its own object libraries; core integrates it through the
# additive ComponentExtensionOps hook. libvterm is private to the C object
# library and never appears in public headers.

set(WY_TERM_LIBVTERM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libvterm")
if(NOT EXISTS "${WY_TERM_LIBVTERM_DIR}/include/vterm.h")
  message(FATAL_ERROR "vendored libvterm is missing at ${WY_TERM_LIBVTERM_DIR}")
endif()

add_library(wenyi_term_vterm OBJECT
  "${WY_TERM_LIBVTERM_DIR}/src/encoding.c"
  "${WY_TERM_LIBVTERM_DIR}/src/keyboard.c"
  "${WY_TERM_LIBVTERM_DIR}/src/mouse.c"
  "${WY_TERM_LIBVTERM_DIR}/src/parser.c"
  "${WY_TERM_LIBVTERM_DIR}/src/pen.c"
  "${WY_TERM_LIBVTERM_DIR}/src/screen.c"
  "${WY_TERM_LIBVTERM_DIR}/src/state.c"
  "${WY_TERM_LIBVTERM_DIR}/src/unicode.c"
  "${WY_TERM_LIBVTERM_DIR}/src/vterm.c")
target_include_directories(wenyi_term_vterm PRIVATE
  "${WY_TERM_LIBVTERM_DIR}/include"
  "${WY_TERM_LIBVTERM_DIR}/src")
set_target_properties(wenyi_term_vterm PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON)
if(MSVC)
  target_compile_options(wenyi_term_vterm PRIVATE /W0)
else()
  target_compile_options(wenyi_term_vterm PRIVATE -w)
endif()

add_library(wenyi_term OBJECT
  src/term_state.cpp
  src/term_render.cpp
  src/term_input.cpp
  src/term_component.cpp)
wenyi_configure_object(wenyi_term)
target_include_directories(wenyi_term PRIVATE
  "${PROJECT_SOURCE_DIR}/src"
  "${PROJECT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${WY_TERM_LIBVTERM_DIR}/include")
target_compile_definitions(wenyi_term PRIVATE WY_ENABLE_DIAGNOSTICS=1)
