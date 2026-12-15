# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
#
# Modern build acceleration for local iteration and CI.
#
# Each mechanism is opt-out or explicitly opt-in and must never change runtime
# behavior, public headers, the ABI, or test semantics. It only chooses how the
# existing translation units are compiled and linked:
#
#   * compiler cache (ccache/sccache) via CMAKE_<LANG>_COMPILER_LAUNCHER
#   * precompiled headers for the heavy public-API consumers
#   * lld for GCC/Clang when the driver actually supports it
#   * an opt-in unity build for a curated, collision-free target group
#   * the WY_DEV_FAST profile (-O1 -g1, no var-tracking on GCC)
#
# See manual/building.md for build options and caveats.

include_guard(GLOBAL)

option(WY_ENABLE_COMPILER_CACHE
  "Use ccache/sccache as the compiler launcher when available" ON)
set(WY_COMPILER_CACHE "auto" CACHE STRING
  "Compiler cache backend: auto, ccache, sccache, or off")
set_property(CACHE WY_COMPILER_CACHE PROPERTY STRINGS auto ccache sccache off)
set(WY_C_COMPILER_LAUNCHER "" CACHE STRING
  "Explicit C compiler launcher; overrides WY_COMPILER_CACHE")
set(WY_CXX_COMPILER_LAUNCHER "" CACHE STRING
  "Explicit C++ compiler launcher; overrides WY_COMPILER_CACHE")

option(WY_ENABLE_PCH
  "Precompile the public headers for heavy C++ consumers when supported" ON)
option(WY_ENABLE_LLD
  "Use lld for GCC/Clang when the compiler driver supports it" ON)
option(WY_DEV_FAST
  "Developer profile: -O1 -g1 with reduced debug info (non-MSVC)" OFF)
option(WY_UNITY_BUILD
  "Opt-in unity build for the curated collision-free library target group" OFF)
set(WY_UNITY_BATCH_SIZE 8 CACHE STRING
  "Sources combined into one unity translation unit")

# ---------------------------------------------------------------------------
# A. Compiler cache
# ---------------------------------------------------------------------------

find_program(WY_CCACHE_EXECUTABLE NAMES ccache
  NO_CMAKE_FIND_ROOT_PATH
  DOC "Path to the ccache compiler cache executable")
find_program(WY_SCCACHE_EXECUTABLE NAMES sccache
  NO_CMAKE_FIND_ROOT_PATH
  DOC "Path to the sccache compiler cache executable")

function(_wenyi_cache_search order out_var)
  set(_found "")
  foreach(_tool IN LISTS order)
    string(TOUPPER "${_tool}" _upper)
    if(_upper STREQUAL "CCACHE")
      set(_candidate "${WY_CCACHE_EXECUTABLE}")
    else()
      set(_candidate "${WY_SCCACHE_EXECUTABLE}")
    endif()
    if(_candidate AND EXISTS "${_candidate}")
      set(_found "${_candidate}")
      break()
    endif()
  endforeach()
  set(${out_var} "${_found}" PARENT_SCOPE)
endfunction()

set(_wenyi_cache_launcher "")
set(_wenyi_cache_reason "")

if(WY_CXX_COMPILER_LAUNCHER)
  set(_wenyi_cache_launcher "${WY_CXX_COMPILER_LAUNCHER}")
  set(_wenyi_cache_reason "explicit WY_CXX_COMPILER_LAUNCHER")
elseif(WY_C_COMPILER_LAUNCHER)
  set(_wenyi_cache_launcher "${WY_C_COMPILER_LAUNCHER}")
  set(_wenyi_cache_reason "explicit WY_C_COMPILER_LAUNCHER")
elseif(WY_ENABLE_COMPILER_CACHE AND NOT WY_COMPILER_CACHE STREQUAL "off")
  if(WY_COMPILER_CACHE STREQUAL "ccache")
    _wenyi_cache_search("ccache" _wenyi_cache_launcher)
  elseif(WY_COMPILER_CACHE STREQUAL "sccache")
    _wenyi_cache_search("sccache" _wenyi_cache_launcher)
  elseif(WY_COMPILER_CACHE STREQUAL "auto")
    if(MSVC)
      # sccache understands the MSVC response-file/protocol path; ccache on
      # Windows also works but is less mature for cl.exe.
      _wenyi_cache_search("sccache;ccache" _wenyi_cache_launcher)
    else()
      _wenyi_cache_search("ccache;sccache" _wenyi_cache_launcher)
    endif()
  else()
    message(WARNING
      "wenyi: unknown WY_COMPILER_CACHE='${WY_COMPILER_CACHE}'. "
      "Use auto, ccache, sccache, or off.")
  endif()
  if(_wenyi_cache_launcher)
    set(_wenyi_cache_reason "detected")
  endif()
endif()

