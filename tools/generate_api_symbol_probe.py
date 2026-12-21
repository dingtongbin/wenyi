#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Generate a link-time probe for every frozen WY_API function."""

from __future__ import annotations

import re
import sys
from pathlib import Path

from check_api_freeze import c_functions


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: generate_api_symbol_probe.py <output.cpp> <header> [<header>...]",
              file=sys.stderr)
        return 2
    output = Path(sys.argv[1])
    headers = [Path(value) for value in sys.argv[2:]]
    functions: list[str] = []
    for header in headers:
        for declaration in c_functions(header.read_text(encoding="utf-8")):
            if declaration not in functions:
                functions.append(declaration)
    lines = [
        "// SPDX-FileCopyrightText: 2026 dingtongbin",
        "// SPDX-License-Identifier: Apache-2.0",
        "// GENERATED FILE - DO NOT EDIT.",
        "// Link-time check for every frozen public C ABI symbol.",
    ]
    for header in headers:
        lines.append(f'#include "wenyi/{header.name}"')
    lines.extend(["", "int main() {"])
    for declaration in functions:
        match = re.search(r"\b(wy(?:3d)?_[A-Za-z0-9_]+)\s*\(", declaration)
        if not match:
            continue
        lines.append(f"  auto* {match.group(1)}_fn = &{match.group(1)};")
        lines.append(f"  (void){match.group(1)}_fn;")
    lines.extend(["  return 0;", "}", ""])
    output.write_text("\n".join(lines), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
