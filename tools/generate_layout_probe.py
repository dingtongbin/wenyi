#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Generate the C ABI layout probe from the frozen public headers.

The probe deliberately prints sizes/alignments/field offsets instead of using
static_asserts so the API-freeze checker can compare the same numbers across
build presets and compilers.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def fields_of(body: str) -> list[str]:
    fields: list[str] = []
    for line in body.splitlines():
        line = line.strip()
        if not line or line.startswith("#") or line == "};":
            continue
        if not line.endswith(";"):
            continue
        declaration = line[:-1].strip()
        if declaration.startswith("typedef") or declaration.startswith("struct"):
            continue
        # Public descriptors use comma-separated scalar declarations such as
        # `uint8_t r, g, b, a;`. Split them so every field gets an offset.
        for part in re.split(r",(?![^[]*\])", declaration):
            match = re.search(r"([A-Za-z_][A-Za-z0-9_]*)\s*(?:\[[^\]]*\])?\s*$", part.strip())
            if match:
                fields.append(match.group(1))
    return fields


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: generate_layout_probe.py <output.cpp> <header> [<header>...]", file=sys.stderr)
        return 2
    output = Path(sys.argv[1])
    headers = [Path(value) for value in sys.argv[2:]]
    lines = [
        "// SPDX-FileCopyrightText: 2026 dingtongbin",
        "// SPDX-License-Identifier: Apache-2.0",
        "// GENERATED FILE - DO NOT EDIT.",
        "// Regenerate with tools/generate_layout_probe.py after an intentional API update.",
        "#include <cstddef>",
        "#include <cstdio>",
        "",
    ]
    for header in headers:
        lines.append(f'#include "wenyi/{header.name}"')
    lines.extend(
        [
            "",
            "int main() {",
            '  std::printf("{\\"structs\\":[");',
            "  bool first_struct = true;",
        ]
    )
    for header in headers:
        source = strip_comments(header.read_text(encoding="utf-8"))
        structs = re.findall(
            r"typedef\s+struct\s+([A-Za-z_][A-Za-z0-9_]*)\s*\{(.*?)\}\s*\1\s*;",
            source,
            flags=re.DOTALL,
        )
        for name, body in structs:
            fields = fields_of(body)
            if not fields:
                continue
            lines.append("  if (!first_struct) std::printf(\",\");")
            lines.append("  first_struct = false;")
            lines.append(
                f'  std::printf("{{\\"name\\":\\"{name}\\",\\"size\\":%zu,\\"align\\":%zu,\\"offsets\\":{{",'
                " sizeof(" + name + "), alignof(" + name + "));"
            )
            for index, field in enumerate(fields):
                comma = "," if index + 1 < len(fields) else ""
                lines.append(
                    f'  std::printf("\\"{field}\\":%zu{comma}", offsetof({name}, {field}));'
                )
            lines.append('  std::printf("}}");')
    lines.extend(
        [
            '  std::printf("]}");',
            "  return 0;",
            "}",
            "",
        ]
    )
    output.write_text("\n".join(lines), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
