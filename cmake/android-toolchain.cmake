# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
#
# Android NDK toolchain wrapper used by the "android" CMake presets.
# Resolution order:
#   1. -DANDROID_NDK_ROOT=... or -DANDROID_NDK=... cache variable
#   2. ANDROID_NDK_ROOT / ANDROID_NDK_HOME environment variables
#   3. ANDROID_HOME / ANDROID_SDK_ROOT with the pinned NDK r28c revision
#   4. pinned revision under the SDK directory supplied by the environment
#
# Keep the pinned revision aligned with platform/android/app/build.gradle.

if(NOT DEFINED ANDROID_NDK_ROOT OR ANDROID_NDK_ROOT STREQUAL "")
  if(DEFINED ANDROID_NDK AND NOT ANDROID_NDK STREQUAL "")
    set(ANDROID_NDK_ROOT "${ANDROID_NDK}")
  elseif(DEFINED ENV{ANDROID_NDK_ROOT} AND NOT "$ENV{ANDROID_NDK_ROOT}" STREQUAL "")
    set(ANDROID_NDK_ROOT "$ENV{ANDROID_NDK_ROOT}")
  elseif(DEFINED ENV{ANDROID_NDK_HOME} AND NOT "$ENV{ANDROID_NDK_HOME}" STREQUAL "")
    set(ANDROID_NDK_ROOT "$ENV{ANDROID_NDK_HOME}")
  elseif(DEFINED ENV{ANDROID_HOME} AND EXISTS "$ENV{ANDROID_HOME}/ndk/28.2.13676358")
    set(ANDROID_NDK_ROOT "$ENV{ANDROID_HOME}/ndk/28.2.13676358")
  elseif(DEFINED ENV{ANDROID_SDK_ROOT} AND EXISTS "$ENV{ANDROID_SDK_ROOT}/ndk/28.2.13676358")
    set(ANDROID_NDK_ROOT "$ENV{ANDROID_SDK_ROOT}/ndk/28.2.13676358")
  endif()
endif()

if(NOT DEFINED ANDROID_NDK_ROOT OR ANDROID_NDK_ROOT STREQUAL "")
  message(FATAL_ERROR
    "Android NDK not found. Set ANDROID_NDK_ROOT/ANDROID_NDK_HOME, or set ANDROID_HOME "
    "with NDK 28.2.13676358 installed, or pass -DANDROID_NDK_ROOT=<ndk>.")
endif()

get_filename_component(ANDROID_NDK_ROOT "${ANDROID_NDK_ROOT}" ABSOLUTE)
if(NOT EXISTS "${ANDROID_NDK_ROOT}/build/cmake/android.toolchain.cmake")
  message(FATAL_ERROR
    "ANDROID_NDK_ROOT does not contain build/cmake/android.toolchain.cmake: ${ANDROID_NDK_ROOT}")
endif()

set(ANDROID_NDK "${ANDROID_NDK_ROOT}" CACHE PATH "Android NDK root" FORCE)
include("${ANDROID_NDK_ROOT}/build/cmake/android.toolchain.cmake")
