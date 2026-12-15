#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Reject CJK characters inside C/C++ comments.

String and character literals are ignored. Documentation and UI strings may be
non-English; only code comments must be English.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

CJK_RANGES = (
    (0x2E80, 0x2EFF),
    (0x3000, 0x303F),
    (0x3040, 0x30FF),
    (0x3400, 0x4DBF),
    (0x4E00, 0x9FFF),
    (0xF900, 0xFAFF),
    (0xFF00, 0xFFEF),
    (0x20000, 0x2FA1F),
)


def is_cjk(ch: str) -> bool:
    code = ord(ch)
    return any(start <= code <= end for start, end in CJK_RANGES)


def scan_file(path: Path) -> list[tuple[int, str]]:
    text = path.read_text(encoding="utf-8")
    issues: list[tuple[int, str]] = []
    in_line_comment = False
    in_block_comment = False
    in_string = False
    in_char = False
    escape = False
    line = 1
    reported_line = 0
    lines = text.splitlines()

    def report() -> None:
        nonlocal reported_line
        if reported_line != line:
            reported_line = line
            issues.append((line, lines[line - 1]))

    for i, ch in enumerate(text):
        if ch == "\n":
            if in_line_comment:
                in_line_comment = False
            line += 1
            escape = False
            continue

        if in_line_comment:
            if is_cjk(ch):
                report()
            continue

        if in_block_comment:
            if ch == "*" and i + 1 < len(text) and text[i + 1] == "/":
                in_block_comment = False
            elif is_cjk(ch):
                report()
            continue

        if in_string or in_char:
            if escape:
                escape = False
            elif ch == "\\":
                escape = True
            elif in_string and ch == '"':
                in_string = False
            elif in_char and ch == "'":
                in_char = False
            continue

        if ch == "/" and i + 1 < len(text):
            nxt = text[i + 1]
            if nxt == "/":
                in_line_comment = True
                continue
            if nxt == "*":
                in_block_comment = True
                continue

        if ch == '"':
            in_string = True
        elif ch == "'":
            in_char = True

    return issues


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "paths", nargs="*", default=["include", "src", "tests", "examples", "extensions"]
    )
    args = parser.parse_args()

    roots = [Path(p) for p in args.paths]
    files: list[Path] = []
    for root in roots:
        if root.is_file():
            files.append(root)
        elif root.is_dir():
            files.extend(root.rglob("*.h"))
            files.extend(root.rglob("*.hpp"))
            files.extend(root.rglob("*.cpp"))
            files.extend(root.rglob("*.cc"))

    failures = 0
    for path in sorted(set(files)):
        for line, text in scan_file(path):
            failures += 1
            print(f"{path}:{line}: CJK comment: {text.strip()}", file=sys.stderr)
    if failures:
        print(f"{failures} CJK comment line(s) found", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
