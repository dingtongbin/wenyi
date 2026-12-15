#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Reject demo-local framework workarounds and private implementation access."""

from __future__ import annotations

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEMO_DIRS = (ROOT / "examples",)
SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}

# Demos are public-API consumers. Framework windows, events and present are the
# only host path, so SDL/Win32 headers and internal framework units are banned.
# The terminal emulator is an external project and is not part of this tree.
OS_HEADER_PARTS = ("SDL", "windows.h", "windowsx.h", "winuser.h", "wingdi.h",
                   "X11/", "wayland")
FORBIDDEN_INCLUDE_PARTS = (
    "src/",
    "core/",
    "paint/",
    "render/",
    "text/",
    "adapters/",
) + OS_HEADER_PARTS

FORBIDDEN_PATTERNS = (
    (re.compile(r"\bworkaround\b", re.IGNORECASE), "demo workaround marker"),
    (re.compile(r"\bframework\s+fix\b", re.IGNORECASE), "demo-local framework fix"),
    (re.compile(r"\bprivate\s+renderer\b", re.IGNORECASE), "private renderer access"),
    (re.compile(r"#\s*if\s+0\b"), "disabled code block"),
    (re.compile(r"\bTODO\s*\(\s*(?:demo|example)\s*\)", re.IGNORECASE),
     "demo-local TODO"),
)

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')


def check_file(path: Path) -> list[str]:
    failures: list[str] = []
    relative = path.relative_to(ROOT).as_posix()
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        match = INCLUDE_RE.match(line)
        if match:
            include = match.group(1)
            for part in FORBIDDEN_INCLUDE_PARTS:
                if part in include:
                    failures.append(f"{relative}:{number}: private include {include}")
                    break
        for pattern, reason in FORBIDDEN_PATTERNS:
            if pattern.search(line):
                failures.append(f"{relative}:{number}: {reason}")
    return failures


def main() -> int:
    failures: list[str] = []
    for directory in DEMO_DIRS:
        if not directory.exists():
            failures.append(f"{directory.relative_to(ROOT)}: missing demo directory")
            continue
        for path in sorted(directory.rglob("*")):
            if path.is_file() and path.suffix.lower() in SUFFIXES:
                failures.extend(check_file(path))
    if failures:
        print("demo isolation failed:")
        for failure in failures:
            print(f"  {failure}")
        return 1
    print("demo isolation ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
