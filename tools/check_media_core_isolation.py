#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Verify the MediaView type 29 external media-core isolation boundary.

The check is executable evidence, not prose: it parses the public plugin
header, the CMake target/link graph, the media module sources, the ABI lock and
the test fixture wiring to prove that no codec/device/media backend is linked
into libwenyi, the plugin tier is separate from the 201-symbol app ABI, and
only dynamically loaded function pointers are used.
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MEDIA_HEADER = ROOT / "include" / "wenyi" / "wenyi_media_core.h"
COMPONENTS_HEADER = ROOT / "include" / "wenyi" / "wenyi_components.h"
CMAKE_PATH = ROOT / "CMakeLists.txt"
MEDIA_CMAKE = ROOT / "media" / "CMakeLists.txt"
LOCK_PATH = ROOT / "abi" / "wenyi.api.lock.json"

FORBIDDEN_CODEC_INCLUDES = (
    "sdl", "SDL", "ffmpeg", "libav", "avcodec", "avformat", "avutil", "swscale",
    "portaudio", "vulkan", "d3d12", "dxgi", "metal", "xaudio", "wasapi", "alsa",
)
FORBIDDEN_CODEC_SYMBOLS = (
    "AVCodecContext", "AVFormatContext", "AVFrame", "AVPacket", "SwrContext",
    "SDL_Window", "SDL_GPUDevice", "vkCreateInstance", "ID3D12Device",
    "MTLDevice", "avcodec_", "avformat_", "sws_",
)
FORBIDDEN_CODEC_LIBS = (
    "avcodec", "avformat", "avutil", "swscale", "swresample", "ffmpeg",
    "portaudio", "sdl2", "xaudio", "wasapi",
)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def add_error(errors: list[str], message: str) -> None:
    errors.append(message)


