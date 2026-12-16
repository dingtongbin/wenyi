# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
#
# Standalone C++ client project. This file never modifies the wenyi core build:
# point it at an already-built core library and the public headers.
#
# Example (MinGW shared core):
#   cmake -S clients/cpp -B build/cpp-client -G Ninja \
#     -DCMAKE_BUILD_TYPE=Release \
#     -DWY_CORE_LIBRARY=D:/code/wenyi/build/shared/libwenyi.dll.a \
#     -DWY_CORE_RUNTIME_DIR=D:/code/wenyi/build/shared
#   cmake --build build/cpp-client
#   ctest --test-dir build/cpp-client --output-on-failure

cmake_minimum_required(VERSION 3.20)
project(wenyi_cpp_client VERSION 0.1.0 LANGUAGES CXX)

option(WY_CPP_CLIENT_BUILD_TESTS "Build the client wrapper/framework tests" ON)
option(WY_CPP_CLIENT_BUILD_DEMOS "Build the official C++ client demo" ON)
option(WY_CPP_CLIENT_SHARED_CORE "The core library is a shared library" ON)
set(WY_CORE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH
    "wenyi source tree used for default header/library discovery")
set(WY_CLIENT_SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH
    "Repository root scanned by the client boundary test")
set(WY_CORE_INCLUDE_DIR "${WY_CORE_ROOT}/include" CACHE PATH
    "Directory containing wenyi/wenyi.h and wenyi/wenyi_components.h")
set(WY_CORE_LIBRARY "" CACHE FILEPATH
    "Already-built wenyi core library (wenyi.lib, libwenyi.a or libwenyi.dll.a)")
set(WY_CORE_RUNTIME_DIR "" CACHE PATH
    "Optional directory containing libwenyi/SDL3/freetype/harfbuzz runtime DLLs")
set(WY_CPP_CLIENT_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bin" CACHE PATH
    "Runtime output directory for tests and demos")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${WY_CPP_CLIENT_OUTPUT_DIR}")

if(NOT EXISTS "${WY_CORE_INCLUDE_DIR}/wenyi/wenyi.h")
  message(FATAL_ERROR "wenyi headers not found under ${WY_CORE_INCLUDE_DIR}")
endif()

if(WY_CORE_LIBRARY STREQUAL "")
  find_library(WY_CORE_LIBRARY_FOUND
    NAMES wenyi libwenyi
    PATHS
      "${WY_CORE_ROOT}/build/shared"
      "${WY_CORE_ROOT}/build/dev/package-check/install/lib"
      "${WY_CORE_ROOT}/build/msvc-clean/Release"
      "${WY_CORE_ROOT}/build/msvc-clean"
    NO_DEFAULT_PATH)
  if(WY_CORE_LIBRARY_FOUND)
    set(WY_CORE_LIBRARY "${WY_CORE_LIBRARY_FOUND}" CACHE FILEPATH
        "Already-built wenyi core library" FORCE)
  endif()
endif()

if(WY_CORE_LIBRARY STREQUAL "" OR NOT EXISTS "${WY_CORE_LIBRARY}")
  message(FATAL_ERROR
    "Set -DWY_CORE_LIBRARY=/path/to/wenyi core library (for example "
    "build/shared/libwenyi.dll.a or build/msvc-clean/Release/wenyi.lib)")
endif()

if(WY_CORE_RUNTIME_DIR STREQUAL "")
  get_filename_component(_wy_core_lib_dir "${WY_CORE_LIBRARY}" DIRECTORY)
  if(EXISTS "${_wy_core_lib_dir}/libwenyi.dll" OR EXISTS "${_wy_core_lib_dir}/SDL3.dll")
    set(WY_CORE_RUNTIME_DIR "${_wy_core_lib_dir}" CACHE PATH
        "Directory containing core runtime DLLs" FORCE)
  endif()
endif()

