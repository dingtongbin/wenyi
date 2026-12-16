#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Compile the committed GPU shaders and regenerate the SPIR-V header.

The build itself never needs glslang: `src/render/gpu/gpu2d_shaders.h` is
committed. Run this tool only when a shader source changes, then review the
generated header together with the source changes.
"""

from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHADER_DIR = ROOT / "src" / "render" / "gpu" / "shaders"
OUTPUT = ROOT / "src" / "render" / "gpu" / "gpu2d_shaders.h"

SHADERS = {
    "kGpu2dVertex": ("gpu2d_v2.vert", "vert"),
    "kGpu2dRectVertex": ("gpu2d_v2_rect.vert", "vert"),
    "kGpu2dQuad": ("gpu2d_v2_quad.frag", "frag"),
    "kGpu2dGlyph": ("gpu2d_v2_glyph.frag", "frag"),
    "kGpu2dRect": ("gpu2d_v2_rect.frag", "frag"),
    "kGpu2dRectUnclipped": ("gpu2d_v2_rect_unclipped.frag", "frag"),
    "kGpu2dPath": ("gpu2d_v2_path.frag", "frag"),
    "kGpu2dLayer": ("gpu2d_v2_layer.frag", "frag"),
    "kGpu2dRecolor": ("gpu2d_v2_recolor.frag", "frag"),
    "kGpu2dBlur": ("gpu2d_v2_blur.frag", "frag"),
    "kGpu2dComposite": ("gpu2d_v2_composite.frag", "frag"),
    "kGpu2dOutput": ("gpu2d_v2_output.frag", "frag"),
    "kGpu2dBlit": ("gpu2d_v2_blit.frag", "frag"),
    "kGpu2dTile": ("gpu2d_v2_tile.frag", "frag"),
}


def emit_array(name: str, data: bytes) -> str:
    lines = [f"inline constexpr unsigned char {name}[] = {{"]
    for index in range(0, len(data), 12):
        chunk = data[index:index + 12]
        lines.append("    " + ", ".join(f"0x{byte:02x}" for byte in chunk) + ",")
    lines.append("};")
    lines.append(f"inline constexpr unsigned long long {name}_size = {len(data)}ull;")
    return "\n".join(lines)


def main() -> int:
    compiler = shutil.which("glslangValidator")
    if compiler is None:
        compiler = shutil.which("glslc")
    if compiler is None:
        print("glslangValidator/glslc not found in PATH", file=sys.stderr)
        return 2

    arrays: list[str] = []
    with tempfile.TemporaryDirectory() as temporary:
        temporary_path = Path(temporary)
        for symbol, (filename, stage) in SHADERS.items():
            source = SHADER_DIR / filename
            output = temporary_path / f"{symbol}.spv"
            if Path(compiler).name.lower().startswith("glslc"):
                command = [compiler, f"-fshader-stage={stage}", "-o", str(output), str(source)]
            else:
                command = [compiler, "-V", "-S", stage, "-o", str(output), str(source)]
            result = subprocess.run(command, check=False, capture_output=True, text=True)
            if result.returncode != 0:
                print(result.stdout, file=sys.stderr)
                print(result.stderr, file=sys.stderr)
                return result.returncode
            arrays.append(emit_array(symbol, output.read_bytes()))

    text = [
        "// SPDX-FileCopyrightText: 2026 dingtongbin",
        "// SPDX-License-Identifier: Apache-2.0",
        "// GENERATED FILE - DO NOT EDIT.",
        "#pragma once",
        "",
        "namespace wenyi::gpu_shaders {",
        "",
        "\n\n".join(arrays),
        "",
        "}  // namespace wenyi::gpu_shaders",
        "",
    ]
    rendered = "\n".join(text)
    if "--check" in sys.argv:
        current = OUTPUT.read_text(encoding="utf-8")
        if current != rendered:
            print(f"{OUTPUT.relative_to(ROOT).as_posix()} is stale", file=sys.stderr)
            return 1
        print(f"{OUTPUT.relative_to(ROOT).as_posix()} is current")
        return 0
    OUTPUT.write_text(rendered, encoding="utf-8", newline="\n")
    print(f"wrote {OUTPUT.relative_to(ROOT).as_posix()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
