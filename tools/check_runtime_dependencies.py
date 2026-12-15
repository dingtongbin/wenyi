#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Reject forbidden runtime renderer dependencies."""

from __future__ import annotations

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FORBIDDEN = re.compile(
    r"\b(skia|chromium|webview|thorvg|libskia|flutter_engine)\b", re.IGNORECASE
)


def main() -> int:
    failures: list[str] = []
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    for line_number, line in enumerate(cmake.splitlines(), 1):
        if "target_link_libraries" in line and FORBIDDEN.search(line):
            failures.append(f"CMakeLists.txt:{line_number}: {line.strip()}")
    for directory in (ROOT / "src", ROOT / "include"):
        for path in directory.rglob("*"):
            if path.suffix.lower() not in {".h", ".hpp", ".cpp", ".c"}:
                continue
            for line_number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                match = re.match(r"\s*#include\s+[<\"]([^>\"]+)", line)
                if match and FORBIDDEN.search(match.group(1)):
                    failures.append(f"{path.relative_to(ROOT).as_posix()}:{line_number}: {line.strip()}")
    if failures:
        print("forbidden runtime dependency:")
        for failure in failures:
            print(f"  {failure}")
        return 1
    print("runtime dependency boundary ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