if(WY_CPP_CLIENT_SHARED_CORE)
  set(_wy_core_library_type UNKNOWN)
else()
  set(_wy_core_library_type STATIC)
endif()

add_library(wenyi::core ${_wy_core_library_type} IMPORTED)
set_target_properties(wenyi::core PROPERTIES
  IMPORTED_LOCATION "${WY_CORE_LIBRARY}"
  INTERFACE_INCLUDE_DIRECTORIES "${WY_CORE_INCLUDE_DIR}")

add_library(wenyi_client INTERFACE)
add_library(wenyi::client ALIAS wenyi_client)
target_include_directories(wenyi_client INTERFACE
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")
target_compile_features(wenyi_client INTERFACE cxx_std_17)
target_link_libraries(wenyi_client INTERFACE wenyi::core)
if(WY_CPP_CLIENT_SHARED_CORE AND WIN32)
  target_compile_definitions(wenyi_client INTERFACE WY_SHARED=1)
endif()

function(wenyi_client_configure_target target)
  set_target_properties(${target} PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${WY_CPP_CLIENT_OUTPUT_DIR}")
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

if(WY_CPP_CLIENT_BUILD_TESTS)
  enable_testing()
  add_executable(wenyi_cpp_client_tests tests/client_tests.cpp)
  target_link_libraries(wenyi_cpp_client_tests PRIVATE wenyi_client)
  wenyi_client_configure_target(wenyi_cpp_client_tests)
  add_test(NAME wenyi_cpp_client COMMAND wenyi_cpp_client_tests)
  set_tests_properties(wenyi_cpp_client PROPERTIES
    WORKING_DIRECTORY "${WY_CPP_CLIENT_OUTPUT_DIR}")

  add_test(NAME wenyi_cpp_client_boundary
    COMMAND ${CMAKE_COMMAND}
      -DROOT=${WY_CLIENT_SOURCE_ROOT}
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_boundary.cmake")

  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/client_visual_tests.cpp")
    add_executable(wenyi_cpp_client_visual_tests tests/client_visual_tests.cpp)
    target_link_libraries(wenyi_cpp_client_visual_tests PRIVATE wenyi_client)
    wenyi_client_configure_target(wenyi_cpp_client_visual_tests)
    add_test(NAME wenyi_cpp_client_visual COMMAND wenyi_cpp_client_visual_tests)
    set_tests_properties(wenyi_cpp_client_visual PROPERTIES
      WORKING_DIRECTORY "${WY_CPP_CLIENT_OUTPUT_DIR}")
  endif()
endif()

if(WY_CPP_CLIENT_BUILD_DEMOS)
  set(_demo_source "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/cpp_client_demo/main.cpp")
  if(EXISTS "${_demo_source}")
    add_executable(wenyi_cpp_client_demo "${_demo_source}")
    target_link_libraries(wenyi_cpp_client_demo PRIVATE wenyi_client)
    wenyi_client_configure_target(wenyi_cpp_client_demo)
    if(WIN32)
      set_target_properties(wenyi_cpp_client_demo PROPERTIES WIN32_EXECUTABLE TRUE)
    endif()
  else()
    message(STATUS "cpp_client_demo source not found; demo target skipped")
  endif()
endif()

if(WIN32 AND NOT WY_CORE_RUNTIME_DIR STREQUAL "")
  file(GLOB _wy_runtime_dlls "${WY_CORE_RUNTIME_DIR}/*.dll")
  if(_wy_runtime_dlls)
    add_custom_target(wenyi_client_stage_runtime ALL
      COMMAND ${CMAKE_COMMAND} -E make_directory "${WY_CPP_CLIENT_OUTPUT_DIR}")
    foreach(_dll IN LISTS _wy_runtime_dlls)
      add_custom_command(TARGET wenyi_client_stage_runtime POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${_dll}" "${WY_CPP_CLIENT_OUTPUT_DIR}")
    endforeach()
  endif()
endif()
