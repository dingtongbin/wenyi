#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Build and run the 32-bit public-struct layout probe.

The probe is compiled with a real 32-bit toolchain, not inferred from the
64-bit lock. Returns 77 when no 32-bit compiler is available so CTest records a
skip instead of silently weakening the gate.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def compiler() -> Path | None:
    # The frozen layout32 lock is the Windows x86 ABI. A native 32-bit Windows
    # compiler is required; a host 64-bit g++ or an unrunnable cross binary must
    # not silently produce a different layout.
    if sys.platform != "win32":
        return None
    candidates = [
        shutil.which("i686-w64-mingw32-g++"),
        r"C:\msys64\mingw32\bin\g++.exe",
    ]
    for candidate in candidates:
        if not candidate or not Path(candidate).exists():
            continue
        target = subprocess.run(
            [candidate, "-dumpmachine"], capture_output=True, text=True, check=False
        ).stdout.strip().lower()
        if "i686" in target or "i386" in target:
            return Path(candidate)
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe64", default=str(ROOT / "build" / "dev" / "wenyi_layout_probe.exe"))
    parser.add_argument("--update", action="store_true")
    args = parser.parse_args()

    gxx = compiler()
    if gxx is None:
        print("32-bit layout probe skipped: no i686 C++ compiler")
        return 77
    env = os.environ.copy()
    env["PATH"] = str(gxx.parent) + os.pathsep + env.get("PATH", "")
    with tempfile.TemporaryDirectory(prefix="wenyi-layout32-") as temporary:
        output = Path(temporary) / "wenyi_layout_probe32.exe"
        command = [
            str(gxx), "-std=c++20", "-I", str(ROOT / "include"),
            str(ROOT / "tests" / "abi" / "layout_probe.cpp"), "-o", str(output),
        ]
        result = subprocess.run(command, env=env, check=False)
        if result.returncode != 0:
            print("32-bit layout probe failed to compile", file=sys.stderr)
            return result.returncode
        verify = [
            sys.executable, str(ROOT / "tools" / "check_api_freeze.py"),
            "--layout-probe32", str(output),
        ]
        if args.update:
            verify.extend(["--update", "--layout-probe", str(Path(args.probe64))])
        return subprocess.run(verify, env=env, check=False).returncode


if __name__ == "__main__":
    raise SystemExit(main())