if(_wenyi_cache_launcher)
  # An explicit -DCMAKE_<LANG>_COMPILER_LAUNCHER (for example from a packaging
  # system) always wins over the detected tool. A launcher previously selected
  # by this module is refreshed when the tool path or explicit override changes.
  if(NOT CMAKE_C_COMPILER_LAUNCHER OR
     CMAKE_C_COMPILER_LAUNCHER STREQUAL WY_COMPILER_CACHE_ACTIVE)
    set(CMAKE_C_COMPILER_LAUNCHER "${_wenyi_cache_launcher}"
      CACHE STRING "C compiler launcher" FORCE)
  endif()
  if(NOT CMAKE_CXX_COMPILER_LAUNCHER OR
     CMAKE_CXX_COMPILER_LAUNCHER STREQUAL WY_COMPILER_CACHE_ACTIVE)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${_wenyi_cache_launcher}"
      CACHE STRING "C++ compiler launcher" FORCE)
  endif()
  set(WY_COMPILER_CACHE_ACTIVE "${_wenyi_cache_launcher}" CACHE INTERNAL
    "Compiler cache selected by WenyiBuildAcceleration" FORCE)
  get_filename_component(_wenyi_cache_name "${_wenyi_cache_launcher}" NAME)
  message(STATUS
    "wenyi: compiler cache: ${_wenyi_cache_name} (${_wenyi_cache_reason})")
else()
  # Clear a launcher that this module selected on an earlier configure when the
  # user now disables the cache or the tool disappeared.
  if(WY_COMPILER_CACHE_ACTIVE)
    if(CMAKE_C_COMPILER_LAUNCHER STREQUAL WY_COMPILER_CACHE_ACTIVE)
      unset(CMAKE_C_COMPILER_LAUNCHER CACHE)
    endif()
    if(CMAKE_CXX_COMPILER_LAUNCHER STREQUAL WY_COMPILER_CACHE_ACTIVE)
      unset(CMAKE_CXX_COMPILER_LAUNCHER CACHE)
    endif()
  endif()
  set(WY_COMPILER_CACHE_ACTIVE "" CACHE INTERNAL
    "Compiler cache selected by WenyiBuildAcceleration" FORCE)
  if(NOT WY_ENABLE_COMPILER_CACHE OR WY_COMPILER_CACHE STREQUAL "off")
    message(STATUS "wenyi: compiler cache: disabled")
  else()
    message(STATUS
      "wenyi: compiler cache: none found (WY_COMPILER_CACHE=${WY_COMPILER_CACHE}); "
      "building without a cache")
  endif()
endif()

# ---------------------------------------------------------------------------
# B. dev-fast profile
# ---------------------------------------------------------------------------

if(WY_DEV_FAST)
  if(MSVC)
    # RelWithDebInfo already emits /O2 /Zi; keep the MSVC profile untouched.
    message(STATUS "wenyi: dev-fast: MSVC RelWithDebInfo profile (no extra flags)")
  elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    # RelWithDebInfo keeps -DNDEBUG. -O1 -g1 is 2-3x faster to compile than
    # -O2 -g while remaining a release-semantics build; -O0 Debug is faster
    # still but exposes latent NDEBUG-dependent behavior in two platform
    # tests, so dev-fast must not silently change those semantics.
    add_compile_options(-O1 -g1 -fno-var-tracking -fno-var-tracking-assignments)
    message(STATUS
      "wenyi: dev-fast: -O1 -g1 -fno-var-tracking -fno-var-tracking-assignments")
  else()
    add_compile_options(-O1 -g1)
    message(STATUS "wenyi: dev-fast: -O1 -g1")
  endif()
endif()

# ---------------------------------------------------------------------------
# C. Precompiled headers
# ---------------------------------------------------------------------------
#
# GCC's PCH handling of #pragma once is not reliable: a minimal wrapper with a
# #pragma-once header reproduces a redefinition when the TU includes the same
# header again, although the wenyi public headers happen to compile in the
# current GCC 16.2. Precompiling those actual headers with GCC measured neutral
# to slower (main 22.91->22.73 s, test 11.68->12.46 s, term 16.96->16.47 s), so
# PCH is applied only on MSVC and Clang, which preserve #pragma once reliably.
# The helper is C++-only and remains a no-op elsewhere.

