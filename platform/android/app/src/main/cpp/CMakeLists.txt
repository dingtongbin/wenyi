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

add_library(main SHARED main.cpp)
target_link_libraries(main PRIVATE wenyi::wenyi SDL3::SDL3)
if(ANDROID)
  target_link_libraries(main PRIVATE log)
endif()
if(NOT MSVC)
  target_compile_options(main PRIVATE -Wall -Wextra -Wpedantic)
endif()
# The Java SDLActivity entry point resolves SDL_main from libmain.so.
