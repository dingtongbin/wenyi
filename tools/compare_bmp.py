#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Compare two 32-bit BMP captures and optionally write a diff image.

This is intentionally dependency-free so AI/CI can diff deterministic software captures
without installing an image library.
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path


def read_bmp(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if len(data) < 54 or data[0:2] != b"BM":
        raise ValueError(f"{path}: not a BMP file")
    offset = struct.unpack_from("<I", data, 10)[0]
    width = struct.unpack_from("<i", data, 18)[0]
    raw_height = struct.unpack_from("<i", data, 22)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]
    compression = struct.unpack_from("<I", data, 30)[0]
    if bpp != 32 or compression != 0:
        raise ValueError(f"{path}: expected uncompressed 32-bit BMP, got {bpp}bpp/{compression}")
    height = abs(raw_height)
    stride = width * 4
    if offset + stride * height > len(data):
        raise ValueError(f"{path}: truncated pixel data")
    pixels = bytearray(stride * height)
    top_down = raw_height < 0
    for row in range(height):
        source_row = row if top_down else height - 1 - row
        start = offset + source_row * stride
        pixels[row * stride : (row + 1) * stride] = data[start : start + stride]
    return width, height, bytes(pixels)


def write_bmp(path: Path, width: int, height: int, pixels: bytes) -> None:
    stride = width * 4
    size = 54 + stride * height
    header = bytearray(54)
    header[0:2] = b"BM"
    struct.pack_into("<I", header, 2, size)
    struct.pack_into("<I", header, 10, 54)
    struct.pack_into("<I", header, 14, 40)
    struct.pack_into("<i", header, 18, width)
    struct.pack_into("<i", header, 22, height)
    struct.pack_into("<H", header, 26, 1)
    struct.pack_into("<H", header, 28, 32)
    struct.pack_into("<I", header, 34, stride * height)
    path.write_bytes(bytes(header) + pixels)


def compare(reference: Path, candidate: Path, diff_path: Path | None) -> dict:
    ref_w, ref_h, ref = read_bmp(reference)
    cand_w, cand_h, cand = read_bmp(candidate)
    if (ref_w, ref_h) != (cand_w, cand_h):
        raise ValueError(f"size mismatch: reference {ref_w}x{ref_h}, candidate {cand_w}x{cand_h}")

    total_abs = 0
    max_abs = 0
    diff_pixels = 0
    diff = bytearray(len(ref))
    for index in range(0, len(ref), 4):
        pixel_diff = 0
        for channel in range(3):
            delta = abs(ref[index + channel] - cand[index + channel])
            total_abs += delta
            max_abs = max(max_abs, delta)
            pixel_diff = max(pixel_diff, delta)
        if pixel_diff != 0:
            diff_pixels += 1
        if diff_path is not None:
            # Red intensity encodes the largest channel delta; alpha is always opaque.
            diff[index + 0] = 0
            diff[index + 1] = 0
            diff[index + 2] = min(255, pixel_diff * 4)
            diff[index + 3] = 255

    if diff_path is not None:
        write_bmp(diff_path, ref_w, ref_h, bytes(diff))

    samples = ref_w * ref_h * 3
    result = {
        "width": ref_w,
        "height": ref_h,
        "max_error": max_abs,
        "mean_error": total_abs / samples if samples else 0.0,
        "diff_pixels": diff_pixels,
        "pixel_count": ref_w * ref_h,
    }
    if diff_path is not None:
        result["diff"] = str(diff_path)
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--diff", type=Path, help="optional diff BMP output")
    parser.add_argument("--max-error", type=int, default=None,
                        help="exit 1 when max_error exceeds this value")
    args = parser.parse_args()
    try:
        result = compare(args.reference, args.candidate, args.diff)
    except (OSError, ValueError) as error:
        print(str(error), file=sys.stderr)
        return 2
    print(json.dumps(result, sort_keys=True))
    if args.max_error is not None and result["max_error"] > args.max_error:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
