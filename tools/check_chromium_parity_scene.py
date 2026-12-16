#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Offline Chromium parity gate for the deterministic self-drawn scene.

Runs the compiled wenyi scene capture, validates the committed Chrome reference
provenance, compares the captures per feature region, and checks the layout box
geometry. No Chrome executable or network access is required at test time.
"""

from __future__ import annotations

import argparse
import json
import math
import subprocess
import sys
from pathlib import Path

from visual_parity import compare_images, decode_png, load_regions, sha256_file

ROOT = Path(__file__).resolve().parents[1]


def display_path(path: Path) -> str:
    try:
        return str(path.relative_to(ROOT)).replace("\\", "/")
    except ValueError:
        return str(path)


REFERENCE = ROOT / "tests" / "golden" / "reference" / "chromium_parity_640x480.png"
SCENE = ROOT / "tests" / "golden" / "chromium_parity_scene.html"
REGIONS = ROOT / "tests" / "golden" / "chromium_regions.json"

MAX_MEAN = 8.0
MAX_MISMATCH_GT32 = 0.05
# Glyph antialiasing differs between Chrome Windows (DirectWrite), Chrome Linux
# (FreeType) and wenyi (FreeType): Chrome Windows vs Linux already measures
# mismatch_gt32=0.077 in the text strip. Keep the global 0.05 budget and use
# this documented text-strip tolerance only for font rasterization, paired with
# the bright-pixel text extent check below so placement/content cannot drift.
TEXT_REGION = "text"
TEXT_MAX_MISMATCH_GT32 = 0.12
TEXT_MAX_BBOX_EDGE_DELTA = 2

EXPECTED_LAYOUT_BOX = {"x": 16.0, "y": 24.0, "w": 138.0, "h": 100.0}
CELL_WIDTH = (138.0 - 2.0 * 2.0 - 2.0 * 8.0 - 2.0 * 8.0) / 3.0
EXPECTED_CELLS = [
    {"x": 26.0 + index * (CELL_WIDTH + 8.0), "y": 34.0, "w": CELL_WIDTH, "h": 80.0}
    for index in range(3)
]


def validate_provenance(metadata_path: Path, reference: Path, scene: Path,
                        width: int, height: int) -> dict:
    if not metadata_path.is_file():
        raise ValueError(f"reference metadata missing: {metadata_path}")
    metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
    for key in ("scene_sha256", "output_sha256", "width", "height", "flags", "chrome_version",
                "platform"):
        if key not in metadata:
            raise ValueError(f"{metadata_path}: missing metadata field {key!r}")
    expected_scene = sha256_file(scene)
    if metadata["scene_sha256"] != expected_scene:
        raise ValueError(
            f"{metadata_path}: scene hash mismatch; metadata={metadata['scene_sha256']} "
            f"scene={expected_scene}"
        )
    expected_output = sha256_file(reference)
    if metadata["output_sha256"] != expected_output:
        raise ValueError(
            f"{metadata_path}: reference PNG hash mismatch; metadata={metadata['output_sha256']} "
            f"file={expected_output}"
        )
    if (metadata["width"], metadata["height"]) != (width, height):
        raise ValueError(
            f"{metadata_path}: dimensions {metadata['width']}x{metadata['height']} "
            f"do not match reference {width}x{height}"
        )
    if not isinstance(metadata["flags"], list) or "--headless=new" not in metadata["flags"]:
        raise ValueError(f"{metadata_path}: missing pinned headless flags")
    return metadata


def bright_bbox(pixels: bytes, width: int, rect: list[int], threshold: int = 200) -> dict:
    x, y, w, h = rect
    min_x = width
    min_y = y + h
    max_x = -1
    max_y = -1
    count = 0
    stride = width * 4
    for row in range(y, y + h):
        row_start = row * stride
        for col in range(x, x + w):
            index = row_start + col * 4
            if (
                pixels[index] >= threshold
                and pixels[index + 1] >= threshold
                and pixels[index + 2] >= threshold
            ):
                count += 1
                if col < min_x:
                    min_x = col
                if col > max_x:
                    max_x = col
                if row < min_y:
                    min_y = row
                if row > max_y:
                    max_y = row
    if count == 0:
        return {"count": 0, "bbox": None}
    return {"count": count, "bbox": [min_x, min_y, max_x, max_y]}


def check_text_extent(reference: bytes, candidate: bytes, width: int,
                      rect: list[int]) -> tuple[dict, list[str]]:
    errors = []
    ref_extent = bright_bbox(reference, width, rect)
    cand_extent = bright_bbox(candidate, width, rect)
    result = {"reference": ref_extent, "candidate": cand_extent}
    if ref_extent["bbox"] is None or cand_extent["bbox"] is None:
        errors.append("text bright-pixel extent is empty")
        return result, errors
    edge_delta = max(
        abs(a - b) for a, b in zip(ref_extent["bbox"], cand_extent["bbox"])
    )
    result["max_edge_delta"] = edge_delta
    if edge_delta > TEXT_MAX_BBOX_EDGE_DELTA:
        errors.append(f"text extent shifted by {edge_delta}px")
    ref_count = ref_extent["count"]
    cand_count = cand_extent["count"]
    if ref_count > 0 and (cand_count < ref_count * 0.5 or cand_count > ref_count * 2.0):
        errors.append(f"text coverage changed: reference={ref_count} candidate={cand_count}")
    return result, errors


def check_rect(actual: dict, expected: dict, label: str) -> list[str]:
    errors = []
    for key in ("x", "y", "w", "h"):
        if not isinstance(actual, dict) or key not in actual:
            errors.append(f"{label}: missing {key}")
            continue
        if not math.isfinite(actual[key]) or abs(actual[key] - expected[key]) > 0.05:
            errors.append(
                f"{label}.{key}: got {actual[key]} expected {expected[key]:.4f}"
            )
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--reference", type=Path, default=REFERENCE)
    parser.add_argument("--metadata", type=Path, default=None)
    parser.add_argument("--scene", type=Path, default=SCENE)
    parser.add_argument("--regions", type=Path, default=REGIONS)
    parser.add_argument("--scene-key", default="chromium_parity_scene")
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument(
        "--text-backend",
        choices=("freetype", "stb-fallback"),
        default="freetype",
        help="FreeType builds verify text rasterization; stb fallback builds only verify text presence",
    )
    args = parser.parse_args()

    reference_path = args.reference.resolve()
    scene_path = args.scene.resolve()
    metadata_path = (
        args.metadata.resolve() if args.metadata is not None else reference_path.with_suffix(".json")
    )
    work_dir = args.work_dir.resolve()
    work_dir.mkdir(parents=True, exist_ok=True)
    rgba_path = work_dir / "wenyi_chromium_parity_640x480.rgba"
    layout_path = work_dir / "wenyi_chromium_parity_layout.json"
    tree_path = work_dir / "wenyi_chromium_parity_tree.json"
    for stale in (rgba_path, layout_path, tree_path):
        if stale.exists():
            stale.unlink()

    try:
        width, height, reference = decode_png(reference_path)
        if (width, height) != (640, 480):
            raise ValueError(f"reference dimensions invalid: {width}x{height}")
        metadata = validate_provenance(metadata_path, reference_path, scene_path, width, height)
        result = subprocess.run(
            [str(args.exe), str(rgba_path), str(layout_path), str(tree_path)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            timeout=120,
            encoding="utf-8",
            errors="replace",
        )
        if result.returncode != 0:
            raise RuntimeError(
                f"scene executable failed (exit {result.returncode}): {result.stderr.strip()}"
            )
        candidate = rgba_path.read_bytes()
        if len(candidate) != width * height * 4:
            raise ValueError(f"scene capture size invalid: {len(candidate)}")
        regions = load_regions(args.regions, args.scene_key)
        report = compare_images(reference, candidate, width, height, regions)
        layout = json.loads(layout_path.read_text(encoding="utf-8"))
        layout_errors = check_rect(layout.get("layout_box", {}), EXPECTED_LAYOUT_BOX, "layout_box")
        cells = layout.get("cells", [])
        if len(cells) != len(EXPECTED_CELLS):
            layout_errors.append(f"cells: got {len(cells)} expected {len(EXPECTED_CELLS)}")
        else:
            for index, expected in enumerate(EXPECTED_CELLS):
                layout_errors.extend(check_rect(cells[index], expected, f"cells[{index}]"))
        tree_text = tree_path.read_text(encoding="utf-8") if tree_path.is_file() else ""
        if '"parity-layout"' not in tree_text:
            layout_errors.append("tree dump is missing the parity-layout debug name")
        if args.text_backend == "freetype":
            text_extent, text_errors = check_text_extent(
                reference, candidate, width, regions[TEXT_REGION]
            )
            layout_errors.extend(text_errors)
            text_check = "freetype-extent-and-raster"
        else:
            # The stb fallback path uses a separate golden baseline and has
            # different glyph advances; the global budget still covers the
            # whole frame and this check requires visible text pixels.
            candidate_extent = bright_bbox(candidate, width, regions[TEXT_REGION])
            text_extent = {
                "reference": bright_bbox(reference, width, regions[TEXT_REGION]),
                "candidate": candidate_extent,
            }
            if candidate_extent["bbox"] is None:
                layout_errors.append("text bright-pixel extent is empty")
            text_check = "stb-fallback-presence-only"
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired,
            KeyError, json.JSONDecodeError) as error:
        print(str(error), file=sys.stderr)
        return 1

    artifact = {
        "reference": display_path(reference_path),
        "scene": display_path(scene_path),
        "chrome_version": metadata["chrome_version"],
        "platform": metadata["platform"],
        "max": report["max"],
        "mean": report["mean"],
        "mismatch_gt32": report["mismatch_gt32"],
        "diff_pixels": report["diff_pixels"],
        "mismatch_bbox_gt32": report["mismatch_bbox_gt32"],
        "regions": report["regions"],
        "layout_json": layout,
        "text_extent": text_extent,
        "text_backend": args.text_backend,
        "text_check": text_check,
        "layout_check": "pass" if not layout_errors else "fail",
        "layout_errors": layout_errors,
        "budget": {
            "max_mean": MAX_MEAN,
            "max_mismatch_gt32": MAX_MISMATCH_GT32,
            "text_region_max_mismatch_gt32": TEXT_MAX_MISMATCH_GT32,
            "text_max_bbox_edge_delta": TEXT_MAX_BBOX_EDGE_DELTA,
        },
    }
    artifact_path = work_dir / "chromium_parity_diff.json"
    artifact_path.write_text(json.dumps(artifact, indent=2) + "\n", encoding="utf-8")
    print(
        f"chromium parity provenance: chrome={metadata['chrome_version']} "
        f"platform={metadata['platform']} scene={scene_path.name} hash=ok"
    )
    print(
        f"chromium parity: size={width}x{height} max={artifact['max']} "
        f"mean={artifact['mean']:.3f} mismatch_gt32={artifact['mismatch_gt32']:.4f} "
        f"layout={artifact['layout_check']}"
    )
    for name, metrics in report["regions"].items():
        print(
            f"  {name}: max={metrics['max']} mean={metrics['mean']:.3f} "
            f"mismatch_gt32={metrics['mismatch_gt32']:.5f}"
        )
    failed = False
    if layout_errors:
        for error in layout_errors:
            print(f"layout check failed: {error}", file=sys.stderr)
        failed = True
    if artifact["mean"] > MAX_MEAN or artifact["mismatch_gt32"] > MAX_MISMATCH_GT32:
        print("chromium parity global diff exceeded documented budget", file=sys.stderr)
        failed = True
    for name, metrics in report["regions"].items():
        if args.text_backend == "stb-fallback" and name == TEXT_REGION:
            continue
        mismatch_limit = (
            TEXT_MAX_MISMATCH_GT32 if name == TEXT_REGION else MAX_MISMATCH_GT32
        )
        if metrics["mean"] > MAX_MEAN or metrics["mismatch_gt32"] > mismatch_limit:
            print(f"chromium parity region {name} exceeded documented budget", file=sys.stderr)
            failed = True
    if args.text_backend == "stb-fallback":
        print("chromium parity text backend: stb fallback (presence only; global budget applies)")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
