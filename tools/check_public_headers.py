#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Validate the shape and dependency boundary of public headers."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

RULES = {
    "include/wenyi/wenyi.h": {
        "includes": {
            "<stddef.h>", "<stdint.h>", "<string.h>",
            '"wenyi/wenyi_diagnostics.h"',
        },
        "cxx_constructs": False,
        "forbidden_symbols": {
            "wy_platform_adapter",
            "wy_platform_config",
            "wy_platform_window",
            "wy_platform_display",
            "wy_platform_window_desc",
            "wy_platform_dpi",
            "wy_platform_display_info",
            "wy_platform_event",
            "wy_platform_create_fn",
            "wy_platform_destroy_fn",
            "wy_platform_create_window_fn",
            "wy_platform_destroy_window_fn",
            "wy_platform_create_surface_fn",
            "wy_platform_destroy_surface_fn",
            "wy_platform_poll_event_fn",
            "wy_register_platform_adapter",
            "wy_native_surface",
            "wy_render_backend_adapter",
            "wy_backend_config",
            "wy_backend_create_fn",
            "wy_backend_destroy_fn",
            "wy_backend_render_software_fn",
            "wy_backend_attach_surface_fn",
            "wy_backend_detach_surface_fn",
            "wy_backend_present_fn",
            "wy_register_render_backend_adapter",
            "wy_backend_frame",
            "wy_backend_command",
            "wy_backend_surface",
            "wy_backend_resources",
            "wy_backend_paint_state",
            "wy_backend_gradient",
            "wy_backend_path_verb",
            "wy_backend_rect",
            "wy_backend_path",
            "wy_backend_image",
            "wy_backend_text",
            "wy_backend_clip",
            "wy_backend_layer",
            "wy_backend_instance",
            "wy_backend_view3d",
            "wy_backend_texture_info",
            "wy_backend_font_info",
            "wy_backend_mesh_info",
            "wy_backend_material_info",
            "wy_frame",
            "wy_surface_platform",
        },
        "forbidden_patterns": (
            r"\bWY_SURFACE_PLATFORM_[A-Z0-9_]*\b",
            r"\bWY_[A-Z0-9_]*ABI_VERSION\b",
        ),
    },
    "include/wenyi/wenyi_platform.h": {
        "includes": {"<stdint.h>", '"wenyi/wenyi.h"'},
        "cxx_constructs": False,
        "forbidden_symbols": {
            "wy_render_backend_adapter",
            "wy_backend_config",
            "wy_backend_create_fn",
            "wy_backend_destroy_fn",
            "wy_backend_render_software_fn",
            "wy_backend_attach_surface_fn",
            "wy_backend_detach_surface_fn",
            "wy_backend_present_fn",
            "wy_register_render_backend_adapter",
            "wy_backend_frame",
            "wy_backend_command",
            "wy_backend_surface",
            "wy_backend_resources",
            "wy_backend_paint_state",
            "wy_backend_gradient",
            "wy_backend_path_verb",
            "wy_backend_rect",
            "wy_backend_path",
            "wy_backend_image",
            "wy_backend_text",
            "wy_backend_clip",
            "wy_backend_layer",
            "wy_backend_instance",
            "wy_backend_view3d",
            "wy_backend_texture_info",
            "wy_backend_font_info",
            "wy_backend_mesh_info",
            "wy_backend_material_info",
            "wy_frame",
        },
        "forbidden_patterns": (r"\bWY_BACKEND_[A-Z0-9_]*\b",),
    },
    "include/wenyi/wenyi_backend.h": {
        "includes": {"<stdint.h>", '"wenyi/wenyi.h"'},
        "cxx_constructs": False,
        "forbidden_symbols": {
            "wy_platform_adapter",
            "wy_platform_config",
            "wy_platform_window",
            "wy_platform_display",
            "wy_platform_window_desc",
            "wy_platform_dpi",
            "wy_platform_display_info",
            "wy_platform_event",
            "wy_platform_create_fn",
            "wy_platform_destroy_fn",
            "wy_platform_create_window_fn",
            "wy_platform_destroy_window_fn",
            "wy_platform_create_surface_fn",
            "wy_platform_destroy_surface_fn",
            "wy_platform_poll_event_fn",
            "wy_register_platform_adapter",
            "wy_native_surface",
        },
        "forbidden_patterns": (r"\bWY_PLATFORM_[A-Z0-9_]*\b",),
    },
    "include/wenyi/wenyi_components.h": {
        "includes": {"<stdint.h>", "<string.h>", '"wenyi/wenyi.h"'},
        "cxx_constructs": False,
    },
    "include/wenyi/wenyi_3d.h": {
        "includes": {"<stdint.h>", '"wenyi/wenyi.h"'},
        "cxx_constructs": False,
        "forbidden_symbols": {
            "wy_platform_adapter",
            "wy_native_surface",
            "wy_render_backend_adapter",
            "wy_backend_frame",
            "wy_backend_command",
            "wy_backend_surface",
            "wy_backend_resources",
        },
        "forbidden_patterns": (r"\bWY_PLATFORM_[A-Z0-9_]*\b", r"\bWY_BACKEND_[A-Z0-9_]*\b"),
    },
    "include/wenyi/wenyi_media_core.h": {
        "includes": {"<stdint.h>", '"wenyi/wenyi.h"'},
        "cxx_constructs": False,
        "forbidden_symbols": {
            "wy_platform_adapter",
            "wy_native_surface",
            "wy_render_backend_adapter",
            "wy_backend_frame",
            "wy_backend_command",
            "wy_backend_surface",
            "wy_backend_resources",
            "AVCodecContext",
            "AVFormatContext",
            "AVFrame",
            "SDL_Window",
            "VkDevice",
            "ID3D12Device",
            "MTLDevice",
        },
        "forbidden_patterns": (r"\bWY_PLATFORM_[A-Z0-9_]*\b", r"\bWY_BACKEND_[A-Z0-9_]*\b",
                               r"\b(?:avcodec|avformat|swscale)_[a-z0-9_]+\b"),
    },
    "include/wenyi/wenyi_app.h": {
        "includes": {
            "<stdint.h>", '"wenyi/wenyi.h"', '"wenyi/wenyi_components.h"',
        },
        "cxx_constructs": False,
        "forbidden_patterns": (r"\bWY_[A-Z0-9_]*ABI_VERSION\b",),
    },
    "include/wenyi/wenyi_diagnostics.h": {
        "includes": {"<stdint.h>", '"wenyi/wenyi.h"'},
        "cxx_constructs": False,
    },
    "include/wenyi/wenyi.hpp": {
        "includes": {
            "<cstdint>", "<memory>", "<string_view>", "<utility>", "<vector>",
            "<expected>", '"wenyi/wenyi.h"', '"wenyi/wenyi_diagnostics.h"',
        },
        "cxx_constructs": True,
    },
}

