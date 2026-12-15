#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Enforce the internal dependency directions and module ownership."""

from __future__ import annotations

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}

# Directory -> include fragments that must not appear there.
FORBIDDEN = {
    "src/core": (
        "render/gpu/",
        "render/software/",
        "<SDL3/",
        '"SDL3/',
        "platform/",
    ),
    "src/layout": (
        "render/",
        "<SDL3/",
        '"SDL3/',
        "platform/",
    ),
    "src/paint": (
        "render/",
        "<SDL3/",
        '"SDL3/',
        "platform/",
    ),
    "src/text": (
        "core/",
        "render/",
        "<SDL3/",
        '"SDL3/',
    ),
    "src/platform": (
        "core/",
        "render/",
        "paint/",
        "text/",
        "<SDL3/",
        '"SDL3/',
    ),
    "src/render/software": (
        "render/gpu/",
        "<SDL3/",
        '"SDL3/',
        "platform/",
    ),
    "src/render/gpu": (
        "render/software/",
        "platform/",
    ),
    "clients/cpp/include": (
        "src/",
        "core/",
        "render/",
        "paint/",
        "text/",
        "<SDL3/",
        '"SDL3/',
    ),
    "extensions": (
        "src/",
        "core/",
        "render/",
        "paint/",
        "text/",
        "adapters/",
        "<SDL3/",
        '"SDL3/',
    ),
}

PUBLIC_FORBIDDEN = (
    "../",
    "src/",
    "core/",
    "render/",
    "paint/",
    "text/",
    "<SDL3/",
    '"SDL3/',
)

# Interim decomposition budgets. These files are scheduled for physical
# splitting; the budget prevents new logic from making the migration harder.
FILE_LINE_BUDGETS = {
    "src/render/software/software_renderer.cpp": 200,
    "src/render/software/software_geometry.cpp": 600,
    "src/render/software/software_raster.cpp": 750,
    "src/render/software/software_text.cpp": 400,
    "src/render/software/software_tile.cpp": 800,
    "src/render/software/software_effects.cpp": 300,
    "src/render/gpu/gpu_renderer.cpp": 550,
    "src/render/gpu/gpu_frame_compiler.cpp": 1500,
    "src/render/gpu/gpu_device.cpp": 400,
}


def includes(path: Path) -> list[tuple[int, str]]:
    result: list[tuple[int, str]] = []
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        match = re.match(r"\s*#include\s+[<\"]([^>\"]+)[>\"]", line)
        if match:
            result.append((number, match.group(1)))
    return result


def main() -> int:
    failures: list[str] = []
    for directory, forbidden in FORBIDDEN.items():
        root = ROOT / directory
        if not root.exists():
            failures.append(f"{directory}: missing module directory")
            continue
        for path in sorted(root.rglob("*")):
            if not path.is_file() or path.suffix.lower() not in SOURCE_SUFFIXES:
                continue
            relative = path.relative_to(ROOT).as_posix()
            for number, include in includes(path):
                if any(token in include for token in forbidden):
                    failures.append(f"{relative}:{number}: forbidden include {include}")
    for path in sorted((ROOT / "include" / "wenyi").glob("*.h*")):
        relative = path.relative_to(ROOT).as_posix()
        for number, include in includes(path):
            if any(token in include for token in PUBLIC_FORBIDDEN):
                failures.append(f"{relative}:{number}: public header leak {include}")
    for relative, budget in FILE_LINE_BUDGETS.items():
        path = ROOT / relative
        if not path.exists():
            failures.append(f"{relative}: missing budgeted source")
            continue
        lines = len(path.read_text(encoding="utf-8").splitlines())
        if lines > budget:
            failures.append(
                f"{relative}: {lines} lines exceeds decomposition budget {budget}")
    if failures:
        print("architecture boundary failed:")
        for failure in failures:
            print(f"  {failure}")
        return 1
    print("architecture boundaries ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
