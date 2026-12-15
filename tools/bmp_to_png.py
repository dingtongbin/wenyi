#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Convert a 32-bit BMP capture to PNG without external image libraries."""

from __future__ import annotations

import argparse
import struct
import sys
import zlib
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
        raise ValueError(f"{path}: expected uncompressed 32-bit BMP")
    height = abs(raw_height)
    stride = width * 4
    pixels = bytearray(stride * height)
    top_down = raw_height < 0
    for row in range(height):
        source_row = row if top_down else height - 1 - row
        start = offset + source_row * stride
        pixels[row * stride : (row + 1) * stride] = data[start : start + stride]
    return width, height, bytes(pixels)


def chunk(kind: bytes, payload: bytes) -> bytes:
    body = kind + payload
    return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def write_png(path: Path, width: int, height: int, bgra: bytes) -> None:
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        row = bgra[y * width * 4 : (y + 1) * width * 4]
        for x in range(width):
            raw.extend((row[x * 4 + 2], row[x * 4 + 1], row[x * 4 + 0], row[x * 4 + 3]))
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 6))
        + chunk(b"IEND", b"")
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        width, height, pixels = read_bmp(args.input)
        write_png(args.output, width, height, pixels)
    except (OSError, ValueError) as error:
        print(str(error), file=sys.stderr)
        return 2
    print(f"{args.output} ({width}x{height})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
