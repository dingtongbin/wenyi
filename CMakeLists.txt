cmake_minimum_required(VERSION 3.16)

project(wenyi
  VERSION 0.1.0
  DESCRIPTION "Retained-mode, self-drawn GUI framework"
  LANGUAGES CXX)
enable_language(C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(WY_BUILD_SHARED "Build wenyi as a shared library" OFF)
option(WY_BUILD_TESTS "Build unit tests" ON)
option(WY_BUILD_BENCH "Build benchmarks" ON)
option(WY_BUILD_EXAMPLES "Build examples" ON)
option(WY_CPP20_COMPAT "Build with the C++20 compatibility profile (HarmonyOS)" OFF)
option(WY_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(WY_USE_SYSTEM_FREETYPE "Use system FreeType for hinted fallback text" ON)
option(WY_USE_SYSTEM_HARFBUZZ "Use system HarfBuzz for optional text shaping" ON)
option(WY_ENABLE_GPU "Build the optional SDL3 GPU 2D backend" ON)
set(WY_SDL3_SOURCE_DIR "" CACHE PATH
  "Path to an SDL3 source tree (used by the Android build when WY_ENABLE_GPU=ON)")
option(WY_ENABLE_API_FREEZE "Enforce the frozen public API/ABI lock" ON)
option(WY_BUILD_FUZZERS "Build libFuzzer targets (Clang only)" OFF)
option(WY_BUILD_EXTENSIONS "Build optional in-tree extension scaffolding" ON)

# Compiler cache, dev-fast profile, PCH, lld and the opt-in unity helper. The
# module only changes how the existing translation units are built; it never
# touches runtime behavior or the public surface. See manual/building.md.
include(cmake/WenyiBuildAcceleration.cmake)

# Pre-freeze ABI identity: the lock hash is the SHA-256 of the reviewed API lock
# and the build id names the slice. These values are private build metadata,
# not a public version brand or a freeze claim.
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/abi/wenyi.api.lock.json" WENYI_ABI_LOCK_HASH)
string(SUBSTRING "${WENYI_ABI_LOCK_HASH}" 0 16 WENYI_ABI_LOCK_HASH_SHORT)
set(WENYI_ABI_BUILD_ID "wenyi-${PROJECT_VERSION}-cabi-family-${WENYI_ABI_LOCK_HASH_SHORT}")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/wenyi_build_config.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/wenyi_build_config.h"
  @ONLY)

if(WY_WARNINGS_AS_ERRORS)
  if(MSVC)
    add_compile_options(/WX)
  else()
    add_compile_options(-Werror)
  endif()
endif()

set(WY_CXX_STANDARD 23)
if(WY_CPP20_COMPAT)
  set(WY_CXX_STANDARD 20)
endif()

# Fuzz builds instrument the framework itself, not only the harness; otherwise
# libFuzzer would explore just the thin entry point. The whole build therefore
# carries SanitizerCoverage counters and the matching runtime.
set(WY_FUZZ_TARGETS text path events image api term overlay)
set(WY_FUZZ_RUNTIME "")
set(WY_FUZZ_EXTRA_LINK_FLAGS "")
if(WY_BUILD_FUZZERS)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "WY_BUILD_FUZZERS requires Clang with SanitizerCoverage")
  endif()
  if(WIN32 AND MINGW)
    # Clang's driver rejects -fsanitize=fuzzer for the MinGW target even though
    # compiler-rt ships a libFuzzer runtime for it. Link that runtime directly
    # with the SanitizerCoverage modes it requires; this is the same compiler
    # instrumentation, not a hand-written coverage list.
    execute_process(
      COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=libclang_rt.fuzzer-x86_64.a
      OUTPUT_VARIABLE WY_FUZZ_RUNTIME
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET)
    if(NOT EXISTS "${WY_FUZZ_RUNTIME}")
      message(STATUS "WY_BUILD_FUZZERS disabled: libclang_rt.fuzzer runtime not found")
      set(WY_BUILD_FUZZERS OFF)
    else()
      add_compile_options(
        -fno-omit-frame-pointer -g
        -fsanitize=undefined -fno-sanitize-recover=all
        -fsanitize-coverage=inline-8bit-counters,pc-table,trace-cmp)
      add_link_options(-fsanitize=undefined -fno-sanitize-recover=all)
      # Every instrumented executable needs the SanitizerCoverage runtime, not
      # only the libFuzzer harnesses. The library carries the counters, so its
      # consumers must resolve the __sanitizer_cov_* entry points as well.
    endif()
  elseif(WIN32)
    # LLVM's Windows libFuzzer runtime is built with the static CRT and
    # requires ASan on Windows; match the runtime library so the linker sees
    # one consistent RuntimeLibrary for the fuzzer, library and harness.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
    add_compile_options(
      -fno-omit-frame-pointer -g
      -fsanitize=fuzzer-no-link,address
      -fsanitize-coverage=inline-8bit-counters,pc-table,trace-cmp)
    add_link_options(-fsanitize=address)
    set(WY_FUZZ_EXTRA_LINK_FLAGS -fsanitize=fuzzer)
  else()
    add_compile_options(
      -fno-omit-frame-pointer -g
      -fsanitize=fuzzer-no-link,address
      -fsanitize-coverage=inline-8bit-counters,pc-table,trace-cmp)
    add_link_options(-fsanitize=address)
    set(WY_FUZZ_EXTRA_LINK_FLAGS -fsanitize=fuzzer)
  endif()
endif()

if(WY_BUILD_SHARED)
  add_library(wenyi SHARED)
  target_compile_definitions(wenyi PUBLIC WY_SHARED)
  target_compile_definitions(wenyi PRIVATE WY_BUILDING_LIBRARY)
else()
  add_library(wenyi STATIC)
endif()

add_library(wenyi::wenyi ALIAS wenyi)

if(WY_BUILD_FUZZERS AND WY_FUZZ_RUNTIME)
  # Link the coverage runtime through the library so instrumentation added to
  # both the library and the harness resolves for every consumer in the build.
  target_link_libraries(wenyi PRIVATE "${WY_FUZZ_RUNTIME}")
endif()

