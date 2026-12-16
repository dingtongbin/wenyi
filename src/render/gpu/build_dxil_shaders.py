#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Compile the committed GPU shaders to DXIL and regenerate the DXIL header.

The build itself never needs glslang/spirv-cross/dxc: `gpu2d_shaders_dxil.h`
is committed. Run this tool only when a shader source changes, then review the
generated header together with the source changes.

Pipeline (reproducible from the same GLSL sources as the SPIR-V header):

1. glslangValidator: GLSL 450 -> SPIR-V.
2. spirv-cross: SPIR-V -> HLSL with one register space per descriptor set.
3. dxc: HLSL -> DXIL shader model 6.0.

spirv-cross maps Vulkan descriptor set N to HLSL register space N, which is
exactly the layout SDL3 GPU expects for DXIL: fragment sampled textures and
storage buffers in (t[n], space2), samplers in (s[n], space2), and uniform
buffers in (b[n], space3).
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SHADER_DIR = ROOT / "shaders"
OUTPUT = ROOT / "gpu2d_shaders_dxil.h"

SHADERS = {
    "kGpu2dVertex": ("gpu2d_v2.vert", "vert", "vs_6_0"),
    "kGpu2dRectVertex": ("gpu2d_v2_rect.vert", "vert", "vs_6_0"),
    "kGpu2dQuad": ("gpu2d_v2_quad.frag", "frag", "ps_6_0"),
    "kGpu2dGlyph": ("gpu2d_v2_glyph.frag", "frag", "ps_6_0"),
    "kGpu2dRect": ("gpu2d_v2_rect.frag", "frag", "ps_6_0"),
    "kGpu2dRectUnclipped": ("gpu2d_v2_rect_unclipped.frag", "frag", "ps_6_0"),
    "kGpu2dPath": ("gpu2d_v2_path.frag", "frag", "ps_6_0"),
    "kGpu2dLayer": ("gpu2d_v2_layer.frag", "frag", "ps_6_0"),
    "kGpu2dRecolor": ("gpu2d_v2_recolor.frag", "frag", "ps_6_0"),
    "kGpu2dBlur": ("gpu2d_v2_blur.frag", "frag", "ps_6_0"),
    "kGpu2dComposite": ("gpu2d_v2_composite.frag", "frag", "ps_6_0"),
    "kGpu2dOutput": ("gpu2d_v2_output.frag", "frag", "ps_6_0"),
    "kGpu2dBlit": ("gpu2d_v2_blit.frag", "frag", "ps_6_0"),
    "kGpu2dTile": ("gpu2d_v2_tile.frag", "frag", "ps_6_0"),
}


def find_tool(name: str, env_override: str) -> str | None:
    override = os.environ.get(env_override)
    if override:
        return override
    return shutil.which(name)


def find_dxc() -> str | None:
    override = find_tool("dxc", "DXC")
    if override:
        return override
    kits = os.environ.get("WindowsSdkDir")
    candidates: list[Path] = []
    if kits:
        candidates.append(Path(kits) / "bin")
    program_files = os.environ.get("ProgramFiles(x86)")
    if program_files:
        candidates.append(Path(program_files) / "Windows Kits" / "10" / "bin")
    for root in candidates:
        if not root.exists():
            continue
        for version in sorted(root.iterdir(), reverse=True):
            candidate = version / "x64" / "dxc.exe"
            if candidate.is_file():
                return str(candidate)
    return None


def emit_array(name: str, data: bytes) -> str:
    lines = [f"inline constexpr unsigned char {name}Dxil[] = {{"]
    for index in range(0, len(data), 12):
        chunk = data[index:index + 12]
        lines.append("    " + ", ".join(f"0x{byte:02x}" for byte in chunk) + ",")
    lines.append("};")
    lines.append(f"inline constexpr unsigned long long {name}Dxil_size = {len(data)}ull;")
    return "\n".join(lines)


def run(command: list[str]) -> int:
    result = subprocess.run(command, check=False, capture_output=True, text=True)
    if result.returncode != 0:
        print("command failed:", " ".join(command), file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        print(result.stderr, file=sys.stderr)
    return result.returncode


def main() -> int:
    glslang = find_tool("glslangValidator", "GLSLANG")
    if glslang is None:
        print("glslangValidator not found in PATH (or set GLSLANG)", file=sys.stderr)
        return 2
    spirv_cross = find_tool("spirv-cross", "SPIRV_CROSS")
    if spirv_cross is None:
        print("spirv-cross not found in PATH (or set SPIRV_CROSS)", file=sys.stderr)
        return 2
    dxc = find_dxc()
    if dxc is None:
        print("dxc not found in PATH, Windows SDK, or DXC", file=sys.stderr)
        return 2

    arrays: list[str] = []
    with tempfile.TemporaryDirectory() as temporary:
        temporary_path = Path(temporary)
        for symbol, (filename, stage, profile) in SHADERS.items():
            source = SHADER_DIR / filename
            spirv = temporary_path / f"{symbol}.spv"
            hlsl = temporary_path / f"{symbol}.hlsl"
            dxil = temporary_path / f"{symbol}.dxil"
            if run([glslang, "-V", "-S", stage, "-o", str(spirv), str(source)]) != 0:
                return 1
            if run([spirv_cross, str(spirv), "--hlsl", "--shader-model", "60", "--output",
                    str(hlsl)]) != 0:
                return 1
            if run([dxc, "-T", profile, "-E", "main", "-O3", "-Qstrip_reflect",
                    "-Qstrip_debug", "-Fo", str(dxil), str(hlsl)]) != 0:
                return 1
            arrays.append(emit_array(symbol, dxil.read_bytes()))

    text = [
        "// SPDX-FileCopyrightText: 2026 dingtongbin",
        "// SPDX-License-Identifier: Apache-2.0",
        "// GENERATED FILE - DO NOT EDIT.",
        "// Generated by src/render/gpu/build_dxil_shaders.py from the GLSL sources.",
        "#pragma once",
        "",
        "// clang-format off",
        "namespace wenyi::gpu_shaders {",
        "",
        "\n\n".join(arrays),
        "",
        "}  // namespace wenyi::gpu_shaders",
        "// clang-format on",
        "",
    ]
    rendered = "\n".join(text)
    if "--check" in sys.argv:
        current = OUTPUT.read_text(encoding="utf-8")
        if current != rendered:
            print(f"{OUTPUT.relative_to(ROOT.parent.parent.parent).as_posix()} is stale",
                  file=sys.stderr)
            return 1
        print(f"{OUTPUT.relative_to(ROOT.parent.parent.parent).as_posix()} is current")
        return 0
    OUTPUT.write_text(rendered, encoding="utf-8", newline="\n")
    print(f"wrote {OUTPUT.relative_to(ROOT.parent.parent.parent).as_posix()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
