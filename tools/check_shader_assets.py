#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Fail when committed SPIR-V/DXIL headers do not match their GLSL sources."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    commands = [
        [sys.executable, str(ROOT / "tools" / "build_gpu_shaders.py"), "--check"],
        [sys.executable, str(ROOT / "src" / "render" / "gpu" / "build_dxil_shaders.py"), "--check"],
    ]
    skipped = False
    for command in commands:
        result = subprocess.run(command, cwd=ROOT, check=False)
        if result.returncode == 2:
            skipped = True
            continue
        if result.returncode != 0:
            return result.returncode
    if skipped:
        print("shader asset check skipped: compiler toolchain unavailable")
        return 77
    print("shader assets are current")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
