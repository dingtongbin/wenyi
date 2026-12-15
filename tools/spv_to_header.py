#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Embed generated SPIR-V files into a C++ header for the GPU backend."""

from __future__ import annotations

import sys
from pathlib import Path


def emit_array(name: str, data: bytes) -> str:
    lines = [f"inline constexpr unsigned char {name}[] = {{"]
    for index in range(0, len(data), 12):
        chunk = data[index:index + 12]
        lines.append("    " + ", ".join(f"0x{byte:02x}" for byte in chunk) + ",")
    lines.append("};")
    lines.append(f"inline constexpr unsigned long long {name}_size = {len(data)}ull;")
    return "\n".join(lines)


def main() -> int:
    if len(sys.argv) != 4:
        print("usage: spv_to_header.py <vertex.spv> <fragment.spv> <output.h>", file=sys.stderr)
        return 2
    vertex = Path(sys.argv[1]).read_bytes()
    fragment = Path(sys.argv[2]).read_bytes()
    output = Path(sys.argv[3])
    output.parent.mkdir(parents=True, exist_ok=True)
    text = [
        "// GENERATED FILE - DO NOT EDIT.",
        "#pragma once",
        "",
        "namespace wenyi::gpu_shaders {",
        "",
        emit_array("kGpu2dVertex", vertex),
        "",
        emit_array("kGpu2dFragment", fragment),
        "",
        "}  // namespace wenyi::gpu_shaders",
        "",
    ]
    output.write_text("\n".join(text), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