FORBIDDEN_INCLUDES = (
    "SDL", "gl/", "GL/", "vulkan", "skia", "chromium", "stb_", "freetype",
    "harfbuzz", "ffmpeg", "libav", "avcodec", "avformat", "portaudio",
    "core/", "render/", "paint/", "text/",
)

CXX_TOKENS = re.compile(r"\b(namespace|class|template|constexpr|std::)\b")


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def has_symbol(text: str, symbol: str) -> bool:
    return re.search(rf"(?<![A-Za-z0-9_]){re.escape(symbol)}(?![A-Za-z0-9_])", text) is not None


def main() -> int:
    failures: list[str] = []
    for relative, rule in RULES.items():
        path = ROOT / relative
        if not path.exists():
            failures.append(f"{relative}: missing")
            continue
        text = path.read_text(encoding="utf-8")
        code = strip_comments(text)
        includes = set(re.findall(r"^\s*#include\s+([<\"][^>\"]+[>\"])", text, re.MULTILINE))
        for include in sorted(includes):
            if include not in rule["includes"]:
                failures.append(f"{relative}: unexpected include {include}")
            if any(token in include for token in FORBIDDEN_INCLUDES):
                failures.append(f"{relative}: forbidden dependency include {include}")
        if not rule["cxx_constructs"] and CXX_TOKENS.search(code):
            failures.append(f"{relative}: C++ construct in C public header")
        for symbol in sorted(rule.get("forbidden_symbols", ())):
            if has_symbol(code, symbol):
                failures.append(f"{relative}: tier declaration leaked into header: {symbol}")
        for pattern in rule.get("forbidden_patterns", ()):
            if re.search(pattern, code):
                failures.append(f"{relative}: tier constant leaked into header: {pattern}")
        if relative.endswith(".h") and "extern \"C\"" not in code:
            failures.append(f"{relative}: missing extern C guard")
    if failures:
        print("public header audit failed:")
        for failure in failures:
            print(f"  {failure}")
        return 1
    print("public headers ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
