#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Semantic client boundary check.

The composable C++ client framework and its official demo must not use the
legacy core C++ facade, private headers, raw box/text creation, the removed
ABI bridge, raw node APIs or any theme/theme-switch abstraction.

Forbidden names are matched against code only. Comments and string literals are
blanked first, so generated catalog documentation and prose that mention an API
name are not mistaken for a call. A negative fixture re-proves that real raw
calls are still rejected.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

SCAN_ROOTS = (
    ("clients/cpp", (".h", ".hpp", ".cpp")),
    ("examples/cpp_client_demo", (".h", ".hpp", ".cpp")),
)

FORBIDDEN_CODE = (
    (re.compile(r"wenyi\.hpp"), "legacy C++ facade"),
    (re.compile(r"widgets\.hpp"), "removed widgets facade"),
    (re.compile(r"core/internal\.h"), "private core header"),
    (re.compile(r"abi_bridge"), "removed ABI bridge"),
    (re.compile(r"wy_box_create"), "raw box creation"),
    (re.compile(r"wy_text_create"), "raw text creation"),
    (re.compile(r"wy_node_[A-Za-z0-9_]+"), "raw node API"),
    (re.compile(r"wenyi[-_]term"), "terminal emulator dependency"),
    (re.compile(r"extensions/term"), "terminal emulator dependency"),
    (re.compile(r"examples/(cpp_)?term_demo"), "terminal emulator demo"),
    (re.compile(r"Theme"), "component theme abstraction"),
    (re.compile(r"theme_"), "component theme abstraction"),
    (re.compile(r"set_theme"), "component theme abstraction"),
    (re.compile(r"use_theme"), "component theme abstraction"),
    (re.compile(r"theme_by_name"), "component theme abstraction"),
    (re.compile(r"--theme"), "component theme switch"),
    (re.compile(r"Density"), "component density abstraction"),
)

INCLUDE_RE = re.compile(r'(?m)^[ \t]*#[ \t]*include[ \t]*[<"]([^>"]+)[>"]')
INCLUDE_LINE_RE = re.compile(r"(?m)^[ \t]*#[ \t]*include[^\n]*")

RAW_PREFIXES = ('u8R"', 'uR"', 'UR"', 'LR"', 'R"')


def _blank(out: list[str], start: int, end: int) -> None:
    for index in range(start, end):
        if out[index] not in "\r\n":
            out[index] = " "


def sanitize(text: str, *, blank_literals: bool) -> str:
    """Blank comments (and optionally literals) while preserving line numbers."""
    out = list(text)
    index = 0
    length = len(text)
    while index < length:
        ch = text[index]
        if ch == "/" and index + 1 < length:
            if text[index + 1] == "/":
                end = text.find("\n", index)
                if end < 0:
                    end = length
                _blank(out, index, end)
                index = end
                continue
            if text[index + 1] == "*":
                end = text.find("*/", index + 2)
                end = length if end < 0 else end + 2
                _blank(out, index, end)
                index = end
                continue
        prefix = None
        if ch == "R" and text.startswith('R"', index):
            prefix = 'R"'
        elif ch in "uUL" and text.startswith(('u8R"', 'uR"', 'UR"', 'LR"'), index):
            prefix = next(
                value
                for value in RAW_PREFIXES
                if value != 'R"' and text.startswith(value, index)
            )
        if prefix is not None:
            delimiter_start = index + len(prefix)
            open_paren = text.find("(", delimiter_start)
            if open_paren >= 0 and open_paren - delimiter_start <= 16:
                delimiter = text[delimiter_start:open_paren]
                terminator = ")" + delimiter + '"'
                end = text.find(terminator, open_paren + 1)
                end = length if end < 0 else end + len(terminator)
                if blank_literals:
                    _blank(out, index, end)
                index = end
                continue
        is_literal = ch == '"'
        if ch == "'" and (index == 0 or not (text[index - 1].isalnum() or text[index - 1] == "_")):
            is_literal = True
        if is_literal:
            end = index + 1
            while end < length:
                if text[end] == "\\":
                    end += 2
                    continue
                if text[end] == ch:
                    end += 1
                    break
                end += 1
            if blank_literals:
                _blank(out, index, end)
            index = end
            continue
        index += 1
    return "".join(out)


def line_number(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def scan_text(text: str, label: str) -> list[str]:
    failures: list[str] = []
    comments_blanked = sanitize(text, blank_literals=False)
    for match in INCLUDE_RE.finditer(comments_blanked):
        include = match.group(1)
        for pattern, reason in FORBIDDEN_CODE:
            if pattern.search(include):
                failures.append(
                    f"{label}:{line_number(text, match.start())}: private include "
                    f"{include} ({reason})"
                )
                break
    code = INCLUDE_LINE_RE.sub(lambda match: " " * len(match.group(0)), comments_blanked)
    code = sanitize(code, blank_literals=True)
    for pattern, reason in FORBIDDEN_CODE:
        for match in pattern.finditer(code):
            failures.append(
                f"{label}:{line_number(code, match.start())}: forbidden "
                f"'{pattern.pattern}' ({reason})"
            )
    return failures


def scan_file(path: Path, root: Path) -> list[str]:
    relative = path.relative_to(root).as_posix()
    return scan_text(path.read_text(encoding="utf-8"), relative)


def scan_tree(root: Path) -> tuple[list[str], int]:
    failures: list[str] = []
    count = 0
    bridge = root / "clients" / "cpp" / "include" / "wenyi" / "client" / "abi_bridge.hpp"
    if bridge.exists():
        failures.append(
            f"{bridge.relative_to(root).as_posix()}: file must not exist "
            "(removed ABI bridge)"
        )
    for directory, suffixes in SCAN_ROOTS:
        base = root / directory
        if not base.is_dir():
            failures.append(f"{directory}: missing scan directory")
            continue
        for path in sorted(base.rglob("*")):
            if path.is_file() and path.suffix.lower() in suffixes:
                count += 1
                failures.extend(scan_file(path, root))
    return failures, count


def run_fixtures(root: Path) -> list[str]:
    fixtures = Path(__file__).resolve().parent / "fixtures"
    failures: list[str] = []
    negative = fixtures / "negative_raw_node_calls.cpp.txt"
    positive = fixtures / "positive_catalog_documentation.cpp.txt"
    if not negative.is_file():
        return [f"{negative}: negative boundary fixture is missing"]
    if not positive.is_file():
        return [f"{positive}: positive boundary fixture is missing"]

    negative_hits = scan_text(negative.read_text(encoding="utf-8"), negative.name)
    required = ("'wy_box_create'", "'wy_text_create'", "'wy_node_")
    for marker in required:
        if not any(marker in failure for failure in negative_hits):
            failures.append(
                f"{negative.name}: negative fixture did not reject {marker}"
            )
    decoy = [failure for failure in negative_hits if "Theme" in failure]
    if decoy:
        failures.append(
            f"{negative.name}: comment/string decoy was treated as code: {decoy[0]}"
        )

    positive_hits = scan_text(positive.read_text(encoding="utf-8"), positive.name)
    if positive_hits:
        failures.append(
            f"{positive.name}: documentation-only fixture was rejected: {positive_hits[0]}"
        )
    return failures


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[3])
    args = parser.parse_args()
    root = args.root.resolve()

    failures, count = scan_tree(root)
    failures.extend(run_fixtures(root))
    if failures:
        print("client boundary failed:")
        for failure in failures:
            print(f"  {failure}")
        return 1
    print(
        f"client boundary clean: {count} source files; "
        "comments and literals excluded; typed component events only"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