set(WY_PCH_ACTIVE OFF)
if(WY_ENABLE_PCH)
  if(MSVC OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(WY_PCH_ACTIVE ON)
    message(STATUS "wenyi: PCH: enabled for selected C++ consumers")
  else()
    message(STATUS
      "wenyi: PCH: skipped for ${CMAKE_CXX_COMPILER_ID} "
      "(PCH is unreliable/neutral; measured, see docs)")
  endif()
else()
  message(STATUS "wenyi: PCH: disabled by WY_ENABLE_PCH=OFF")
endif()

function(wenyi_enable_pch target)
  if(NOT WY_ENABLE_PCH OR NOT WY_PCH_ACTIVE)
    return()
  endif()
  if(NOT TARGET ${target})
    return()
  endif()

  get_target_property(_wy_type ${target} TYPE)
  if(_wy_type STREQUAL "INTERFACE_LIBRARY")
    return()
  endif()

  # A target that also compiles C must only precompile the headers for the C++
  # compile steps.
  get_target_property(_wy_sources ${target} SOURCES)
  set(_wy_has_c OFF)
  foreach(_wy_source IN LISTS _wy_sources)
    get_source_file_property(_wy_language ${_wy_source} LANGUAGE)
    if(_wy_language STREQUAL "C")
      set(_wy_has_c ON)
    elseif(NOT _wy_language)
      get_filename_component(_wy_ext "${_wy_source}" EXT)
      if(_wy_ext STREQUAL ".c")
        set(_wy_has_c ON)
      endif()
    endif()
  endforeach()

  if(_wy_has_c)
    set(_wy_headers "")
    foreach(_wy_header IN LISTS ARGN)
      list(APPEND _wy_headers "$<$<COMPILE_LANGUAGE:CXX>:${_wy_header}>")
    endforeach()
  else()
    set(_wy_headers ${ARGN})
  endif()

  target_precompile_headers(${target} PRIVATE ${_wy_headers})
endfunction()

# Targets whose translation units include wenyi/wenyi.hpp. Everything else
# keeps a cold compile; PCH is per target and would only add a PCH build step
# there. Absolute paths avoid CMake resolving a relative PCH header against the
# calling source directory.
get_filename_component(_wenyi_repo_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set_property(GLOBAL PROPERTY WY_PUBLIC_PCH_HEADERS
  "${_wenyi_repo_root}/include/wenyi/wenyi.hpp")

function(wenyi_enable_public_pch_if_target)
  if(TARGET ${ARGV0})
    get_property(_wy_headers GLOBAL PROPERTY WY_PUBLIC_PCH_HEADERS)
    wenyi_enable_pch(${ARGV0} ${_wy_headers})
  endif()
endfunction()

# ---------------------------------------------------------------------------
# D. lld
# ---------------------------------------------------------------------------

set(WY_LLD_ACTIVE OFF)
if(WY_ENABLE_LLD AND NOT MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  include(CheckCXXSourceCompiles)
  set(_wy_lld_toolchain "${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}")
  if(DEFINED WY_LLD_PROBE_TOOLCHAIN AND
     NOT WY_LLD_PROBE_TOOLCHAIN STREQUAL _wy_lld_toolchain)
    unset(WY_LLD_LINK_WORKS CACHE)
  endif()
  set(WY_LLD_PROBE_TOOLCHAIN "${_wy_lld_toolchain}" CACHE INTERNAL
    "Toolchain used for the lld link probe" FORCE)

  set(_wy_saved_required_link_options "${CMAKE_REQUIRED_LINK_OPTIONS}")
  set(CMAKE_REQUIRED_LINK_OPTIONS "-fuse-ld=lld")
  check_cxx_source_compiles("int main() { return 0; }" WY_LLD_LINK_WORKS)
  set(CMAKE_REQUIRED_LINK_OPTIONS "${_wy_saved_required_link_options}")

  if(WY_LLD_LINK_WORKS)
    set(WY_LLD_ACTIVE ON)
    add_link_options(-fuse-ld=lld)
    message(STATUS "wenyi: linker: lld (-fuse-ld=lld)")
  else()
    message(STATUS "wenyi: linker: default (lld is not usable by this compiler)")
  endif()
elseif(WY_ENABLE_LLD)
  message(STATUS "wenyi: linker: default (lld opt-in does not apply to this compiler)")
else()
  message(STATUS "wenyi: linker: default (WY_ENABLE_LLD=OFF)")
endif()

# ---------------------------------------------------------------------------
# E. Opt-in unity build
# ---------------------------------------------------------------------------
#
# A global unity build is not safe in this tree: wenyi_adapters, the GPU
# renderer and other vendored C sources contain same-named helpers in anonymous
# namespaces in different translation units. Only the target group that was
# verified to batch cleanly is exposed. This option is off by default and is
# not used by acceptance CI.

function(wenyi_enable_unity target)
  if(NOT WY_UNITY_BUILD OR NOT TARGET ${target})
    return()
  endif()
  set_target_properties(${target} PROPERTIES
    UNITY_BUILD ON
    UNITY_BUILD_BATCH_SIZE "${WY_UNITY_BATCH_SIZE}")
endfunction()

if(WY_UNITY_BUILD)
  message(STATUS
    "wenyi: unity build: ON (batch size ${WY_UNITY_BATCH_SIZE}; curated targets only)")
else()
  message(STATUS "wenyi: unity build: OFF")
endif()

# ---------------------------------------------------------------------------
# Summary variables for documentation and CI smoke checks
# ---------------------------------------------------------------------------

set(WY_BUILD_ACCELERATION_READY ON)
