#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Dependency-free PNG/RGBA capture helpers for Chromium parity checks.

The comparison semantics match tools/check_chromium_reference.py:
  * max/mean are computed over all RGB channel samples;
  * mismatch_gt32 is the fraction of RGB channel samples with |delta| > 32;
  * diff_pixels counts pixels where any RGB channel differs at all.
"""

from __future__ import annotations

import json
import operator
import struct
import zlib
from pathlib import Path
from typing import Optional


def decode_png(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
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
        raise ValueError(f"{path}: unsupported PNG format depth={bit_depth} color={color_type}")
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
        if filter_type == 0:
            pass
        elif filter_type == 1:
            for index in range(channels, stride):
                row[index] = (row[index] + row[index - channels]) & 0xFF
        elif filter_type == 2:
            for index in range(stride):
                row[index] = (row[index] + previous[index]) & 0xFF
        elif filter_type == 3:
            for index in range(stride):
                left = row[index - channels] if index >= channels else 0
                row[index] = (row[index] + ((left + previous[index]) >> 1)) & 0xFF
        elif filter_type == 4:
            for index in range(stride):
                left = row[index - channels] if index >= channels else 0
                up = previous[index]
                upper_left = previous[index - channels] if index >= channels else 0
                estimate = left + up - upper_left
                pa = abs(estimate - left)
                pb = abs(estimate - up)
                pc = abs(estimate - upper_left)
                predictor = left if pa <= pb and pa <= pc else (up if pb <= pc else upper_left)
                row[index] = (row[index] + predictor) & 0xFF
        else:
            raise ValueError(f"{path}: unsupported PNG filter {filter_type}")
        if channels == 4:
            pixels.extend(row)
        else:
            for index in range(0, len(row), 3):
                pixels.extend(row[index : index + 3])
                pixels.append(255)
        previous = row
    return width, height, bytes(pixels)


def load_capture(
    path: Path, width: Optional[int] = None, height: Optional[int] = None
) -> tuple[int, int, bytes]:
    suffix = path.suffix.lower()
    if suffix == ".png":
        png_width, png_height, pixels = decode_png(path)
        if width is not None and height is not None and (png_width, png_height) != (width, height):
            raise ValueError(
                f"{path}: expected {width}x{height}, got {png_width}x{png_height}"
            )
        return png_width, png_height, pixels
    if suffix == ".rgba":
        if width is None or height is None:
            raise ValueError(f"{path}: raw RGBA input requires width and height")
        pixels = path.read_bytes()
        expected = width * height * 4
        if len(pixels) != expected:
            raise ValueError(
                f"{path}: raw RGBA size {len(pixels)} does not match {width}x{height}x4={expected}"
            )
        return width, height, pixels
    raise ValueError(f"{path}: unsupported capture extension {suffix or '<none>'}")


def _png_chunk(kind: bytes, payload: bytes) -> bytes:
    body = kind + payload
    return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def write_png(path: Path, width: int, height: int, rgba: bytes) -> None:
    if len(rgba) != width * height * 4:
        raise ValueError("write_png expects packed 8-bit RGBA pixels")
    stride = width * 4
    raw = bytearray()
    for row in range(height):
        raw.append(0)
        raw.extend(rgba[row * stride : (row + 1) * stride])
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", header)
        + _png_chunk(b"IDAT", zlib.compress(bytes(raw), 6))
        + _png_chunk(b"IEND", b"")
    )


def write_diff_png(path: Path, reference: bytes, candidate: bytes, width: int, height: int) -> None:
    out = bytearray(width * height * 4)
    stride = width * 4
    for y in range(height):
        row = y * stride
        for x in range(width):
            index = row + x * 4
            delta = max(
                abs(reference[index] - candidate[index]),
                abs(reference[index + 1] - candidate[index + 1]),
                abs(reference[index + 2] - candidate[index + 2]),
            )
            # Blue/red heat map: unchanged pixels are black, bright deltas are hot.
            out[index] = min(255, delta * 4)
            out[index + 1] = 255 if delta > 32 else 0
            out[index + 2] = 64 if delta else 0
            out[index + 3] = 255
    write_png(path, width, height, bytes(out))


def sha256_file(path: Path) -> str:
    import hashlib

    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def _region_metrics(
    reference: bytes,
    candidate: bytes,
    width: int,
    height: int,
    rect: list[int] | tuple[int, int, int, int],
) -> dict:
    if len(rect) != 4:
        raise ValueError(f"region rectangle must have 4 entries: {rect}")
    x, y, w, h = (int(value) for value in rect)
    if w <= 0 or h <= 0 or x < 0 or y < 0 or x + w > width or y + h > height:
        raise ValueError(f"region {rect} is outside {width}x{height}")
    total = 0
    maximum = 0
    large = 0
    diff_pixels = 0
    min_x = width
    min_y = height
    max_x = -1
    max_y = -1
    stride = width * 4
    rows = range(y, y + h)
    for row in rows:
        row_start = row * stride
        start = row_start + x * 4
        stop = row_start + (x + w) * 4
        d0 = list(map(abs, map(operator.sub, reference[start:stop:4], candidate[start:stop:4])))
        d1 = list(
            map(abs, map(operator.sub, reference[start + 1 : stop : 4], candidate[start + 1 : stop : 4]))
        )
        d2 = list(
            map(abs, map(operator.sub, reference[start + 2 : stop : 4], candidate[start + 2 : stop : 4]))
        )
        row_total = sum(d0) + sum(d1) + sum(d2)
        total += row_total
        if row_total:
            row_max = max(max(d0), max(d1), max(d2))
            if row_max > maximum:
                maximum = row_max
            row_large = (
                sum(1 for value in d0 if value > 32)
                + sum(1 for value in d1 if value > 32)
                + sum(1 for value in d2 if value > 32)
            )
            large += row_large
            for offset, (a, b, c) in enumerate(zip(d0, d1, d2)):
                if a or b or c:
                    diff_pixels += 1
                    if a > 32 or b > 32 or c > 32:
                        px = x + offset
                        if px < min_x:
                            min_x = px
                        if px > max_x:
                            max_x = px
                        if row < min_y:
                            min_y = row
                        if row > max_y:
                            max_y = row
    samples = w * h * 3
    bbox = [min_x, min_y, max_x, max_y] if max_x >= 0 else None
    return {
        "rect": [x, y, w, h],
        "max": maximum,
        "mean": total / samples if samples else 0.0,
        "mismatch_gt32": large / samples if samples else 0.0,
        "diff_pixels": diff_pixels,
        "diff_pixels_ratio": diff_pixels / (w * h) if w * h else 0.0,
        "mismatch_bbox_gt32": bbox,
    }


def compare_images(
    reference: bytes,
    candidate: bytes,
    width: int,
    height: int,
    regions: Optional[dict[str, list[int]]] = None,
) -> dict:
    if len(reference) != width * height * 4 or len(candidate) != width * height * 4:
        raise ValueError("capture dimensions do not match packed RGBA buffers")
    report = {
        "width": width,
        "height": height,
        "regions": {},
    }
    global_metrics = _region_metrics(reference, candidate, width, height, [0, 0, width, height])
    report.update(
        {
            "max": global_metrics["max"],
            "mean": global_metrics["mean"],
            "mismatch_gt32": global_metrics["mismatch_gt32"],
            "diff_pixels": global_metrics["diff_pixels"],
            "diff_pixels_ratio": global_metrics["diff_pixels_ratio"],
            "mismatch_bbox_gt32": global_metrics["mismatch_bbox_gt32"],
        }
    )
    if regions:
        for name, rect in regions.items():
            report["regions"][name] = _region_metrics(reference, candidate, width, height, rect)
    return report


def load_regions(path: Path, scene_key: str) -> dict[str, list[int]]:
    data = json.loads(path.read_text(encoding="utf-8"))
    if scene_key not in data:
        raise ValueError(f"{path}: scene key {scene_key!r} not found")
    regions = data[scene_key]
    if not isinstance(regions, dict) or not regions:
        raise ValueError(f"{path}: scene {scene_key!r} has no regions")
    return regions
