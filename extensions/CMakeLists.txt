# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
#
# First-party extension convention.
#
# An extension is an ordinary CMake target with a small, enforced boundary:
#   * it links only the public wenyi::wenyi or wenyi::client target;
#   * its public headers live in <extension>/include and use wy::extensions;
#   * it never includes framework src/, renderer, paint, text or platform
#     implementation headers;
#   * third-party backend dependencies stay PRIVATE and must not appear in the
#     public header;
#   * it installs into the same wenyi:: export set when the extension is enabled.
#
# wenyi_configure_extension() centralizes the language profile, warning flags,
# position-independent code and the public composition-layer link. New
# extensions add a subdirectory here and call the helper from their own
# CMakeLists.txt.

enable_language(C)

function(wenyi_configure_extension target)
  target_link_libraries(${target} PUBLIC wenyi::client)
  target_compile_features(${target} PUBLIC cxx_std_${WY_CXX_STANDARD})
  set_target_properties(${target} PROPERTIES
    CXX_EXTENSIONS OFF
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)
  if(WY_CPP20_COMPAT)
    target_compile_definitions(${target} PRIVATE WY_CPP20_COMPAT=1)
  endif()
  if(MSVC)
    target_compile_options(${target} PRIVATE
      $<$<COMPILE_LANGUAGE:CXX>:/W4 /permissive->
      $<$<COMPILE_LANGUAGE:C>:/W3>)
  else()
    target_compile_options(${target} PRIVATE
      $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic>)
  endif()
endfunction()

# The terminal emulator is an external project (wenyi-term) built on the
# wenyi C++ client API. It is not an in-tree extension of the core library.
