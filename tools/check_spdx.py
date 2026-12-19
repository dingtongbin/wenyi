#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Check SPDX license identifiers on hand-written repository sources."""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".py", ".go", ".vert", ".frag", ".glsl"}
SKIP_PARTS = {"build", ".cxx", ".git", ".opencode", "third_party", "assets"}
REQUIRED = (
    "SPDX-License-Identifier: Apache-2.0",
    "SPDX-FileCopyrightText:",
)
EXPLICIT_LICENSES = {
    "src/text/font_data.cpp": "SPDX-License-Identifier: OFL-1.1",
    "src/text/font_data.h": "SPDX-License-Identifier: OFL-1.1",
    "src/render/gpu/gpu2d_shaders.h": "SPDX-License-Identifier: Apache-2.0",
}


def eligible(path: Path) -> bool:
    if path.suffix.lower() not in SOURCE_SUFFIXES:
        return False
    relative = path.relative_to(ROOT)
    if any(part in SKIP_PARTS for part in relative.parts):
        return False
    return True


def main() -> int:
    failures: list[str] = []
    for path in sorted(ROOT.rglob("*")):
        if not path.is_file() or not eligible(path):
            continue
        relative = path.relative_to(ROOT).as_posix()
        lines = path.read_text(encoding="utf-8").splitlines()[:5]
        head = "\n".join(lines)
        required = EXPLICIT_LICENSES.get(relative, REQUIRED[0])
        if required not in head or "SPDX-FileCopyrightText:" not in head:
            failures.append(relative)
    if failures:
        print("missing SPDX header:")
        for relative in failures:
            print(f"  {relative}")
        return 1
    print("spdx headers ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
