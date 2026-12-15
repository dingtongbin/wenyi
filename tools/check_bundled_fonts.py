#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Verify the checked-in deterministic corpus fonts and their licenses."""

from __future__ import annotations

import hashlib
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FONT_DIR = ROOT / "assets" / "fonts"
SUMS = FONT_DIR / "SHA256SUMS"

EXPECTED_FONTS = (
    "NotoSansSC-Corpus.ttf",
    "NotoSansArabic-Corpus.ttf",
    "NotoEmoji-Corpus.ttf",
)
EXPECTED_LICENSES = (
    "NotoSansSC-OFL.txt",
    "NotoSansArabic-OFL.txt",
    "NotoEmoji-OFL.txt",
)
EXPECTED_TEXT = (
    "cjk.txt",
    "arabic.txt",
    "symbols.txt",
    "emoji.txt",
)
SFNT_MAGIC = (b"\x00\x01\x00\x00", b"OTTO", b"true", b"typ1")


def fail(errors: list[str], message: str) -> None:
    errors.append(message)


def parse_sums(errors: list[str]) -> dict[str, str]:
    if not SUMS.is_file():
        fail(errors, f"missing {SUMS.relative_to(ROOT)}")
        return {}
    entries: dict[str, str] = {}
    for number, line in enumerate(SUMS.read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split("  ", 1)
        if len(parts) != 2:
            parts = line.split(" ", 1)
        if len(parts) != 2 or len(parts[0]) != 64:
            fail(errors, f"{SUMS.relative_to(ROOT)}:{number}: invalid checksum line")
            continue
        digest, name = parts[0].lower(), parts[1].strip().lstrip("*")
        if name in entries:
            fail(errors, f"{SUMS.relative_to(ROOT)}:{number}: duplicate entry {name}")
            continue
        entries[name] = digest
    return entries


def main() -> int:
    errors: list[str] = []
    if not FONT_DIR.is_dir():
        print(f"bundled fonts failed: missing {FONT_DIR.relative_to(ROOT)}")
        return 1
    sums = parse_sums(errors)
    for name in EXPECTED_FONTS + EXPECTED_LICENSES:
        if name not in sums:
            fail(errors, f"SHA256SUMS: missing {name}")
            continue
        path = FONT_DIR / name
        if not path.is_file():
            fail(errors, f"missing {path.relative_to(ROOT)}")
            continue
        data = path.read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        if digest != sums[name]:
            fail(errors, f"{path.relative_to(ROOT)}: sha256 mismatch")
        if name in EXPECTED_FONTS:
            if len(data) < 1024:
                fail(errors, f"{path.relative_to(ROOT)}: suspiciously small font")
            if not any(data.startswith(magic) for magic in SFNT_MAGIC):
                fail(errors, f"{path.relative_to(ROOT)}: not an sfnt font")
        if name in EXPECTED_LICENSES and b"SIL OPEN FONT LICENSE" not in data:
            fail(errors, f"{path.relative_to(ROOT)}: not the expected OFL text")
    if not (FONT_DIR / "FONT_LICENSES.md").is_file():
        fail(errors, "missing assets/fonts/FONT_LICENSES.md")
    for name in EXPECTED_TEXT:
        entry = "corpus/" + name
        if entry not in sums:
            fail(errors, f"SHA256SUMS: missing {entry}")
            continue
        path = FONT_DIR / "corpus" / name
        if not path.is_file():
            fail(errors, f"missing {path.relative_to(ROOT)}")
            continue
        if hashlib.sha256(path.read_bytes()).hexdigest() != sums[entry]:
            fail(errors, f"{path.relative_to(ROOT)}: sha256 mismatch")
    if errors:
        print("bundled fonts failed:")
        for error in errors:
            print(f"  {error}")
        return 1
    print(f"bundled fonts ok: {len(EXPECTED_FONTS)} fonts, "
          f"{len(EXPECTED_LICENSES)} license files, {len(EXPECTED_TEXT)} corpus texts, "
          f"{len(sums)} checksums")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