def main() -> int:
    errors: list[str] = []

    if not MEDIA_HEADER.is_file():
        add_error(errors, "missing include/wenyi/wenyi_media_core.h")
    else:
        header = MEDIA_HEADER.read_text(encoding="utf-8")
        code = strip_comments(header)
        includes = re.findall(r'^\s*#include\s*[<"]([^>"]+)[>"]', header, re.MULTILINE)
        for include in includes:
            if include not in ("stdint.h", "wenyi/wenyi.h"):
                add_error(errors, f"wenyi_media_core.h has unexpected include {include}")
            if any(token.lower() in include.lower() for token in FORBIDDEN_CODEC_INCLUDES):
                add_error(errors, f"wenyi_media_core.h leaks codec/device include {include}")
        if "WY_MEDIA_CORE_ABI_VERSION 1u" not in code:
            add_error(errors, "wenyi_media_core.h must define WY_MEDIA_CORE_ABI_VERSION 1u")
        if "wy_media_core_get_api" not in code:
            add_error(errors, "wenyi_media_core.h must declare the wy_media_core_get_api entry point")
        for symbol in FORBIDDEN_CODEC_SYMBOLS:
            if symbol in code:
                add_error(errors, f"wenyi_media_core.h leaks forbidden codec/device symbol {symbol}")
        if "ffmpeg" in code.lower() or "sdl" in code.lower():
            add_error(errors, "wenyi_media_core.h code must not reference FFmpeg/SDL types")

    if not COMPONENTS_HEADER.is_file():
        add_error(errors, "missing include/wenyi/wenyi_components.h")
    else:
        components = strip_comments(COMPONENTS_HEADER.read_text(encoding="utf-8"))
        if "WY_TYPE_MEDIA_VIEW = 29" not in components:
            add_error(errors, "wenyi_components.h must expose live WY_TYPE_MEDIA_VIEW = 29")
        if "wenyi_media_core.h" in components:
            add_error(errors, "wenyi_components.h must not include the optional plugin header")
        if "wy_media_core_" in components:
            add_error(errors, "wenyi_components.h must not expose media-core plugin symbols")

    if not CMAKE_PATH.is_file():
        add_error(errors, "missing CMakeLists.txt")
    else:
        cmake = CMAKE_PATH.read_text(encoding="utf-8")
        if "$<TARGET_OBJECTS:wenyi_media>" not in cmake:
            add_error(errors, "CMakeLists.txt must include the wenyi_media object library in libwenyi")
        if "add_subdirectory(media)" not in cmake:
            add_error(errors, "CMakeLists.txt must add_subdirectory(media)")
        if "add_library(wenyi_media_core_fixture SHARED" not in cmake:
            add_error(errors, "test media-core fixture must be a separate SHARED test library")
        if "target_link_libraries(wenyi_media_core_fixture PRIVATE wenyi" in cmake:
            add_error(errors, "test media-core fixture must not link libwenyi")
        for line in cmake.splitlines():
            if "target_link_libraries(wenyi " in line or "target_sources(wenyi " in line:
                lowered = line.lower()
                for lib in FORBIDDEN_CODEC_LIBS:
                    if lib in lowered:
                        add_error(errors, f"CMake links forbidden media codec/device library: {line.strip()}")
        if re.search(r"target_sources\(wenyi[^\n]*wenyi_media_core_fixture", cmake):
            add_error(errors, "test media-core fixture must not be linked into libwenyi")

    if not MEDIA_CMAKE.is_file():
        add_error(errors, "missing media/CMakeLists.txt")
    else:
        media_cmake = MEDIA_CMAKE.read_text(encoding="utf-8")
        if "WY_MEDIA_CORE_IMPLEMENTATION" in media_cmake:
            add_error(errors, "media/CMakeLists.txt must not build the external fixture into the product")
        sources = re.findall(r"(?:^|\s)(src/[A-Za-z0-9_./-]+\.cpp)", media_cmake)
        if sorted(sources) != ["src/media_component.cpp", "src/media_core_loader.cpp",
                               "src/media_render.cpp"]:
            add_error(errors, f"media product sources changed unexpectedly: {sources}")
        if "target_link_libraries(wenyi_media" in media_cmake:
            add_error(errors, "wenyi_media must not link codec/device libraries")

    media_sources = sorted((ROOT / "media" / "src").glob("*.cpp")) + \
        sorted((ROOT / "media" / "src").glob("*.h"))
    if not media_sources:
        add_error(errors, "media/src has no implementation")
    loader_text = ""
    all_media_text = ""
    for path in media_sources:
        text = path.read_text(encoding="utf-8")
        all_media_text += text
        relative = path.relative_to(ROOT).as_posix()
        for match in re.finditer(r'^\s*#include\s*[<"]([^>"]+)[>"]', text, re.MULTILINE):
            include = match.group(1)
            lowered = include.lower()
            if any(token.lower() in lowered for token in FORBIDDEN_CODEC_INCLUDES):
                add_error(errors, f"{relative}: forbidden codec/device include {include}")
            if include.startswith("media/") or include == "wenyi_media_core.h":
                add_error(errors, f"{relative}: media product code must not include test/header internals")
        code = strip_comments(text)
        for symbol in FORBIDDEN_CODEC_SYMBOLS:
            if symbol in code:
                add_error(errors, f"{relative}: forbidden codec/device symbol {symbol}")
        if path.name == "media_core_loader.cpp":
            loader_text = text
        if "yy_media_core" in code:
            add_error(errors, f"{relative}: unexpected fixture symbol")
    if loader_text:
        if "WENYI_MEDIA_CORE" not in loader_text:
            add_error(errors, "media loader must honor the WENYI_MEDIA_CORE environment override")
        if "wy_media_core_get_api" not in loader_text:
            add_error(errors, "media loader must resolve wy_media_core_get_api dynamically")
        if "LoadSymbol" not in loader_text or "OpenDynamicLibrary" not in loader_text:
            add_error(errors, "media loader must use dynamic-library symbol resolution")
        if "player_destroy" not in loader_text and "player_destroy" not in all_media_text:
            add_error(errors, "media component must destroy external players")

    fixture = ROOT / "media" / "tests" / "media_core_fixture.cpp"
    if not fixture.is_file():
        add_error(errors, "missing test-only media-core fixture")
    else:
        fixture_code = strip_comments(fixture.read_text(encoding="utf-8"))
        if "wy_media_core_get_api" not in fixture_code:
            add_error(errors, "test fixture must export wy_media_core_get_api")
        if "WY_MEDIA_CORE_ABI_VERSION" not in fixture_code:
            add_error(errors, "test fixture must use the public ABI version macro")

    if LOCK_PATH.is_file():
        lock = json.loads(LOCK_PATH.read_text(encoding="utf-8"))
        c_api = lock.get("c_api", {})
        app = set(c_api.get("app", []))
        if any("wy_media_core_" in symbol for symbol in app):
            add_error(errors, "media-core plugin symbols must not be in the 201-symbol app lock")
        tier = c_api.get("media_core", [])
        if len(tier) != 1 or "wy_media_core_get_api" not in tier[0]:
            add_error(errors, "ABI lock must carry the single media_core plugin entry point")
        if "include/wenyi/wenyi_media_core.h" not in lock.get("headers", {}):
            add_error(errors, "ABI lock must hash include/wenyi/wenyi_media_core.h")
    else:
        add_error(errors, "missing ABI lock")

    if errors:
        print("media core isolation check failed:")
        for error in errors:
            print(f"  {error}")
        return 1
    print("media core isolation ok: type 29 plugin tier dynamically loaded, "
          "no codec/device linkage in libwenyi, separate from the 201-symbol app ABI")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
