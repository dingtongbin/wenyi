#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Compare the committed Chromium reference crop with the software golden.

The reference is generated offline with Chrome headless from
`tests/golden/chromium_scene.html`. It is an independent visual reference, not
a pixel oracle; the budget is therefore documented in `docs/ACCEPTANCE.md` and
recorded as a diff artifact.
"""

from __future__ import annotations

import json
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REFERENCE = ROOT / "tests" / "golden" / "reference" / "chromium_640x480.png"
BASELINE = ROOT / "tests" / "golden" / "baseline" / "golden_640x480.rgba"
ARTIFACTS = ROOT / "build" / "acceptance" / "REL-001"


def decode_png(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    offset = 8
    width = height = 0
    bit_depth = color_type = interlace = 0
    compressed = bytearray()
    while offset + 8 <= len(data):
        length = struct.unpack(">I", data[offset : offset + 4])[0]
        chunk = data[offset + 4 : offset + 8]
        payload = data[offset + 8 : offset + 8 + length]
        offset += 12 + length
        if chunk == b"IHDR":
            width, height, bit_depth, color_type, _, _, interlace = struct.unpack(
                ">IIBBBBB", payload
            )
        elif chunk == b"IDAT":
            compressed.extend(payload)
        elif chunk == b"IEND":
            break
    if bit_depth != 8 or interlace != 0 or color_type not in (2, 6):
        raise ValueError(f"unsupported PNG format: depth={bit_depth} color={color_type}")
    channels = 4 if color_type == 6 else 3
    raw = zlib.decompress(bytes(compressed))
    stride = width * channels
    pixels = bytearray()
    previous = bytearray(stride)
    position = 0
    for _ in range(height):
        filter_type = raw[position]
        position += 1
        row = bytearray(raw[position : position + stride])
        position += stride
        for index in range(stride):
            left = row[index - channels] if index >= channels else 0
            up = previous[index]
            upper_left = previous[index - channels] if index >= channels else 0
            if filter_type == 0:
                value = row[index]
            elif filter_type == 1:
                value = row[index] + left
            elif filter_type == 2:
                value = row[index] + up
            elif filter_type == 3:
                value = row[index] + ((left + up) // 2)
            elif filter_type == 4:
                estimate = left + up - upper_left
                pa = abs(estimate - left)
                pb = abs(estimate - up)
                pc = abs(estimate - upper_left)
                predictor = left if pa <= pb and pa <= pc else (up if pb <= pc else upper_left)
                value = row[index] + predictor
            else:
                raise ValueError(f"unsupported PNG filter {filter_type}")
            row[index] = value & 0xFF
        if channels == 4:
            pixels.extend(row)
        else:
            for index in range(0, len(row), 3):
                pixels.extend(row[index : index + 3])
                pixels.append(255)
        previous = row
    return width, height, bytes(pixels)


def main() -> int:
    width, height, reference = decode_png(REFERENCE)
    baseline = BASELINE.read_bytes()
    expected = 640 * 480 * 4
    if width != 640 or height != 480 or len(baseline) != expected:
        print(f"reference dimensions invalid: {width}x{height} baseline={len(baseline)}")
        return 1
    if len(reference) != expected:
        print(f"decoded reference size invalid: {len(reference)}")
        return 1
    total = 0
    maximum = 0
    large = 0
    for index in range(0, expected, 4):
        for channel in range(3):
            diff = abs(reference[index + channel] - baseline[index + channel])
            total += diff
            maximum = max(maximum, diff)
            if diff > 32:
                large += 1
    samples = 640 * 480 * 3
    mean = total / samples
    mismatch = large / samples
    ARTIFACTS.mkdir(parents=True, exist_ok=True)
    (ARTIFACTS / "chromium_diff.json").write_text(
        json.dumps(
            {
                "reference": str(REFERENCE.relative_to(ROOT)),
                "baseline": str(BASELINE.relative_to(ROOT)),
                "max": maximum,
                "mean": mean,
                "mismatch_gt32": mismatch,
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    print(
        f"chromium reference: size={width}x{height} max={maximum} mean={mean:.3f} "
        f"mismatch_gt32={mismatch:.4f}"
    )
    # The CSS/SVG reference is intentionally independent; this budget catches
    # missing/blank/wrong-scene captures without pretending it is a pixel oracle.
    if mean > 8.0 or mismatch > 0.05:
        print("chromium reference diff exceeded documented budget", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
