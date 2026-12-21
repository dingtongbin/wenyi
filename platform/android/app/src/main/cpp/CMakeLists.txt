cmake_minimum_required(VERSION 3.16)

project(wenyi_android_probe LANGUAGES C CXX)

set(WY_WENYI_ROOT "" CACHE PATH "Path to the wenyi repository root")
set(WY_SDL3_SOURCE_DIR "" CACHE PATH "Path to the SDL3 source tree")

if(NOT WY_WENYI_ROOT)
  get_filename_component(WY_WENYI_ROOT
    "${CMAKE_CURRENT_LIST_DIR}/../../../../../.." ABSOLUTE)
endif()

set(WY_BUILD_SHARED ON CACHE BOOL "" FORCE)
set(WY_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WY_BUILD_BENCH OFF CACHE BOOL "" FORCE)
set(WY_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WY_BUILD_EXTENSIONS OFF CACHE BOOL "" FORCE)
set(WY_ENABLE_API_FREEZE OFF CACHE BOOL "" FORCE)
set(WY_USE_SYSTEM_FREETYPE OFF CACHE BOOL "" FORCE)
set(WY_USE_SYSTEM_HARFBUZZ OFF CACHE BOOL "" FORCE)
set(WY_ENABLE_GPU ON CACHE BOOL "" FORCE)

add_subdirectory("${WY_WENYI_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/wenyi")

add_library(main SHARED
  main.cpp
  "${WY_WENYI_ROOT}/tests/e2e/e2e_scene.cpp")
target_link_libraries(main PRIVATE wenyi::wenyi SDL3::SDL3)
target_include_directories(main PRIVATE "${WY_WENYI_ROOT}/tests/e2e")
target_compile_features(main PRIVATE cxx_std_17)
if(ANDROID)
  target_link_libraries(main PRIVATE log)
endif()
if(NOT MSVC)
  target_compile_options(main PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Test-only external media core fixture packaged in the APK native library
# directory as libwenyi_media_core.so. It implements the public plugin ABI and
# uses no audio device; it is built only for this probe APK and is never linked
# into libwenyi or any product target.
if(ANDROID)
  add_library(wenyi_media_core_fixture SHARED
    "${WY_WENYI_ROOT}/media/tests/media_core_fixture.cpp")
  target_include_directories(wenyi_media_core_fixture PRIVATE
    "${WY_WENYI_ROOT}/include")
  target_compile_definitions(wenyi_media_core_fixture PRIVATE
    WY_MEDIA_CORE_IMPLEMENTATION=1)
  target_compile_features(wenyi_media_core_fixture PRIVATE cxx_std_17)
  set_target_properties(wenyi_media_core_fixture PROPERTIES
    OUTPUT_NAME wenyi_media_core
    CXX_EXTENSIONS OFF
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)
endif()
# The Java SDLActivity entry point resolves SDL_main from libmain.so.