set(WY_GPU_ENABLED OFF)
if(WY_ENABLE_GPU)
  if(ANDROID)
    # Android cross builds cannot use host pkg-config. Prefer an explicit SDL3
    # source tree (the SDL Android project model), otherwise accept an installed
    # Android SDL3 CMake package via SDL3_DIR/CMAKE_PREFIX_PATH.
    if(WY_SDL3_SOURCE_DIR)
      if(NOT EXISTS "${WY_SDL3_SOURCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR
          "WY_SDL3_SOURCE_DIR does not contain an SDL3 source tree: ${WY_SDL3_SOURCE_DIR}")
      endif()
      set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
      set(SDL_TESTS OFF CACHE BOOL "" FORCE)
      set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
      set(SDL_ANDROID_JAR OFF CACHE BOOL "" FORCE)
      add_subdirectory("${WY_SDL3_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/_deps/sdl3"
        EXCLUDE_FROM_ALL)
    else()
      find_package(SDL3 CONFIG QUIET)
    endif()
    if(TARGET SDL3::SDL3)
      set(WY_GPU_ENABLED ON)
      get_target_property(SDL3_GPU_INCLUDE_DIRS SDL3::SDL3 INTERFACE_INCLUDE_DIRECTORIES)
      if(NOT SDL3_GPU_INCLUDE_DIRS)
        set(SDL3_GPU_INCLUDE_DIRS "${WY_SDL3_SOURCE_DIR}/include")
      endif()
      target_include_directories(wenyi SYSTEM PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
      target_include_directories(wenyi PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu")
      target_compile_definitions(wenyi PRIVATE WY_HAVE_SDL_GPU=1)
      add_library(wenyi_sdl3 INTERFACE)
      set_target_properties(wenyi_sdl3 PROPERTIES EXPORT_NAME sdl3)
      add_library(wenyi::sdl3 ALIAS wenyi_sdl3)
      target_link_libraries(wenyi_sdl3 INTERFACE
        $<BUILD_INTERFACE:SDL3::SDL3>
        $<INSTALL_INTERFACE:PkgConfig::WENYI_SDL3>)
      target_link_libraries(wenyi PUBLIC wenyi_sdl3)
    else()
      message(FATAL_ERROR
        "Android build requires SDL3: set WY_SDL3_SOURCE_DIR to the SDL3 source tree "
        "or provide an Android SDL3 CMake package via SDL3_DIR/CMAKE_PREFIX_PATH")
    endif()
  else()
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
      pkg_check_modules(SDL3_GPU QUIET sdl3)
    endif()
    if(SDL3_GPU_FOUND)
      set(WY_GPU_ENABLED ON)
      target_include_directories(wenyi SYSTEM PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
      target_include_directories(wenyi PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu")
      target_compile_definitions(wenyi PRIVATE WY_HAVE_SDL_GPU=1)
      add_library(wenyi_sdl3 INTERFACE)
      set_target_properties(wenyi_sdl3 PROPERTIES EXPORT_NAME sdl3)
      add_library(wenyi::sdl3 ALIAS wenyi_sdl3)
      target_include_directories(wenyi_sdl3 INTERFACE
        $<BUILD_INTERFACE:${SDL3_GPU_INCLUDE_DIRS}>)
      target_link_libraries(wenyi_sdl3 INTERFACE
        $<INSTALL_INTERFACE:PkgConfig::WENYI_SDL3>)
      if(WIN32 AND MINGW)
        pkg_get_variable(SDL3_GPU_LIBDIR sdl3 libdir)
        get_filename_component(SDL3_GPU_PREFIX "${SDL3_GPU_LIBDIR}/.." ABSOLUTE)
        find_library(SDL3_GPU_LIBRARY NAMES SDL3 PATHS "${SDL3_GPU_LIBDIR}" NO_DEFAULT_PATH)
        if(NOT SDL3_GPU_LIBRARY AND EXISTS "${SDL3_GPU_PREFIX}/bin/SDL3.dll")
          set(SDL3_GPU_LIBRARY "${SDL3_GPU_PREFIX}/bin/SDL3.dll")
        endif()
        if(SDL3_GPU_LIBRARY)
          target_link_libraries(wenyi_sdl3 INTERFACE
            $<BUILD_INTERFACE:${SDL3_GPU_LIBRARY}>)
        endif()
        set(SDL3_GPU_DLL "${SDL3_GPU_PREFIX}/bin/SDL3.dll")
        if(EXISTS "${SDL3_GPU_DLL}")
          add_custom_command(TARGET wenyi POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${SDL3_GPU_DLL}" "$<TARGET_FILE_DIR:wenyi>/SDL3.dll")
        endif()
      else()
        target_link_directories(wenyi_sdl3 INTERFACE
          $<BUILD_INTERFACE:${SDL3_GPU_LIBRARY_DIRS}>)
        target_link_libraries(wenyi_sdl3 INTERFACE
          $<BUILD_INTERFACE:${SDL3_GPU_LIBRARIES}>)
      endif()
      target_link_libraries(wenyi PUBLIC wenyi_sdl3)
    else()
      message(STATUS "SDL3 GPU backend disabled: SDL3 not found")
    endif()
  endif()
endif()
if(WY_GPU_ENABLED)
  message(STATUS "wenyi GPU 2D backend: SDL3 GPU + SPIR-V")
endif()

# Header-only thin C++ client. The client lane owns this directory; the root
# build exposes it as a first-class target so root tests/demos and downstream
# consumers compile against one include/library contract.
add_library(wenyi_client INTERFACE)
add_library(wenyi::client ALIAS wenyi_client)
set_target_properties(wenyi_client PROPERTIES EXPORT_NAME client)
target_link_libraries(wenyi_client INTERFACE wenyi::wenyi)
target_include_directories(wenyi_client
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/clients/cpp/include>
    $<INSTALL_INTERFACE:include>)
target_compile_features(wenyi_client INTERFACE cxx_std_17)
# Transitional root-level integration: the client headers still call the
# diagnostics tier directly. The client lane can include
# wenyi/wenyi_diagnostics.h explicitly and drop this opt-in definition later.
target_compile_definitions(wenyi_client INTERFACE WY_ENABLE_DIAGNOSTICS=1)

if(WIN32)
  # Client side of the opt-in JSON-lines inspector. It is a tooling unit (not
  # part of the shipped framework) shared by the GUI frontend and its tests.
  add_library(wenyi_inspector_client STATIC tools/inspector/inspector_client.cpp)
  target_include_directories(wenyi_inspector_client PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/inspector)
  target_compile_features(wenyi_inspector_client PUBLIC cxx_std_${WY_CXX_STANDARD})
  set_target_properties(wenyi_inspector_client PROPERTIES
    CXX_EXTENSIONS OFF
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)
  if(MSVC)
    target_compile_options(wenyi_inspector_client PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_inspector_client PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  # W6 tooling: the official optional MCP bridge is a local stdio frontend over
  # the same diagnostics JSON command protocol. It is not part of the framework
  # library, a C ABI tier or the core runtime.
  add_library(wenyi_mcp_json STATIC tools/wenyi-mcp/json.cpp)
  target_include_directories(wenyi_mcp_json PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/wenyi-mcp)
  target_compile_features(wenyi_mcp_json PUBLIC cxx_std_${WY_CXX_STANDARD})
  set_target_properties(wenyi_mcp_json PROPERTIES
    CXX_EXTENSIONS OFF
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)
  if(MSVC)
    target_compile_options(wenyi_mcp_json PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_mcp_json PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  add_executable(wenyi_mcp_cli
    tools/wenyi-mcp/main.cpp
    tools/wenyi-mcp/catalog.cpp
    tools/wenyi-mcp/server.cpp
    tools/wenyi-mcp/transport.cpp)
  set_target_properties(wenyi_mcp_cli PROPERTIES OUTPUT_NAME wenyi-mcp)
  target_link_libraries(wenyi_mcp_cli PRIVATE
    wenyi::wenyi wenyi_inspector_client wenyi_mcp_json)
  target_compile_features(wenyi_mcp_cli PRIVATE cxx_std_${WY_CXX_STANDARD})
  target_compile_definitions(wenyi_mcp_cli PRIVATE
    WY_MCP_SCHEMA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/schemas")
  if(MSVC)
    target_compile_options(wenyi_mcp_cli PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_mcp_cli PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  # W5B tooling: AI CLI, human console frontend and the optional real-window
  # inspector. They are frontends over the diagnostics protocol, not part of
  # the framework library or any C ABI.
  add_executable(wenyi_debug_cli tools/wenyi_debug/main.cpp)
  set_target_properties(wenyi_debug_cli PROPERTIES OUTPUT_NAME wenyi_debug)
  target_link_libraries(wenyi_debug_cli PRIVATE wenyi::wenyi wenyi_inspector_client)
  target_compile_features(wenyi_debug_cli PRIVATE cxx_std_${WY_CXX_STANDARD})

  add_executable(wenyi_inspector_console tools/inspector/inspector_console.cpp)
  target_link_libraries(wenyi_inspector_console PRIVATE wenyi_inspector_client)
  target_compile_features(wenyi_inspector_console PRIVATE cxx_std_${WY_CXX_STANDARD})

  add_executable(wenyi_inspector_gui tools/inspector/inspector_gui.cpp)
  target_link_libraries(wenyi_inspector_gui PRIVATE
    wenyi::wenyi wenyi_inspector_client wenyi_mcp_json)
  target_compile_features(wenyi_inspector_gui PRIVATE cxx_std_${WY_CXX_STANDARD})

  if(MSVC)
    target_compile_options(wenyi_debug_cli PRIVATE /W4 /permissive-)
    target_compile_options(wenyi_inspector_console PRIVATE /W4 /permissive-)
    target_compile_options(wenyi_inspector_gui PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_debug_cli PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(wenyi_inspector_console PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(wenyi_inspector_gui PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endif()

function(wenyi_configure_object target)
  target_include_directories(${target} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
  target_include_directories(${target} SYSTEM PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
  target_compile_features(${target} PRIVATE cxx_std_${WY_CXX_STANDARD})
  set_target_properties(${target} PROPERTIES
    CXX_EXTENSIONS OFF
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)
  if(WY_CPP20_COMPAT)
    target_compile_definitions(${target} PRIVATE WY_CPP20_COMPAT=1)
  endif()
  if(WY_BUILD_SHARED)
    target_compile_definitions(${target} PRIVATE WY_SHARED WY_BUILDING_LIBRARY)
  endif()
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /GR-)
  else()
    target_compile_options(${target} PRIVATE
      -Wall -Wextra -Wpedantic -Wconversion -Wshadow -fno-rtti)
  endif()
endfunction()

add_subdirectory(term)
add_subdirectory(view3d)
add_subdirectory(media)

add_library(wenyi_core OBJECT
  src/core/a11y.cpp
  src/core/backend_selection.cpp
  src/core/context.cpp
  src/core/theme.cpp
  src/core/node_store.cpp
  src/core/resources.cpp
  src/core/tree.cpp
  src/core/canvas.cpp
  src/core/dump.cpp
  src/core/events.cpp
  src/core/clipboard.cpp
  src/core/dialogs.cpp
  src/core/inspector.cpp
  src/core/style.cpp
  src/core/surface.cpp
  src/core/window.cpp
  src/core/font_resources.cpp
  src/core/text_metrics.cpp
  src/core/component_runtime.cpp
  src/core/presence.cpp
  src/core/a11y_relations.cpp
  src/core/composite.cpp
  src/core/component_menu.cpp
  src/core/component_registry.cpp
  src/core/component_abi.cpp
  src/core/snapshot.cpp
  src/core/debug_control.cpp
  src/core/diagnostics_diff.cpp
  src/core/diagnostics_bundle.cpp
  src/app/app_runtime.cpp
  src/app/app_snapshot.cpp
  src/layout/box_layout.cpp
  src/paint/frame_analysis.cpp
  src/paint/frame_snapshot.cpp
  src/paint/tile_scheduler.cpp)
add_library(wenyi_text OBJECT
  src/text/font.cpp
  src/text/font_data.cpp
  src/text/font_provider.cpp)
add_library(wenyi_platform OBJECT
  src/platform/dynamic_library.cpp
  src/platform/system_font.cpp)
add_library(wenyi_adapters OBJECT
  src/adapters/android/android_platform_support.cpp
  src/adapters/platform_registry.cpp
  src/adapters/c_adapter_registry.cpp
  src/adapters/c_platform_adapter.cpp
  src/adapters/c_render_backend.cpp
  src/adapters/headless_platform_adapter.cpp)
target_include_directories(wenyi_adapters PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(wenyi_adapters PRIVATE cxx_std_${WY_CXX_STANDARD})
add_library(wenyi_render_registry OBJECT
  src/render/render_backend_registry.cpp)
add_library(wenyi_render_software OBJECT
  src/render/stroke_geometry.cpp
  src/render/software/software_backend.cpp
  src/render/software/software_blend.cpp
  src/render/software/software_blur.cpp
  src/render/software/software_damage.cpp
  src/render/software/software_clip.cpp
  src/render/software/software_effects.cpp
  src/render/software/software_geometry.cpp

  src/render/software/software_stroke.cpp
  src/render/software/software_raster.cpp

  src/render/software/software_fill_scanline.cpp
  src/render/software/software_rect.cpp
  src/render/software/software_text.cpp
  src/render/software/software_text_cache.cpp
  src/render/software/software_text_effects.cpp
  src/render/software/software_3d.cpp
  src/render/software/software_tile.cpp
  src/render/software/software_tile_workers.cpp
  src/render/software/software_renderer.cpp)
add_library(wenyi_render_gpu OBJECT
  src/render/gpu/gpu_backend.cpp
  src/render/gpu/gpu_renderer.cpp)

# Discover optional text backends before per-module compile definitions are
# emitted. A fresh configure must not silently fall back to the embedded
# stb-only path just because the object libraries were configured first.
if(WY_USE_SYSTEM_FREETYPE)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(FREETYPE QUIET freetype2)
  endif()
endif()
if(WY_USE_SYSTEM_HARFBUZZ)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(HARFBUZZ QUIET harfbuzz)
  endif()
endif()

foreach(module wenyi_core wenyi_text wenyi_platform wenyi_adapters wenyi_render_registry wenyi_render_software wenyi_render_gpu)
  wenyi_configure_object(${module})
endforeach()
target_include_directories(wenyi_core PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

# Unity is opt-in and limited to the target groups that were verified to batch
# without anonymous-namespace or static-helper collisions. wenyi_adapters, the
# GPU renderer and external extension sources are deliberately excluded.
foreach(_wy_unity_target IN ITEMS
    wenyi_core wenyi_text wenyi_platform wenyi_render_registry
    wenyi_render_software)
  wenyi_enable_unity(${_wy_unity_target})
endforeach()

if(WIN32)
  target_sources(wenyi_platform PRIVATE src/platform/win32/a11y_win32.cpp)
  target_compile_definitions(wenyi_platform PRIVATE WY_HAVE_WIN32_NATIVE=1)
endif()

if(WY_GPU_ENABLED)
  target_sources(wenyi_render_gpu PRIVATE
    src/render/gpu/gpu_device.cpp
    src/render/gpu/gpu_draw_geometry.cpp
    src/render/gpu/gpu_draw_list.cpp
    src/render/gpu/gpu_executor.cpp
    src/render/gpu/gpu_frame_compiler.cpp
    src/render/gpu/gpu_glyph_atlas.cpp
    src/render/gpu/gpu_pipelines.cpp
    src/render/gpu/gpu_stream.cpp
    src/render/gpu/gpu_surface.cpp
    src/render/gpu/gpu_target_pool.cpp
    src/render/gpu/gpu_tile.cpp)
  target_include_directories(wenyi_render_gpu SYSTEM PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
  target_include_directories(wenyi_render_gpu PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu)
  target_compile_definitions(wenyi_render_gpu PRIVATE WY_HAVE_SDL_GPU=1)
  target_sources(wenyi_adapters PRIVATE
    src/adapters/sdl3/sdl3_platform_adapter.cpp
    src/adapters/sdl3/sdl3_platform_events.cpp
    src/adapters/sdl3/sdl3_c_platform_adapter.cpp)
  target_include_directories(wenyi_adapters SYSTEM PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
  target_compile_definitions(wenyi_adapters PRIVATE WY_HAVE_SDL3=1)
endif()
if(FREETYPE_FOUND)
  target_include_directories(wenyi_text SYSTEM PRIVATE ${FREETYPE_INCLUDE_DIRS})
  target_compile_definitions(wenyi_text PRIVATE WY_HAVE_FREETYPE=1)
endif()
if(HARFBUZZ_FOUND)
  target_include_directories(wenyi_text SYSTEM PRIVATE ${HARFBUZZ_INCLUDE_DIRS})
  target_compile_definitions(wenyi_text PRIVATE WY_HAVE_HARFBUZZ=1)
endif()

target_sources(wenyi PRIVATE
  $<TARGET_OBJECTS:wenyi_core>
  $<TARGET_OBJECTS:wenyi_view3d>
  $<TARGET_OBJECTS:wenyi_term>
  $<TARGET_OBJECTS:wenyi_term_vterm>
  $<TARGET_OBJECTS:wenyi_media>
  $<TARGET_OBJECTS:wenyi_text>
  $<TARGET_OBJECTS:wenyi_platform>
  $<TARGET_OBJECTS:wenyi_adapters>
  $<TARGET_OBJECTS:wenyi_render_registry>
  $<TARGET_OBJECTS:wenyi_render_software>
  $<TARGET_OBJECTS:wenyi_render_gpu>)

target_include_directories(wenyi
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_include_directories(wenyi SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
if(WIN32)
  target_link_libraries(wenyi PRIVATE uiautomationcore comctl32 dwmapi imm32 ole32 oleaut32 user32 uuid)
endif()
if(ANDROID)
  # Android's dlopen/dlsym and logging stubs live in separate system libraries.
  target_link_libraries(wenyi PRIVATE dl log)
endif()

target_compile_features(wenyi PUBLIC cxx_std_${WY_CXX_STANDARD})
if(WY_CPP20_COMPAT)
  target_compile_definitions(wenyi PUBLIC WY_CPP20_COMPAT=1)
endif()
set_target_properties(wenyi PROPERTIES
  CXX_EXTENSIONS OFF
  CXX_STANDARD_REQUIRED ON
  POSITION_INDEPENDENT_CODE ON
)

if(MSVC)
  target_compile_options(wenyi PRIVATE /W4 /permissive- /GR-)
else()
  target_compile_options(wenyi PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -fno-rtti)
endif()

if(WY_USE_SYSTEM_FREETYPE)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(FREETYPE QUIET freetype2)
  endif()
  if(FREETYPE_FOUND)
    target_include_directories(wenyi SYSTEM PRIVATE ${FREETYPE_INCLUDE_DIRS})
    target_compile_definitions(wenyi PRIVATE WY_HAVE_FREETYPE=1)
    if(WIN32 AND MINGW)
      pkg_get_variable(FREETYPE_LIBDIR freetype2 libdir)
      get_filename_component(FREETYPE_PREFIX "${FREETYPE_LIBDIR}/.." ABSOLUTE)
      set(FREETYPE_DLL "${FREETYPE_PREFIX}/bin/libfreetype-6.dll")
      if(EXISTS "${FREETYPE_DLL}")
        add_custom_command(TARGET wenyi POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy_if_different
                  "${FREETYPE_DLL}"
                  "$<TARGET_FILE_DIR:wenyi>/libfreetype-6.dll")
      endif()
    endif()
  endif()
endif()

if(WY_USE_SYSTEM_HARFBUZZ)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(HARFBUZZ QUIET harfbuzz)
  endif()
  if(HARFBUZZ_FOUND)
    target_include_directories(wenyi SYSTEM PRIVATE ${HARFBUZZ_INCLUDE_DIRS})
    target_compile_definitions(wenyi PRIVATE WY_HAVE_HARFBUZZ=1)
    if(WIN32 AND MINGW)
      pkg_get_variable(HARFBUZZ_LIBDIR harfbuzz libdir)
      get_filename_component(HARFBUZZ_PREFIX "${HARFBUZZ_LIBDIR}/.." ABSOLUTE)
      set(HARFBUZZ_DLL "${HARFBUZZ_PREFIX}/bin/libharfbuzz-0.dll")
      if(EXISTS "${HARFBUZZ_DLL}")
        add_custom_command(TARGET wenyi POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy_if_different
                  "${HARFBUZZ_DLL}"
                  "$<TARGET_FILE_DIR:wenyi>/libharfbuzz-0.dll")
      endif()
    endif()
  endif()
endif()

if(MINGW AND WY_BUILD_SHARED)
  # Keep the shared library self-contained for GCC runtime bits.
  target_link_options(wenyi PRIVATE -static-libgcc -static-libstdc++ -static)
endif()

# In-tree tests and examples keep access to the separate diagnostics tier through
# the opt-in umbrella include. The installed app ABI still counts only the 201 app
# symbols; diagnostics remain a separate tier. The C++ client is the only
# high-level client; Python/Go bindings were removed.
add_compile_definitions(WY_ENABLE_DIAGNOSTICS=1)

if(WY_BUILD_TESTS)
  enable_testing()
  add_executable(wenyi_tests tests/unit/test_core.cpp)
  target_link_libraries(wenyi_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_core COMMAND wenyi_tests)

  add_executable(wenyi_font_weight_tests tests/unit/test_font_weight.cpp)
  target_link_libraries(wenyi_font_weight_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_font_weight_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  target_compile_definitions(wenyi_font_weight_tests PRIVATE
    WY_TEST_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
  if(MSVC)
    target_compile_options(wenyi_font_weight_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_font_weight_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_font_weight COMMAND wenyi_font_weight_tests)

  add_executable(wenyi_term_tests term/tests/term_test.cpp)
  target_link_libraries(wenyi_term_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_term_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_term_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_term_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_term COMMAND wenyi_term_tests)

  add_executable(wenyi_term_golden_tests term/tests/term_golden.cpp)
  target_link_libraries(wenyi_term_golden_tests PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_term_golden_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_term_golden_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_term_golden
    COMMAND wenyi_term_golden_tests
      "${CMAKE_CURRENT_SOURCE_DIR}/term/tests/baseline/term_160x64.rgba")
  set_tests_properties(wenyi_term_golden PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(wenyi_term_fuzz_smoke_tests term/tests/term_fuzz_smoke.cpp)
  target_link_libraries(wenyi_term_fuzz_smoke_tests PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_term_fuzz_smoke_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_term_fuzz_smoke_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_term_fuzz_smoke COMMAND wenyi_term_fuzz_smoke_tests)

  add_executable(wenyi_view3d_tests view3d/tests/view3d_test.cpp)
  target_link_libraries(wenyi_view3d_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_view3d_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_view3d_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_view3d_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_view3d COMMAND wenyi_view3d_tests)

  add_executable(wenyi_view3d_golden_tests view3d/tests/view3d_golden.cpp)
  target_link_libraries(wenyi_view3d_golden_tests PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_view3d_golden_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_view3d_golden_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_view3d_golden
    COMMAND wenyi_view3d_golden_tests
      "${CMAKE_CURRENT_SOURCE_DIR}/view3d/tests/baseline/view3d_320x240.rgba")
  set_tests_properties(wenyi_view3d_golden PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

  # Test-only external media core fixture implementing wenyi_media_core.h.
  # It is dynamically loaded by the MediaView loader and is never linked into
  # libwenyi or any other product target.
  add_library(wenyi_media_core_fixture SHARED media/tests/media_core_fixture.cpp)
  target_include_directories(wenyi_media_core_fixture PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_definitions(wenyi_media_core_fixture PRIVATE
    WY_MEDIA_CORE_IMPLEMENTATION=1)
  target_compile_features(wenyi_media_core_fixture PRIVATE cxx_std_${WY_CXX_STANDARD})
  set_target_properties(wenyi_media_core_fixture PROPERTIES
    CXX_EXTENSIONS OFF
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)
  add_library(wenyi_media_core_bad_abi SHARED media/tests/media_core_fixture.cpp)
  target_include_directories(wenyi_media_core_bad_abi PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_definitions(wenyi_media_core_bad_abi PRIVATE
    WY_MEDIA_CORE_IMPLEMENTATION=1 WY_MEDIA_TEST_BAD_ABI=1)
  target_compile_features(wenyi_media_core_bad_abi PRIVATE cxx_std_${WY_CXX_STANDARD})
  set_target_properties(wenyi_media_core_bad_abi PROPERTIES
    CXX_EXTENSIONS OFF
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)

  add_executable(wenyi_media_tests media/tests/media_test.cpp)
  target_link_libraries(wenyi_media_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_media_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  target_compile_definitions(wenyi_media_tests PRIVATE
    WY_MEDIA_TEST_CORE_PATH="$<TARGET_FILE:wenyi_media_core_fixture>"
    WY_MEDIA_TEST_CORE_BAD_ABI_PATH="$<TARGET_FILE:wenyi_media_core_bad_abi>")
  add_dependencies(wenyi_media_tests wenyi_media_core_fixture wenyi_media_core_bad_abi)
  if(MSVC)
    target_compile_options(wenyi_media_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_media_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_media COMMAND wenyi_media_tests)

  add_executable(wenyi_media_golden_tests media/tests/media_golden.cpp)
  target_link_libraries(wenyi_media_golden_tests PRIVATE wenyi::wenyi)
  target_compile_definitions(wenyi_media_golden_tests PRIVATE
    WY_MEDIA_TEST_CORE_PATH="$<TARGET_FILE:wenyi_media_core_fixture>")
  add_dependencies(wenyi_media_golden_tests wenyi_media_core_fixture)
  if(MSVC)
    target_compile_options(wenyi_media_golden_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_media_golden_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_media_golden
    COMMAND wenyi_media_golden_tests
      "${CMAKE_CURRENT_SOURCE_DIR}/media/tests/baseline/media_320x200.rgba")
  set_tests_properties(wenyi_media_golden PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

  if(WIN32)
    set(WY_MEDIA_CORE_DEFAULT_FILENAME "wenyi_media_core.dll")
  elseif(APPLE)
    set(WY_MEDIA_CORE_DEFAULT_FILENAME "libwenyi_media_core.dylib")
  else()
    set(WY_MEDIA_CORE_DEFAULT_FILENAME "libwenyi_media_core.so")
  endif()
  function(wenyi_probe_copy_media_core target)
    add_dependencies(${target} wenyi_media_core_fixture)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:wenyi_media_core_fixture>"
        "$<TARGET_FILE_DIR:${target}>/${WY_MEDIA_CORE_DEFAULT_FILENAME}")
  endfunction()

  # Default discovery test: runs in its own process with no WENYI_MEDIA_CORE
  # override and the fixture copied next to the executable under the platform
  # default library name (bare-soname dlopen path on Android/macOS/Linux).
  add_executable(wenyi_media_loader_tests media/tests/media_loader_test.cpp)
  target_link_libraries(wenyi_media_loader_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_media_loader_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_media_loader_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_media_loader_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  wenyi_probe_copy_media_core(wenyi_media_loader_tests)
  add_test(NAME wenyi_media_loader COMMAND wenyi_media_loader_tests)

  # Public-API local E2E probe for View3D type 26 and MediaView type 29. The
  # headless software run is deterministic and CI/no-display safe; real-window
  # GPU/software runs are executed manually per platform and documented.
  add_executable(wenyi_e2e_probe
    tests/e2e/e2e_probe.cpp
    tests/e2e/e2e_scene.cpp)
  target_link_libraries(wenyi_e2e_probe PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_e2e_probe PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/e2e)
  target_compile_features(wenyi_e2e_probe PRIVATE cxx_std_17)
  if(MSVC)
    target_compile_options(wenyi_e2e_probe PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_e2e_probe PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  wenyi_probe_copy_media_core(wenyi_e2e_probe)
  add_test(NAME wenyi_e2e_probe_headless
    COMMAND wenyi_e2e_probe --headless --renderer=software)

  add_executable(wenyi_backend_tests tests/unit/test_backend.cpp)
  target_link_libraries(wenyi_backend_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_backend_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_backend_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_backend_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_backend COMMAND wenyi_backend_tests)

  add_executable(wenyi_backend_capability_tests tests/render/backend_capability_conformance.cpp)
  target_link_libraries(wenyi_backend_capability_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_backend_capability_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(WY_GPU_ENABLED)
    target_include_directories(wenyi_backend_capability_tests PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_compile_definitions(wenyi_backend_capability_tests PRIVATE WY_HAVE_SDL3=1)
  endif()
  if(MSVC)
    target_compile_options(wenyi_backend_capability_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_backend_capability_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_backend_capability COMMAND wenyi_backend_capability_tests)
  add_test(NAME wenyi_backend_capability_d3d12 COMMAND wenyi_backend_capability_tests d3d12)
  set_tests_properties(wenyi_backend_capability PROPERTIES SKIP_RETURN_CODE 77)
  set_tests_properties(wenyi_backend_capability_d3d12 PROPERTIES SKIP_RETURN_CODE 77)

  add_executable(wenyi_platform_adapter_tests tests/platform/platform_adapter_test.cpp)
  target_link_libraries(wenyi_platform_adapter_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_platform_adapter_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(WY_GPU_ENABLED)
    target_include_directories(wenyi_platform_adapter_tests PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_compile_definitions(wenyi_platform_adapter_tests PRIVATE WY_HAVE_SDL3=1)
  endif()
  if(MSVC)
    target_compile_options(wenyi_platform_adapter_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_platform_adapter_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_platform_adapter COMMAND wenyi_platform_adapter_tests)
  set_tests_properties(wenyi_platform_adapter PROPERTIES SKIP_RETURN_CODE 77)

  add_executable(wenyi_c_platform_adapter_tests tests/platform/c_platform_adapter_test.cpp)
  target_link_libraries(wenyi_c_platform_adapter_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_c_platform_adapter_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(WY_GPU_ENABLED)
    target_include_directories(wenyi_c_platform_adapter_tests PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_compile_definitions(wenyi_c_platform_adapter_tests PRIVATE WY_HAVE_SDL3=1)
  endif()
  if(MSVC)
    target_compile_options(wenyi_c_platform_adapter_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_c_platform_adapter_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_c_platform_adapter_fake COMMAND wenyi_c_platform_adapter_tests --fake-only)
  add_test(NAME wenyi_c_platform_adapter COMMAND wenyi_c_platform_adapter_tests)
  set_tests_properties(wenyi_c_platform_adapter PROPERTIES SKIP_RETURN_CODE 77)

  add_executable(wenyi_window_tests tests/platform/window_test.cpp)
  target_link_libraries(wenyi_window_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_window_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  target_compile_definitions(wenyi_window_tests PRIVATE
    WY_TEST_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
    WY_TEST_SYSTEM_FONT="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/NotoEmoji-Corpus.ttf")
  if(MSVC)
    target_compile_options(wenyi_window_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_window_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_window_contract COMMAND wenyi_window_tests --fake-only)
  add_test(NAME wenyi_window_two COMMAND wenyi_window_tests)
  set_tests_properties(wenyi_window_two PROPERTIES SKIP_RETURN_CODE 77)

  add_executable(wenyi_multiwindow_tests tests/platform/multiwindow_test.cpp)
  target_link_libraries(wenyi_multiwindow_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_multiwindow_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  target_compile_definitions(wenyi_multiwindow_tests PRIVATE
    WY_TEST_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
  if(MSVC)
    target_compile_options(wenyi_multiwindow_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_multiwindow_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_multiwindow COMMAND wenyi_multiwindow_tests)

  add_executable(wenyi_zoom_scale_tests tests/platform/zoom_scale_test.cpp)
  target_link_libraries(wenyi_zoom_scale_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_zoom_scale_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_zoom_scale_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_zoom_scale_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_zoom_scale COMMAND wenyi_zoom_scale_tests)

  add_executable(wenyi_a11y_bridge_tests tests/platform/a11y_bridge_test.cpp)
  target_link_libraries(wenyi_a11y_bridge_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_a11y_bridge_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_a11y_bridge_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_a11y_bridge_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_a11y_bridge COMMAND wenyi_a11y_bridge_tests)

  add_executable(wenyi_platform_services_tests tests/platform/platform_services_test.cpp)
  target_link_libraries(wenyi_platform_services_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_platform_services_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(WIN32)
    target_link_libraries(wenyi_platform_services_tests PRIVATE user32)
  endif()
  if(MSVC)
    target_compile_options(wenyi_platform_services_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_platform_services_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_platform_services_fake
    COMMAND wenyi_platform_services_tests --fake-only)
  if(WIN32)
    add_test(NAME wenyi_platform_services COMMAND wenyi_platform_services_tests)
    set_tests_properties(wenyi_platform_services PROPERTIES
      SKIP_RETURN_CODE 77 TIMEOUT 120)
  endif()

  if(WIN32)
    add_executable(wenyi_windows_theme_font
      tests/platform/windows_theme_font_test.cpp)
    target_link_libraries(wenyi_windows_theme_font PRIVATE wenyi::wenyi user32)
    target_compile_definitions(wenyi_windows_theme_font PRIVATE
      WY_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
    if(MSVC)
      target_compile_options(wenyi_windows_theme_font PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_windows_theme_font PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_windows_theme_font COMMAND wenyi_windows_theme_font)
    set_tests_properties(wenyi_windows_theme_font PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)

    add_executable(wenyi_windows_compat_matrix
      tests/platform/windows_compat_matrix_test.cpp)
    target_link_libraries(wenyi_windows_compat_matrix PRIVATE wenyi::wenyi)
    target_include_directories(wenyi_windows_compat_matrix PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_compile_definitions(wenyi_windows_compat_matrix PRIVATE
      WY_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
    if(MSVC)
      target_compile_options(wenyi_windows_compat_matrix PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_windows_compat_matrix PRIVATE
        -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_windows_compat_matrix
      COMMAND wenyi_windows_compat_matrix
        --out "${CMAKE_BINARY_DIR}/compat/windows_compat_matrix.json")
    set_tests_properties(wenyi_windows_compat_matrix PROPERTIES
      SKIP_RETURN_CODE 77 TIMEOUT 60)

    add_executable(wenyi_windows_window_lifecycle
      tests/platform/windows_window_lifecycle_test.cpp)
    target_link_libraries(wenyi_windows_window_lifecycle PRIVATE wenyi::wenyi user32)
    target_include_directories(wenyi_windows_window_lifecycle PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    if(MSVC)
      target_compile_options(wenyi_windows_window_lifecycle PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_windows_window_lifecycle PRIVATE
        -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_windows_window_lifecycle
      COMMAND wenyi_windows_window_lifecycle)
    set_tests_properties(wenyi_windows_window_lifecycle PROPERTIES
      SKIP_RETURN_CODE 77 TIMEOUT 60)

    add_executable(wenyi_windows_custom_chrome
      tests/platform/windows_custom_chrome_test.cpp)
    target_link_libraries(wenyi_windows_custom_chrome PRIVATE wenyi::wenyi user32 dwmapi)
    target_include_directories(wenyi_windows_custom_chrome PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    if(MSVC)
      target_compile_options(wenyi_windows_custom_chrome PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_windows_custom_chrome PRIVATE
        -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_windows_custom_chrome
      COMMAND wenyi_windows_custom_chrome)
    set_tests_properties(wenyi_windows_custom_chrome PROPERTIES
      SKIP_RETURN_CODE 77 TIMEOUT 60)

    if(WY_GPU_ENABLED)
      add_executable(wenyi_windows_input tests/platform/windows_input_test.cpp)
      target_link_libraries(wenyi_windows_input PRIVATE wenyi::wenyi)
      target_include_directories(wenyi_windows_input PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
      target_compile_definitions(wenyi_windows_input PRIVATE WY_HAVE_SDL3=1)
      if(MSVC)
        target_compile_options(wenyi_windows_input PRIVATE /W4 /permissive-)
      else()
        target_compile_options(wenyi_windows_input PRIVATE -Wall -Wextra -Wpedantic)
      endif()
      add_test(NAME wenyi_windows_input COMMAND wenyi_windows_input)
      set_tests_properties(wenyi_windows_input PROPERTIES
        SKIP_RETURN_CODE 77 TIMEOUT 60)
    endif()
  endif()

  add_executable(wenyi_c_adapter_tests tests/adapters/c_adapter_test.cpp)
  target_link_libraries(wenyi_c_adapter_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_c_adapter_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_c_adapter_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_c_adapter_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_c_adapter COMMAND wenyi_c_adapter_tests)

  add_executable(wenyi_c_render_backend_tests tests/adapters/c_render_backend_test.cpp)
  target_link_libraries(wenyi_c_render_backend_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_c_render_backend_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_c_render_backend_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_c_render_backend_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_c_render_backend_contract COMMAND wenyi_c_render_backend_tests)

  add_executable(wenyi_present_mode_contract_tests
    tests/adapters/present_mode_contract_test.cpp)
  target_link_libraries(wenyi_present_mode_contract_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_present_mode_contract_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_present_mode_contract_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_present_mode_contract_tests
      PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_present_mode_contract COMMAND wenyi_present_mode_contract_tests)

  add_executable(wenyi_stroke_join_tests tests/render/stroke_join_test.cpp)
  target_link_libraries(wenyi_stroke_join_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_stroke_join_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_stroke_join_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_stroke_join_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_stroke_join COMMAND wenyi_stroke_join_tests)

  add_executable(wenyi_software_renderer_tests tests/render/software_renderer_test.cpp)
  target_link_libraries(wenyi_software_renderer_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_software_renderer_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_software_renderer_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_software_renderer_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_software_renderer COMMAND wenyi_software_renderer_tests)

  add_executable(wenyi_software_clip_tests tests/render/software_clip_test.cpp)
  target_link_libraries(wenyi_software_clip_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_software_clip_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_software_clip_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_software_clip_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_software_clip COMMAND wenyi_software_clip_tests)

  add_executable(wenyi_startup_tests tests/unit/test_startup.cpp)
  target_link_libraries(wenyi_startup_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_startup_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_startup_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_startup_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_startup COMMAND wenyi_startup_tests)

  add_executable(wenyi_app_runtime_tests tests/app/app_runtime_test.cpp)
  target_link_libraries(wenyi_app_runtime_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_app_runtime_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_app_runtime_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_app_runtime_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_app_runtime COMMAND wenyi_app_runtime_tests)

  add_executable(wenyi_diagnostics_tests tests/unit/test_diagnostics.cpp)
  target_link_libraries(wenyi_diagnostics_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_diagnostics_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_diagnostics_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_diagnostics_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_diagnostics COMMAND wenyi_diagnostics_tests)

  add_executable(wenyi_debug_control_tests tests/unit/test_debug_control.cpp)
  target_link_libraries(wenyi_debug_control_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_debug_control_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_debug_control_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_debug_control_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_debug_control COMMAND wenyi_debug_control_tests)

  add_executable(wenyi_performance_history_tests tests/unit/test_performance_history.cpp)
  target_link_libraries(wenyi_performance_history_tests PRIVATE wenyi::wenyi wenyi::client)
  target_include_directories(wenyi_performance_history_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_performance_history_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_performance_history_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_performance_history COMMAND wenyi_performance_history_tests)

  add_executable(wenyi_app_window_tests tests/app/app_window_message_test.cpp)
  target_link_libraries(wenyi_app_window_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_app_window_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_app_window_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_app_window_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_app_window COMMAND wenyi_app_window_tests)

  add_executable(wenyi_app_semantics_tests tests/app/app_semantics_test.cpp)
  target_link_libraries(wenyi_app_semantics_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_app_semantics_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_app_semantics_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_app_semantics_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_app_semantics COMMAND wenyi_app_semantics_tests)

  add_executable(wenyi_app_residual_tests tests/app/app_residual_test.cpp)
  target_link_libraries(wenyi_app_residual_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_app_residual_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_app_residual_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_app_residual_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_app_residual COMMAND wenyi_app_residual_tests)

  if(WIN32)
    add_executable(wenyi_app_real_window_scene_tests
      tests/app/app_real_window_scene_test.cpp)
    target_link_libraries(wenyi_app_real_window_scene_tests PRIVATE wenyi::wenyi user32)
    target_include_directories(wenyi_app_real_window_scene_tests PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/src
      ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    if(MSVC)
      target_compile_options(wenyi_app_real_window_scene_tests PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_app_real_window_scene_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_app_real_window_scene
      COMMAND wenyi_app_real_window_scene_tests)
    set_tests_properties(wenyi_app_real_window_scene PROPERTIES
      SKIP_RETURN_CODE 77 TIMEOUT 60)
  endif()

  add_executable(wenyi_output_color_space_tests tests/unit/test_output_color_space.cpp)
  target_link_libraries(wenyi_output_color_space_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_output_color_space_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_output_color_space_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_output_color_space_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_output_color_space COMMAND wenyi_output_color_space_tests)

  add_executable(wenyi_ime_candidates_tests tests/unit/test_ime_candidates.cpp)
  target_link_libraries(wenyi_ime_candidates_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_ime_candidates_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_ime_candidates_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_ime_candidates_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_ime_candidates COMMAND wenyi_ime_candidates_tests)

  add_executable(wenyi_abi_tests tests/unit/test_abi.cpp)
  target_link_libraries(wenyi_abi_tests PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_abi_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_abi_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_abi_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_abi COMMAND wenyi_abi_tests)

  add_executable(wenyi_cabi_slice1 tests/cabi/test_cabi_slice1.cpp)
  target_link_libraries(wenyi_cabi_slice1 PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_cabi_slice1 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_cabi_slice1 PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_cabi_slice1 PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_cabi_slice1 COMMAND wenyi_cabi_slice1)

  add_executable(wenyi_cabi_types tests/cabi/test_cabi_types.cpp)
  target_link_libraries(wenyi_cabi_types PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_cabi_types PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_cabi_types PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_cabi_types PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_cabi_types COMMAND wenyi_cabi_types)

  add_executable(wenyi_cabi_composite_oom tests/cabi/test_composite_oom.cpp)
  target_link_libraries(wenyi_cabi_composite_oom PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_cabi_composite_oom PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_cabi_composite_oom PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_cabi_composite_oom PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  # This test supplies global fault-injecting operator new/delete. Clang's
  # static TSan C++ runtime whole-archives its own strong new/delete
  # interceptors, so link this one TSan target against the shared runtime
  # instead; the executable's replacement operators remain active and the
  # fault-injection assertions run unchanged under TSan.
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
     (CMAKE_CXX_FLAGS MATCHES "sanitize=thread" OR CMAKE_EXE_LINKER_FLAGS MATCHES "sanitize=thread"))
    execute_process(
      COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=libclang_rt.tsan-${CMAKE_SYSTEM_PROCESSOR}.so
      OUTPUT_VARIABLE WY_TSAN_SHARED_RUNTIME
      OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT EXISTS "${WY_TSAN_SHARED_RUNTIME}")
      message(FATAL_ERROR "shared Clang TSan runtime not found for wenyi_cabi_composite_oom: ${WY_TSAN_SHARED_RUNTIME}")
    endif()
    get_filename_component(WY_TSAN_RUNTIME_DIR "${WY_TSAN_SHARED_RUNTIME}" DIRECTORY)
    target_link_options(wenyi_cabi_composite_oom PRIVATE
      -shared-libsan "-Wl,-rpath,${WY_TSAN_RUNTIME_DIR}")
  endif()
  add_test(NAME wenyi_cabi_composite_oom COMMAND wenyi_cabi_composite_oom)

  add_executable(wenyi_cabi_selection tests/cabi/test_cabi_selection.cpp)
  target_link_libraries(wenyi_cabi_selection PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_cabi_selection PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_cabi_selection PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_cabi_selection PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_cabi_selection COMMAND wenyi_cabi_selection)

  add_executable(wenyi_cabi_animation tests/cabi/test_cabi_animation.cpp)
  target_link_libraries(wenyi_cabi_animation PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_cabi_animation PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_cabi_animation PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_cabi_animation PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_cabi_animation COMMAND wenyi_cabi_animation)

  add_executable(wenyi_cabi_registry tests/cabi/test_cabi_registry.cpp)
  target_link_libraries(wenyi_cabi_registry PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_cabi_registry PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_cabi_registry PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_cabi_registry PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_cabi_registry COMMAND wenyi_cabi_registry)

  add_executable(wenyi_cabi_communication tests/cabi/test_cabi_communication.cpp)
  target_link_libraries(wenyi_cabi_communication PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_cabi_communication PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  if(MSVC)
    target_compile_options(wenyi_cabi_communication PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_cabi_communication PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_cabi_communication COMMAND wenyi_cabi_communication)

  add_executable(wenyi_cabi_conformance tests/cabi/test_cabi_conformance.cpp)
  target_link_libraries(wenyi_cabi_conformance PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_cabi_conformance PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  target_compile_definitions(wenyi_cabi_conformance PRIVATE
    WY_MEDIA_TEST_CORE_PATH="$<TARGET_FILE:wenyi_media_core_fixture>")
  add_dependencies(wenyi_cabi_conformance wenyi_media_core_fixture)
  if(MSVC)
    target_compile_options(wenyi_cabi_conformance PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_cabi_conformance PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_cabi_conformance
    COMMAND wenyi_cabi_conformance "${CMAKE_BINARY_DIR}/cabi_conformance_trace.jsonl")

  add_executable(wenyi_api_symbols tests/abi/api_symbols.cpp)
  target_link_libraries(wenyi_api_symbols PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_api_symbols PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_api_symbols PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_api_symbols COMMAND wenyi_api_symbols)

  # Compile and link a strict C99 consumer against the final 201 app surface.
  enable_language(C)
  add_executable(wenyi_c_header_c99 tests/cabi/c_header_c99.c)
  target_link_libraries(wenyi_c_header_c99 PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_c_header_c99 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  set_target_properties(wenyi_c_header_c99 PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(wenyi_c_header_c99 PRIVATE /W4)
  else()
    target_compile_options(wenyi_c_header_c99 PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_c_header_c99 COMMAND wenyi_c_header_c99)

  add_executable(wenyi_golden_tests tests/golden/test_golden.cpp)
  target_link_libraries(wenyi_golden_tests PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_golden_tests PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_golden_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  add_executable(wenyi_render_regressions tests/golden/render_regressions.cpp)
  target_link_libraries(wenyi_render_regressions PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_render_regressions PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_render_regressions PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_render_regressions COMMAND wenyi_render_regressions)

  add_executable(wenyi_chromium_parity_scene tests/golden/chromium_parity_scene.cpp)
  target_link_libraries(wenyi_chromium_parity_scene PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_chromium_parity_scene PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_chromium_parity_scene PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  add_executable(wenyi_chromium_capabilities_scene
    tests/golden/chromium_capabilities_scene.cpp)
  target_link_libraries(wenyi_chromium_capabilities_scene PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_chromium_capabilities_scene PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_chromium_capabilities_scene PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(NOT FREETYPE_FOUND)
    # The bundled stb text fallback uses a separate golden baseline; this also
    # covers MSVC ASan where MSYS2 UCRT import libraries are not link-compatible.
    set(WY_GOLDEN_BASELINE "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/baseline/golden_640x480_msvc.rgba")
  else()
    set(WY_GOLDEN_BASELINE "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/baseline/golden_640x480.rgba")
  endif()
  add_test(NAME wenyi_golden
    COMMAND wenyi_golden_tests "${WY_GOLDEN_BASELINE}")
  set_tests_properties(wenyi_golden PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(wenyi_fuzz_smoke tests/fuzz/fuzz_smoke.cpp tests/fuzz/fuzz_events.cpp)
  target_link_libraries(wenyi_fuzz_smoke PRIVATE wenyi::wenyi)
  if(MSVC)
    target_compile_options(wenyi_fuzz_smoke PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_fuzz_smoke PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_fuzz_smoke COMMAND wenyi_fuzz_smoke)

  add_executable(wenyi_overlay_fuzz_smoke tests/fuzz/fuzz_overlay.cpp)
  target_link_libraries(wenyi_overlay_fuzz_smoke PRIVATE wenyi::wenyi)
  target_compile_definitions(wenyi_overlay_fuzz_smoke PRIVATE WY_FUZZ_STANDALONE_MAIN=1)
  if(MSVC)
    target_compile_options(wenyi_overlay_fuzz_smoke PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_overlay_fuzz_smoke PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME wenyi_overlay_fuzz_smoke COMMAND wenyi_overlay_fuzz_smoke)

  # Thin C++ client lane: wrapper/framework tests and the static boundary gate
  # run in the root build without changing the client project.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/clients/cpp/tests/client_tests.cpp")
    add_executable(wenyi_cpp_client_tests clients/cpp/tests/client_tests.cpp)
    target_link_libraries(wenyi_cpp_client_tests PRIVATE wenyi::client)
    target_compile_definitions(wenyi_cpp_client_tests PRIVATE
      WY_MEDIA_TEST_CORE_PATH="$<TARGET_FILE:wenyi_media_core_fixture>")
    add_dependencies(wenyi_cpp_client_tests wenyi_media_core_fixture)
    set_target_properties(wenyi_cpp_client_tests PROPERTIES
      CXX_STANDARD 17
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF)
    if(MSVC)
      target_compile_options(wenyi_cpp_client_tests PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_cpp_client_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_cpp_client COMMAND wenyi_cpp_client_tests)
    add_test(NAME wenyi_cpp_client_boundary
      COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/clients/cpp/tests/check_boundary.cmake")

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/clients/cpp/tests/client_visual_tests.cpp")
      add_executable(wenyi_cpp_client_visual_tests
        clients/cpp/tests/client_visual_tests.cpp)
      target_link_libraries(wenyi_cpp_client_visual_tests PRIVATE wenyi::client)
      set_target_properties(wenyi_cpp_client_visual_tests PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
      if(MSVC)
        target_compile_options(wenyi_cpp_client_visual_tests PRIVATE /W4 /permissive-)
      else()
        target_compile_options(wenyi_cpp_client_visual_tests PRIVATE -Wall -Wextra -Wpedantic)
      endif()
      add_test(NAME wenyi_cpp_client_visual COMMAND wenyi_cpp_client_visual_tests)
    endif()
  endif()

  if(WIN32)
    add_executable(wenyi_a11y_win32_tests tests/platform/a11y_win32_test.cpp)
    target_link_libraries(wenyi_a11y_win32_tests PRIVATE
      wenyi::wenyi uiautomationcore comctl32 ole32 oleaut32 user32 uuid)
    target_include_directories(wenyi_a11y_win32_tests PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    if(NOT MSVC)
      target_compile_options(wenyi_a11y_win32_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_a11y_win32 COMMAND wenyi_a11y_win32_tests)
    set_tests_properties(wenyi_a11y_win32 PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(wenyi_windows_uia tests/platform/windows_uia_test.cpp)
    target_link_libraries(wenyi_windows_uia PRIVATE
      wenyi::wenyi uiautomationcore comctl32 ole32 oleaut32 user32 uuid)
    if(MSVC)
      target_compile_options(wenyi_windows_uia PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_windows_uia PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_windows_uia COMMAND wenyi_windows_uia)
    set_tests_properties(wenyi_windows_uia PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)

    add_executable(wenyi_inspector_pipe_tests tests/platform/inspector_pipe_test.cpp)
    target_link_libraries(wenyi_inspector_pipe_tests PRIVATE wenyi::wenyi)
    if(NOT MSVC)
      target_compile_options(wenyi_inspector_pipe_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_inspector_pipe COMMAND wenyi_inspector_pipe_tests)
    set_tests_properties(wenyi_inspector_pipe PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(wenyi_inspector_flow_tests tests/platform/inspector_flow_test.cpp)
    target_link_libraries(wenyi_inspector_flow_tests PRIVATE
      wenyi::wenyi wenyi_inspector_client)
    add_dependencies(wenyi_inspector_flow_tests wenyi_inspector_gui wenyi_inspector_console)
    target_compile_definitions(wenyi_inspector_flow_tests PRIVATE
      WY_INSPECTOR_GUI_PATH="$<TARGET_FILE:wenyi_inspector_gui>"
      WY_INSPECTOR_CONSOLE_PATH="$<TARGET_FILE:wenyi_inspector_console>")
    if(MSVC)
      target_compile_options(wenyi_inspector_flow_tests PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_inspector_flow_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_inspector_flow COMMAND wenyi_inspector_flow_tests)
    set_tests_properties(wenyi_inspector_flow PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)

    add_test(NAME wenyi_debug_cli COMMAND wenyi_debug_cli --selftest
      --out "${CMAKE_BINARY_DIR}/wenyi_debug_selftest")
    set_tests_properties(wenyi_debug_cli PROPERTIES TIMEOUT 180)
    add_test(NAME wenyi_debug_crash_selftest COMMAND wenyi_debug_cli --crash-selftest
      --out "${CMAKE_BINARY_DIR}/wenyi_debug_crash_selftest")
    set_tests_properties(wenyi_debug_crash_selftest PROPERTIES TIMEOUT 120)

    # W6 tooling: first-class local stdio MCP bridge tests. The target drives
    # the external wenyi-mcp binary, the AI CLI and the human inspector over
    # local stdio/named pipes and checks parity plus ABI isolation.
    add_executable(wenyi_mcp_tests tests/platform/mcp_stdio_test.cpp)
    target_link_libraries(wenyi_mcp_tests PRIVATE
      wenyi::wenyi wenyi_inspector_client wenyi_mcp_json)
    target_compile_definitions(wenyi_mcp_tests PRIVATE
      WY_MCP_CLI_PATH="$<TARGET_FILE:wenyi_mcp_cli>"
      WY_DEBUG_CLI_PATH="$<TARGET_FILE:wenyi_debug_cli>"
      WY_INSPECTOR_CONSOLE_PATH="$<TARGET_FILE:wenyi_inspector_console>"
      WY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(MSVC)
      target_compile_options(wenyi_mcp_tests PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_mcp_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_dependencies(wenyi_mcp_tests
      wenyi_mcp_cli wenyi_debug_cli wenyi_inspector_console)
    add_test(NAME wenyi_mcp
      COMMAND wenyi_mcp_tests --out "${CMAKE_BINARY_DIR}/mcp_smoke")
    set_tests_properties(wenyi_mcp PROPERTIES TIMEOUT 240)

    add_executable(wenyi_font_corpus_tests tests/platform/windows_font_corpus.cpp)
    target_link_libraries(wenyi_font_corpus_tests PRIVATE wenyi::wenyi bcrypt)
    target_compile_definitions(wenyi_font_corpus_tests PRIVATE
      WY_FONT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
    if(MSVC)
      target_compile_options(wenyi_font_corpus_tests PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_font_corpus_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_windows_font_corpus
      COMMAND wenyi_font_corpus_tests
        --out "${CMAKE_CURRENT_SOURCE_DIR}/build/debug/font_corpus")
    add_test(NAME wenyi_windows_font_corpus_installed
      COMMAND wenyi_font_corpus_tests --installed
        --out "${CMAKE_CURRENT_SOURCE_DIR}/build/debug/font_corpus_installed")
    set_tests_properties(wenyi_windows_font_corpus wenyi_windows_font_corpus_installed
      PROPERTIES
      SKIP_RETURN_CODE 77 TIMEOUT 120
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  endif()

  find_package(Python3 QUIET COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME wenyi_spdx
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_spdx.py")
    add_test(NAME wenyi_bundled_fonts
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_bundled_fonts.py")
    if(WIN32 AND TARGET wenyi_font_corpus_tests)
      add_test(NAME wenyi_windows_font_corpus_deterministic
        COMMAND ${Python3_EXECUTABLE}
          "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_font_corpus_determinism.py"
          --exe "$<TARGET_FILE:wenyi_font_corpus_tests>"
          --out-root "${CMAKE_BINARY_DIR}/font-corpus-determinism")
      set_tests_properties(wenyi_windows_font_corpus_deterministic PROPERTIES
        SKIP_RETURN_CODE 77 TIMEOUT 180)
    endif()
    add_test(NAME wenyi_public_headers
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_public_headers.py")
    add_test(NAME wenyi_cabi_contract
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_cabi_contract.py")
    add_test(NAME wenyi_cabi_registry_drift
      COMMAND ${Python3_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_component_registry_drift.py")
    add_test(NAME wenyi_runtime_dependencies
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_runtime_dependencies.py")
    add_test(NAME wenyi_media_core_isolation
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_media_core_isolation.py")
    add_test(NAME wenyi_architecture
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_architecture.py")

    add_test(NAME wenyi_shader_assets

      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_shader_assets.py")

    set_tests_properties(wenyi_shader_assets PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME wenyi_acceptance_matrix
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_acceptance.py")

    add_test(NAME wenyi_demo_isolation

      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_demo_isolation.py")
    add_test(NAME wenyi_demo_api_coverage
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_demo_api_coverage.py")
    add_test(NAME wenyi_official_ui_conformance
      COMMAND ${Python3_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_official_ui_conformance.py")
    if(WIN32)
      add_test(NAME wenyi_windows_package
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_windows_package.py"
          --build-dir "${CMAKE_BINARY_DIR}"
          --work-dir "${CMAKE_BINARY_DIR}/package-check")
      set_tests_properties(wenyi_windows_package PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
    endif()
    add_test(NAME wenyi_chromium_reference
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_chromium_reference.py"
              --baseline "${WY_GOLDEN_BASELINE}")
    if(FREETYPE_FOUND)
      set(WY_CHROMIUM_PARITY_TEXT_BACKEND "freetype")
    else()
      set(WY_CHROMIUM_PARITY_TEXT_BACKEND "stb-fallback")
    endif()
    add_test(NAME wenyi_chromium_parity
      COMMAND ${Python3_EXECUTABLE}
              "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_chromium_parity_scene.py"
              --exe "$<TARGET_FILE:wenyi_chromium_parity_scene>"
              --reference "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/reference/chromium_parity_640x480.png"
              --scene "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/chromium_parity_scene.html"
              --regions "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/chromium_regions.json"
              --text-backend "${WY_CHROMIUM_PARITY_TEXT_BACKEND}"
              --work-dir "${CMAKE_BINARY_DIR}/chromium-parity")
    add_test(NAME wenyi_chromium_capabilities
      COMMAND ${Python3_EXECUTABLE}
              "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_chromium_capabilities_scene.py"
              --exe "$<TARGET_FILE:wenyi_chromium_capabilities_scene>"
              --reference "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/reference/chromium_capabilities_640x480.png"
              --scene "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/chromium_capabilities_scene.html"
              --regions "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/chromium_regions.json"
              --text-backend "${WY_CHROMIUM_PARITY_TEXT_BACKEND}"
              --work-dir "${CMAKE_BINARY_DIR}/chromium-capabilities")
  endif()

  if(WY_ENABLE_API_FREEZE)
    add_executable(wenyi_layout_probe tests/abi/layout_probe.cpp)
    target_link_libraries(wenyi_layout_probe PRIVATE wenyi::wenyi)
    if(NOT MSVC)
      target_compile_options(wenyi_layout_probe PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(Python3_Interpreter_FOUND)
      add_test(NAME wenyi_api_freeze
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_api_freeze.py"
                --root "${CMAKE_CURRENT_SOURCE_DIR}"
                --layout-probe "$<TARGET_FILE:wenyi_layout_probe>")
      add_test(NAME wenyi_api_freeze_32
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_layout_32.py")
      set_tests_properties(wenyi_api_freeze_32 PROPERTIES SKIP_RETURN_CODE 77)
    else()
      message(STATUS "API freeze checker disabled: Python3 interpreter missing")
    endif()
  endif()

  if(WY_GPU_ENABLED)
    add_executable(wenyi_gpu_smoke tests/gpu/gpu_smoke.cpp)
    target_link_libraries(wenyi_gpu_smoke PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_2d_acceptance tests/gpu/gpu_2d_acceptance.cpp)
    target_link_libraries(wenyi_gpu_2d_acceptance PRIVATE wenyi::wenyi)
    target_compile_definitions(wenyi_gpu_2d_acceptance PRIVATE
      WY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

    add_executable(wenyi_gpu_vector_text_acceptance
      tests/gpu/gpu_vector_text_acceptance.cpp)
    target_include_directories(wenyi_gpu_vector_text_acceptance PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu"
      ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_vector_text_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_text_atlas_reuse_acceptance
      tests/gpu/gpu_text_atlas_reuse_acceptance.cpp)
    target_include_directories(wenyi_gpu_text_atlas_reuse_acceptance PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu"
      ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_text_atlas_reuse_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_fill_tiling_acceptance
      tests/gpu/gpu_fill_tiling_acceptance.cpp)
    target_include_directories(wenyi_gpu_fill_tiling_acceptance PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu"
      ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_fill_tiling_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_surface_acceptance tests/gpu/gpu_surface_acceptance.cpp)
    target_include_directories(wenyi_gpu_surface_acceptance PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_surface_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_surface_cpp_acceptance tests/gpu/gpu_surface_cpp_acceptance.cpp)
    target_include_directories(wenyi_gpu_surface_cpp_acceptance PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_surface_cpp_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_damage_acceptance tests/gpu/gpu_damage_acceptance.cpp)
    target_link_libraries(wenyi_gpu_damage_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_output_color_space_acceptance
      tests/gpu/gpu_output_color_space_acceptance.cpp)
    target_include_directories(wenyi_gpu_output_color_space_acceptance PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_output_color_space_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_stroke_join_acceptance tests/gpu/gpu_stroke_join_acceptance.cpp)
    target_link_libraries(wenyi_gpu_stroke_join_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_curve_aa_acceptance tests/gpu/gpu_curve_aa_acceptance.cpp)
    target_link_libraries(wenyi_gpu_curve_aa_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_hdr_output_gate tests/gpu/hdr_output_gate.cpp)
    target_include_directories(wenyi_hdr_output_gate PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_hdr_output_gate PRIVATE wenyi::wenyi)
    add_executable(wenyi_hdr_output_pixel_acceptance tests/gpu/hdr_output_pixel_acceptance.cpp)
    target_include_directories(wenyi_hdr_output_pixel_acceptance PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu"
      ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_hdr_output_pixel_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_tile_composition_acceptance
      tests/gpu/gpu_tile_composition_acceptance.cpp)
    target_include_directories(wenyi_gpu_tile_composition_acceptance PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu"
      ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_tile_composition_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_layer_cache_acceptance
      tests/gpu/gpu_layer_cache_acceptance.cpp)
    target_include_directories(wenyi_gpu_layer_cache_acceptance PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu"
      ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_layer_cache_acceptance PRIVATE wenyi::wenyi)
    add_executable(wenyi_gpu_scaled_partial_acceptance
      tests/gpu/gpu_scaled_partial_acceptance.cpp)
    target_include_directories(wenyi_gpu_scaled_partial_acceptance PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu"
      ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_scaled_partial_acceptance PRIVATE wenyi::wenyi)
    if(NOT MSVC)
      target_compile_options(wenyi_gpu_smoke PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_2d_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_vector_text_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_text_atlas_reuse_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_fill_tiling_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_surface_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_surface_cpp_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_damage_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_output_color_space_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_stroke_join_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_curve_aa_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_hdr_output_gate PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_hdr_output_pixel_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_tile_composition_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_layer_cache_acceptance PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(wenyi_gpu_scaled_partial_acceptance PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_gpu_smoke COMMAND wenyi_gpu_smoke)
    add_test(NAME wenyi_gpu_2d_acceptance COMMAND wenyi_gpu_2d_acceptance)
    add_test(NAME wenyi_gpu_vector_text_acceptance COMMAND wenyi_gpu_vector_text_acceptance)
    add_test(NAME wenyi_gpu_text_atlas_reuse_acceptance
      COMMAND wenyi_gpu_text_atlas_reuse_acceptance)
    add_test(NAME wenyi_gpu_fill_tiling_acceptance COMMAND wenyi_gpu_fill_tiling_acceptance)
    add_test(NAME wenyi_gpu_surface_acceptance COMMAND wenyi_gpu_surface_acceptance)
    add_test(NAME wenyi_gpu_surface_cpp_acceptance COMMAND wenyi_gpu_surface_cpp_acceptance)
    add_test(NAME wenyi_gpu_damage_acceptance COMMAND wenyi_gpu_damage_acceptance)
    add_test(NAME wenyi_gpu_output_color_space_acceptance
      COMMAND wenyi_gpu_output_color_space_acceptance)
    add_test(NAME wenyi_gpu_output_color_space_acceptance_vulkan
      COMMAND wenyi_gpu_output_color_space_acceptance vulkan)
    set_tests_properties(wenyi_gpu_output_color_space_acceptance
      wenyi_gpu_output_color_space_acceptance_vulkan PROPERTIES
      SKIP_RETURN_CODE 77
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME wenyi_gpu_stroke_join_acceptance COMMAND wenyi_gpu_stroke_join_acceptance)
    add_test(NAME wenyi_gpu_curve_aa_acceptance COMMAND wenyi_gpu_curve_aa_acceptance)
    add_test(NAME wenyi_hdr_output COMMAND wenyi_hdr_output_gate)
    add_test(NAME wenyi_hdr_output_pixel COMMAND wenyi_hdr_output_pixel_acceptance)
    add_test(NAME wenyi_hdr_output_pixel_d3d12
      COMMAND wenyi_hdr_output_pixel_acceptance d3d12)
    add_test(NAME wenyi_hdr_output_pixel_vulkan_offscreen
      COMMAND wenyi_hdr_output_pixel_acceptance offscreen vulkan)
    set_tests_properties(wenyi_hdr_output_pixel_vulkan_offscreen
      PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME wenyi_gpu_tile_composition_acceptance
      COMMAND wenyi_gpu_tile_composition_acceptance)
    add_test(NAME wenyi_gpu_layer_cache_acceptance
      COMMAND wenyi_gpu_layer_cache_acceptance)
    add_test(NAME wenyi_gpu_scaled_partial_acceptance
      COMMAND wenyi_gpu_scaled_partial_acceptance)
    if(WIN32)
      add_test(NAME wenyi_gpu_tile_composition_acceptance_d3d12
        COMMAND wenyi_gpu_tile_composition_acceptance d3d12)
      add_test(NAME wenyi_gpu_layer_cache_acceptance_d3d12
        COMMAND wenyi_gpu_layer_cache_acceptance d3d12)
      add_test(NAME wenyi_gpu_scaled_partial_acceptance_d3d12
        COMMAND wenyi_gpu_scaled_partial_acceptance d3d12)
      set_tests_properties(wenyi_gpu_tile_composition_acceptance_d3d12
        wenyi_gpu_layer_cache_acceptance_d3d12
        wenyi_gpu_scaled_partial_acceptance_d3d12 PROPERTIES SKIP_RETURN_CODE 77
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    set_tests_properties(wenyi_gpu_2d_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_vector_text_acceptance PROPERTIES SKIP_RETURN_CODE 77
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(wenyi_gpu_text_atlas_reuse_acceptance PROPERTIES SKIP_RETURN_CODE 77
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(wenyi_gpu_fill_tiling_acceptance PROPERTIES SKIP_RETURN_CODE 77
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(wenyi_gpu_surface_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_surface_cpp_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_damage_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_output_color_space_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_stroke_join_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_curve_aa_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_hdr_output PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_hdr_output_pixel PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_hdr_output_pixel_d3d12 PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_tile_composition_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_layer_cache_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(wenyi_gpu_scaled_partial_acceptance PROPERTIES SKIP_RETURN_CODE 77
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

    add_executable(wenyi_gpu_lifecycle_acceptance tests/gpu/gpu_lifecycle_acceptance.cpp)
    target_link_libraries(wenyi_gpu_lifecycle_acceptance PRIVATE wenyi::wenyi)
    target_include_directories(wenyi_gpu_lifecycle_acceptance PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/render/gpu"
      ${SDL3_GPU_INCLUDE_DIRS})
    add_executable(wenyi_gpu_present_mode_acceptance tests/gpu/gpu_present_mode_acceptance.cpp)
    target_include_directories(wenyi_gpu_present_mode_acceptance PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_gpu_present_mode_acceptance PRIVATE wenyi::wenyi)
    if(NOT MSVC)
      target_compile_options(wenyi_gpu_present_mode_acceptance PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_gpu_present_mode_default
      COMMAND wenyi_gpu_present_mode_acceptance default)
    add_test(NAME wenyi_gpu_present_mode_vsync
      COMMAND wenyi_gpu_present_mode_acceptance vsync)
    add_test(NAME wenyi_gpu_present_mode_mailbox
      COMMAND wenyi_gpu_present_mode_acceptance mailbox)
    add_test(NAME wenyi_gpu_present_mode_immediate
      COMMAND wenyi_gpu_present_mode_acceptance immediate)
    set_tests_properties(
      wenyi_gpu_present_mode_default
      wenyi_gpu_present_mode_vsync
      wenyi_gpu_present_mode_mailbox
      wenyi_gpu_present_mode_immediate
      PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    if(NOT MSVC)
      target_compile_options(wenyi_gpu_lifecycle_acceptance PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME wenyi_gpu_lifecycle_acceptance COMMAND wenyi_gpu_lifecycle_acceptance)
    set_tests_properties(wenyi_gpu_lifecycle_acceptance PROPERTIES SKIP_RETURN_CODE 77)

    if(WIN32 AND WY_BUILD_SHARED)
      add_executable(wenyi_shared_gpu_exit_smoke tests/gpu/gpu_shared_exit_smoke.cpp)
      target_link_libraries(wenyi_shared_gpu_exit_smoke PRIVATE wenyi::wenyi)
      if(NOT MSVC)
        target_compile_options(wenyi_shared_gpu_exit_smoke PRIVATE -Wall -Wextra -Wpedantic)
      endif()
      add_test(NAME wenyi_shared_gpu_exit_smoke COMMAND wenyi_shared_gpu_exit_smoke)
      set_tests_properties(wenyi_shared_gpu_exit_smoke PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    if(WIN32)
      add_executable(wenyi_windows_color_space_probe tests/gpu/windows_color_space_probe.cpp)
      target_link_libraries(wenyi_windows_color_space_probe PRIVATE dxgi dxguid d3d11)
      if(NOT MSVC)
        target_compile_options(wenyi_windows_color_space_probe PRIVATE -Wall -Wextra -Wpedantic)
      endif()
      add_test(NAME wenyi_windows_color_space_probe COMMAND wenyi_windows_color_space_probe)
      set_tests_properties(wenyi_windows_color_space_probe PROPERTIES
        SKIP_RETURN_CODE 77
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

      add_executable(wenyi_windows_ime_capture tests/platform/windows_ime_capture.cpp)
      target_link_libraries(wenyi_windows_ime_capture PRIVATE wenyi::wenyi imm32)
      target_include_directories(wenyi_windows_ime_capture PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
      target_compile_definitions(wenyi_windows_ime_capture PRIVATE
        WY_HAVE_SDL3=1
        WY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
      if(NOT MSVC)
        target_compile_options(wenyi_windows_ime_capture PRIVATE -Wall -Wextra -Wpedantic)
      endif()
      add_test(NAME wenyi_windows_ime_capture COMMAND wenyi_windows_ime_capture)
      set_tests_properties(wenyi_windows_ime_capture
        PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 90)
      add_test(NAME wenyi_windows_ime_candidate_list
        COMMAND wenyi_windows_ime_capture --candidate-list)
      set_tests_properties(wenyi_windows_ime_candidate_list
        PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 90)
    endif()

    # Legacy View3D GPU acceptance is removed: 3D is not current product
    # support and no wy_view3d_* app export remains in the final 201 ABI.
    if(WIN32)
      add_test(NAME wenyi_gpu_2d_acceptance_d3d12
        COMMAND wenyi_gpu_2d_acceptance d3d12)

      add_test(NAME wenyi_gpu_vector_text_acceptance_d3d12
        COMMAND wenyi_gpu_vector_text_acceptance d3d12)
      add_test(NAME wenyi_gpu_text_atlas_reuse_acceptance_d3d12
        COMMAND wenyi_gpu_text_atlas_reuse_acceptance d3d12)
      add_test(NAME wenyi_gpu_fill_tiling_acceptance_d3d12
        COMMAND wenyi_gpu_fill_tiling_acceptance d3d12)
      add_test(NAME wenyi_gpu_surface_acceptance_d3d12
        COMMAND wenyi_gpu_surface_acceptance d3d12)
      add_test(NAME wenyi_gpu_surface_cpp_acceptance_d3d12
        COMMAND wenyi_gpu_surface_cpp_acceptance d3d12)
      add_test(NAME wenyi_gpu_damage_acceptance_d3d12
        COMMAND wenyi_gpu_damage_acceptance d3d12)
      add_test(NAME wenyi_gpu_lifecycle_acceptance_d3d12
        COMMAND wenyi_gpu_lifecycle_acceptance d3d12)
      add_test(NAME wenyi_gpu_stroke_join_acceptance_d3d12
        COMMAND wenyi_gpu_stroke_join_acceptance d3d12)
      add_test(NAME wenyi_gpu_curve_aa_acceptance_d3d12
        COMMAND wenyi_gpu_curve_aa_acceptance d3d12)
      add_test(NAME wenyi_hdr_output_d3d12 COMMAND wenyi_hdr_output_gate d3d12)
      add_test(NAME wenyi_hdr_output_pixel_d3d12_offscreen
        COMMAND wenyi_hdr_output_pixel_acceptance offscreen d3d12)
      add_test(NAME wenyi_gpu_output_color_space_acceptance_d3d12
        COMMAND wenyi_gpu_output_color_space_acceptance d3d12)
      add_test(NAME wenyi_gpu_present_mode_mailbox_d3d12
        COMMAND wenyi_gpu_present_mode_acceptance mailbox d3d12)
      add_test(NAME wenyi_gpu_present_mode_immediate_d3d12
        COMMAND wenyi_gpu_present_mode_acceptance immediate d3d12)
      set_tests_properties(
        wenyi_gpu_2d_acceptance_d3d12
        wenyi_gpu_vector_text_acceptance_d3d12
        wenyi_gpu_text_atlas_reuse_acceptance_d3d12
        wenyi_gpu_fill_tiling_acceptance_d3d12
        wenyi_gpu_surface_acceptance_d3d12
        wenyi_gpu_surface_cpp_acceptance_d3d12
        wenyi_gpu_damage_acceptance_d3d12
        wenyi_gpu_lifecycle_acceptance_d3d12
        wenyi_gpu_stroke_join_acceptance_d3d12
        wenyi_gpu_curve_aa_acceptance_d3d12
        wenyi_hdr_output_d3d12
        wenyi_gpu_output_color_space_acceptance_d3d12
        wenyi_hdr_output_pixel_d3d12_offscreen
        wenyi_gpu_present_mode_mailbox_d3d12
        wenyi_gpu_present_mode_immediate_d3d12
        PROPERTIES SKIP_RETURN_CODE 77)
      set_tests_properties(wenyi_gpu_output_color_space_acceptance_d3d12 PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
      set_tests_properties(wenyi_gpu_vector_text_acceptance_d3d12 PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
      set_tests_properties(wenyi_gpu_text_atlas_reuse_acceptance_d3d12 PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
      set_tests_properties(wenyi_gpu_fill_tiling_acceptance_d3d12 PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
  endif()
endif()

if(WY_BUILD_BENCH)
  file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/perf")

  add_executable(wenyi_bench_debug_overhead tests/bench/debug_overhead_bench.cpp)
  target_link_libraries(wenyi_bench_debug_overhead PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_bench_debug_overhead PRIVATE
    "${CMAKE_SOURCE_DIR}/src")
  if(NOT MSVC)
    target_compile_options(wenyi_bench_debug_overhead PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_debug_overhead
      COMMAND wenyi_bench_debug_overhead
        --out "${CMAKE_BINARY_DIR}/perf/debug_overhead.json")
    # This benchmark compares disabled/active timing ratios; it must not share
    # the host with other ctest workloads or scheduling noise can flip the
    # threshold without any code regression.
    set_tests_properties(wenyi_bench_debug_overhead PROPERTIES RUN_SERIAL TRUE)
  endif()

  add_executable(wenyi_bench_layout tests/bench/layout_bench.cpp)
  target_link_libraries(wenyi_bench_layout PRIVATE wenyi::wenyi)
  target_compile_definitions(wenyi_bench_layout PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(NOT MSVC)
    target_compile_options(wenyi_bench_layout PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_layout
      COMMAND wenyi_bench_layout --out "${CMAKE_BINARY_DIR}/perf/layout.json")
  endif()

  add_executable(wenyi_bench_overlay tests/bench/overlay_bench.cpp)
  target_link_libraries(wenyi_bench_overlay PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_bench_overlay PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bench")
  target_compile_definitions(wenyi_bench_overlay PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(MSVC)
    target_compile_options(wenyi_bench_overlay PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_bench_overlay PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_overlay
      COMMAND wenyi_bench_overlay --out "${CMAKE_BINARY_DIR}/perf/overlay.json")
    set_tests_properties(wenyi_bench_overlay PROPERTIES RUN_SERIAL TRUE)
  endif()

  add_executable(wenyi_bench_trigger tests/bench/trigger_bench.cpp)
  target_link_libraries(wenyi_bench_trigger PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_bench_trigger PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bench")
  target_compile_definitions(wenyi_bench_trigger PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(MSVC)
    target_compile_options(wenyi_bench_trigger PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_bench_trigger PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_trigger
      COMMAND wenyi_bench_trigger --out "${CMAKE_BINARY_DIR}/perf/trigger.json")
    set_tests_properties(wenyi_bench_trigger PROPERTIES RUN_SERIAL TRUE)
  endif()

  add_executable(wenyi_bench_composite tests/bench/composite_bench.cpp)
  target_link_libraries(wenyi_bench_composite PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_bench_composite PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bench")
  target_compile_definitions(wenyi_bench_composite PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(MSVC)
    target_compile_options(wenyi_bench_composite PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_bench_composite PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_composite
      COMMAND wenyi_bench_composite --out "${CMAKE_BINARY_DIR}/perf/composite.json")
    set_tests_properties(wenyi_bench_composite PROPERTIES RUN_SERIAL TRUE)
  endif()

  add_executable(wenyi_bench_presence tests/bench/presence_bench.cpp)
  target_link_libraries(wenyi_bench_presence PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_bench_presence PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bench")
  target_compile_definitions(wenyi_bench_presence PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(MSVC)
    target_compile_options(wenyi_bench_presence PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_bench_presence PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_presence
      COMMAND wenyi_bench_presence --out "${CMAKE_BINARY_DIR}/perf/presence.json")
    set_tests_properties(wenyi_bench_presence PROPERTIES RUN_SERIAL TRUE)
  endif()

  add_executable(wenyi_bench_slot_a11y tests/bench/slot_a11y_bench.cpp)
  target_link_libraries(wenyi_bench_slot_a11y PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_bench_slot_a11y PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bench")
  target_compile_definitions(wenyi_bench_slot_a11y PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(MSVC)
    target_compile_options(wenyi_bench_slot_a11y PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_bench_slot_a11y PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_slot_a11y
      COMMAND wenyi_bench_slot_a11y --out "${CMAKE_BINARY_DIR}/perf/slot_a11y.json")
    set_tests_properties(wenyi_bench_slot_a11y PROPERTIES RUN_SERIAL TRUE)
  endif()

  add_executable(wenyi_bench_idle tests/bench/idle_bench.cpp)
  target_link_libraries(wenyi_bench_idle PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_bench_idle PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bench"
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(wenyi_bench_idle PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(MSVC)
    target_compile_options(wenyi_bench_idle PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_bench_idle PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_idle
      COMMAND wenyi_bench_idle --out "${CMAKE_BINARY_DIR}/perf/idle.json")
    set_tests_properties(wenyi_bench_idle PROPERTIES RUN_SERIAL TRUE)
  endif()

  add_executable(wenyi_term_bench term/tests/term_bench.cpp)
  target_link_libraries(wenyi_term_bench PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_term_bench PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bench")
  target_compile_definitions(wenyi_term_bench PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(MSVC)
    target_compile_options(wenyi_term_bench PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_term_bench PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_term_bench
      COMMAND wenyi_term_bench --out "${CMAKE_BINARY_DIR}/perf/term.json")
  endif()

  add_executable(wenyi_media_bench media/tests/media_bench.cpp)
  target_link_libraries(wenyi_media_bench PRIVATE wenyi::wenyi)
  target_include_directories(wenyi_media_bench PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/bench")
  target_compile_definitions(wenyi_media_bench PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
    WY_MEDIA_TEST_CORE_PATH="$<TARGET_FILE:wenyi_media_core_fixture>")
  add_dependencies(wenyi_media_bench wenyi_media_core_fixture)
  if(MSVC)
    target_compile_options(wenyi_media_bench PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_media_bench PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_media_bench
      COMMAND wenyi_media_bench --out "${CMAKE_BINARY_DIR}/perf/media.json")
  endif()

  add_executable(wenyi_bench_raster tests/bench/raster_bench.cpp)
  target_link_libraries(wenyi_bench_raster PRIVATE wenyi::wenyi)
  target_compile_definitions(wenyi_bench_raster PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(NOT MSVC)
    target_compile_options(wenyi_bench_raster PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_raster
      COMMAND wenyi_bench_raster 1920 1080
        --out "${CMAKE_BINARY_DIR}/perf/raster_1920x1080.json")
  endif()

  add_executable(wenyi_bench_raster_clip tests/bench/raster_clip_bench.cpp)
  target_link_libraries(wenyi_bench_raster_clip PRIVATE wenyi::wenyi)
  target_compile_definitions(wenyi_bench_raster_clip PRIVATE
    WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
  if(NOT MSVC)
    target_compile_options(wenyi_bench_raster_clip PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_bench_raster_clip
      COMMAND wenyi_bench_raster_clip --samples 5
        --out "${CMAKE_BINARY_DIR}/perf/raster_clip.json")
    set_tests_properties(wenyi_bench_raster_clip PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)
  endif()

  if(WY_GPU_ENABLED)
    add_executable(wenyi_bench_present tests/bench/present_bench.cpp)
    target_include_directories(wenyi_bench_present PRIVATE ${SDL3_GPU_INCLUDE_DIRS})
    target_link_libraries(wenyi_bench_present PRIVATE wenyi::wenyi)
    target_compile_definitions(wenyi_bench_present PRIVATE
      WY_PERF_BUILD_TYPE="${CMAKE_BUILD_TYPE}")
    if(NOT MSVC)
      target_compile_options(wenyi_bench_present PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(WY_BUILD_TESTS)
      add_test(NAME wenyi_bench_present
        COMMAND wenyi_bench_present
          --out "${CMAKE_BINARY_DIR}/perf/present.json")
      set_tests_properties(wenyi_bench_present PROPERTIES
        SKIP_RETURN_CODE 77 TIMEOUT 180)
      if(WIN32)
        add_test(NAME wenyi_bench_present_d3d12
          COMMAND wenyi_bench_present --driver d3d12
            --out "${CMAKE_BINARY_DIR}/perf/present_d3d12.json")
        set_tests_properties(wenyi_bench_present_d3d12 PROPERTIES
          SKIP_RETURN_CODE 77 TIMEOUT 180)
      endif()
    endif()
  endif()

  add_executable(wenyi_memory_acceptance tests/bench/memory_acceptance.cpp)
  target_link_libraries(wenyi_memory_acceptance PRIVATE wenyi::wenyi)
  if(WIN32)
    target_link_libraries(wenyi_memory_acceptance PRIVATE psapi)
  endif()
  if(NOT MSVC)
    target_compile_options(wenyi_memory_acceptance PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WY_BUILD_TESTS)
    add_test(NAME wenyi_memory_acceptance COMMAND wenyi_memory_acceptance)
    set_tests_properties(wenyi_memory_acceptance PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
  endif()
endif()

if(WY_BUILD_FUZZERS)
  foreach(fuzzer ${WY_FUZZ_TARGETS})
    add_executable(wenyi_fuzz_${fuzzer} tests/fuzz/fuzz_${fuzzer}.cpp)
    target_link_libraries(wenyi_fuzz_${fuzzer} PRIVATE wenyi::wenyi)
    if(WY_FUZZ_RUNTIME)
      target_link_libraries(wenyi_fuzz_${fuzzer} PRIVATE "${WY_FUZZ_RUNTIME}")
    endif()
    if(WY_FUZZ_EXTRA_LINK_FLAGS)
      target_link_options(wenyi_fuzz_${fuzzer} PRIVATE ${WY_FUZZ_EXTRA_LINK_FLAGS})
    endif()
  endforeach()
endif()

if(WY_BUILD_TESTS)
  find_package(Python3 QUIET COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    # Always registered: the gate skips with 77 when no instrumented fuzz target
    # exists, so a non-fuzz configuration cannot silently pass as coverage.
    add_test(NAME wenyi_fuzz_coverage
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/run_fuzz_gate.py"
        --build-dir "${CMAKE_BINARY_DIR}"
        --out-dir "${CMAKE_BINARY_DIR}/fuzz-gate"
        --targets text,path,events,image,api,term,overlay
        --compiler "${CMAKE_CXX_COMPILER}"
        --runs 1200
        --seed 1)
    set_tests_properties(wenyi_fuzz_coverage PROPERTIES
      SKIP_RETURN_CODE 77 TIMEOUT 900)
  endif()
endif()

if(WY_BUILD_EXTENSIONS)
  # Official optional components build only against the public C/C++ API and
  # the composition layer. See extensions/CMakeLists.txt for the convention.
  # The built-in Term component (type 27) is part of the core library under term/.
  add_subdirectory(extensions)
endif()

if(WY_BUILD_EXAMPLES)
  # Every official UI is a public-API consumer of the framework window, event
  # pump and present path; none includes SDL3 or Win32 framework headers.
  # Official C++ gallery: thin client + composable UI, no raw node calls.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/cpp_client_demo/main.cpp")
    add_executable(wenyi_cpp_client_demo examples/cpp_client_demo/main.cpp)
    target_link_libraries(wenyi_cpp_client_demo PRIVATE wenyi::client)
    set_target_properties(wenyi_cpp_client_demo PROPERTIES
      CXX_STANDARD 17
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
      WIN32_EXECUTABLE TRUE)
    if(MSVC)
      target_compile_options(wenyi_cpp_client_demo PRIVATE /W4 /permissive-)
    else()
      target_compile_options(wenyi_cpp_client_demo PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    if(WY_BUILD_TESTS)
      add_test(NAME wenyi_cpp_client_gallery_headless
        COMMAND wenyi_cpp_client_demo --headless --frames 3
          --capture "${CMAKE_CURRENT_BINARY_DIR}/cpp_client_gallery.bmp"
          --tree "${CMAKE_CURRENT_BINARY_DIR}/cpp_client_gallery.json")
      set_tests_properties(wenyi_cpp_client_gallery_headless PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        RESOURCE_LOCK wenyi_cpp_client_gallery_headless
        TIMEOUT 180)
      add_test(NAME wenyi_cpp_client_gallery_scroll_probe
        COMMAND wenyi_cpp_client_demo --headless --frames 3 --scroll-probe)
      set_tests_properties(wenyi_cpp_client_gallery_scroll_probe PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        RESOURCE_LOCK wenyi_cpp_client_gallery_headless
        TIMEOUT 180)
      add_test(NAME wenyi_cpp_client_gallery_interaction_probe
        COMMAND wenyi_cpp_client_demo --headless --interaction-probe)
      set_tests_properties(wenyi_cpp_client_gallery_interaction_probe PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        RESOURCE_LOCK wenyi_cpp_client_gallery_headless
        TIMEOUT 180)
    endif()
  endif()

  add_executable(wenyi_hello examples/hello_box/main.cpp)
  target_link_libraries(wenyi_hello PRIVATE wenyi::wenyi)
  if(NOT MSVC)
    target_compile_options(wenyi_hello PRIVATE -Wall -Wextra -Wpedantic)
  endif()

  add_executable(wenyi_2d_demo examples/canvas_2d/main.cpp)
  set_target_properties(wenyi_2d_demo PROPERTIES WIN32_EXECUTABLE TRUE)
  target_link_libraries(wenyi_2d_demo PRIVATE wenyi::wenyi)
  if(NOT MSVC)
    target_compile_options(wenyi_2d_demo PRIVATE -Wall -Wextra -Wpedantic)
  endif()

endif()

# The framework window/present path is compiled with the SDL3 platform adapter.
# A build without that adapter has no official UI to exercise; the static
# conformance gate still runs there.
if(WIN32 AND WY_BUILD_TESTS AND WY_BUILD_EXAMPLES AND WY_GPU_ENABLED)
  add_executable(wenyi_official_ui_smoke tests/platform/official_ui_smoke_test.cpp)
  target_link_libraries(wenyi_official_ui_smoke PRIVATE user32)
  if(MSVC)
    target_compile_options(wenyi_official_ui_smoke PRIVATE /W4 /permissive-)
  else()
    target_compile_options(wenyi_official_ui_smoke PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  target_compile_definitions(wenyi_official_ui_smoke PRIVATE
    WY_UI_2D_PATH="$<TARGET_FILE:wenyi_2d_demo>")
  add_dependencies(wenyi_official_ui_smoke wenyi_2d_demo)
  if(TARGET wenyi_cpp_client_demo)
    target_compile_definitions(wenyi_official_ui_smoke PRIVATE
      WY_UI_CPP_CLIENT_PATH="$<TARGET_FILE:wenyi_cpp_client_demo>")
    add_dependencies(wenyi_official_ui_smoke wenyi_cpp_client_demo)
  endif()
  add_test(NAME wenyi_official_ui_smoke COMMAND wenyi_official_ui_smoke)
  set_tests_properties(wenyi_official_ui_smoke PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 300)
endif()

# PCH for the heavy public-API consumers. The helper is a no-op unless
# WY_ENABLE_PCH is ON and the compiler preserves #pragma once in its PCH
# format (MSVC/Clang). GCC is reported at configure time; see
# manual/building.md. C-only targets and fuzz harnesses are untouched.
foreach(_wy_pch_target IN ITEMS
    wenyi_tests
    wenyi_multiwindow_tests
    wenyi_platform_services_tests
    wenyi_cpp_client_demo)
  wenyi_enable_public_pch_if_target(${_wy_pch_target})
endforeach()

set(WY_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/wenyi")
configure_package_config_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/wenyiConfig.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/wenyiConfig.cmake"
  INSTALL_DESTINATION "${WY_INSTALL_CMAKEDIR}"
  NO_SET_AND_CHECK_MACRO
  NO_CHECK_REQUIRED_COMPONENTS_MACRO)
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/wenyiConfigVersion.cmake"
  VERSION "${PROJECT_VERSION}"
  COMPATIBILITY SameMajorVersion)

if(WY_GPU_ENABLED AND WIN32 AND EXISTS "${SDL3_GPU_DLL}")
  install(FILES "${SDL3_GPU_DLL}" DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()
install(TARGETS wenyi EXPORT wenyiTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
  INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
if(WY_GPU_ENABLED)
  install(TARGETS wenyi_sdl3 EXPORT wenyiTargets)
endif()
install(FILES
  include/wenyi/wenyi.h
  include/wenyi/wenyi_3d.h
  include/wenyi/wenyi_media_core.h
  include/wenyi/wenyi_app.h
  include/wenyi/wenyi_components.h
  include/wenyi/wenyi_diagnostics.h
  include/wenyi/wenyi_platform.h
  include/wenyi/wenyi_backend.h
  include/wenyi/wenyi.hpp
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/wenyi")
install(DIRECTORY clients/cpp/include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(TARGETS wenyi_client EXPORT wenyiTargets)
install(DIRECTORY LICENSES/ DESTINATION share/wenyi/licenses)
install(FILES
  assets/fonts/Inter-OFL.txt
  assets/fonts/NotoSansSC-OFL.txt
  assets/fonts/NotoSansArabic-OFL.txt
  assets/fonts/NotoEmoji-OFL.txt
  assets/fonts/FONT_LICENSES.md
  assets/fonts/SHA256SUMS
  DESTINATION share/wenyi/licenses)
install(FILES LICENSE NOTICE CHANGELOG.md README.md DESTINATION share/wenyi)
install(EXPORT wenyiTargets NAMESPACE wenyi:: DESTINATION "${WY_INSTALL_CMAKEDIR}")
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/wenyiConfig.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/wenyiConfigVersion.cmake"
  DESTINATION "${WY_INSTALL_CMAKEDIR}")
