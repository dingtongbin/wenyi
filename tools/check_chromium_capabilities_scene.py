#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Offline Chromium parity gate for the capability self-drawn scene.

Runs the compiled capabilities scene capture, validates the committed Chrome
reference provenance, compares the captures per feature region, checks layout
geometry and text node wrapping, and pairs text regions and the layer blur tile
with structural extent/energy checks. No Chrome executable or network access is
required at test time.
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


REFERENCE = (
    ROOT / "tests" / "golden" / "reference" / "chromium_capabilities_640x480.png"
)
SCENE = ROOT / "tests" / "golden" / "chromium_capabilities_scene.html"
REGIONS = ROOT / "tests" / "golden" / "chromium_regions.json"

MAX_MEAN = 8.0
MAX_MISMATCH_GT32 = 0.05
# Glyph antialiasing and subpixel text origins differ between Chrome Windows
# (DirectWrite), Chrome Linux (FreeType) and wenyi (FreeType). Keep the strict
# 0.05 budget for every non-text region and use this documented text-region
# tolerance only for text rasterization, paired with bright-pixel extent and
# layout/wrap checks below so placement or content cannot drift.
TEXT_REGIONS = ("text_rotated", "text_aligned", "text")
TEXT_MAX_MISMATCH_GT32 = 0.12
TEXT_MAX_BBOX_EDGE_DELTA = 2
TEXT_COVERAGE_MIN_RATIO = 0.5
TEXT_COVERAGE_MAX_RATIO = 2.0

# Structural blur check: the software and GPU backends use a single-pass box
# kernel while Chrome's CSS filter uses a Gaussian; verify the halo extends
# beyond the unblurred child boxes and conserves comparable ink energy instead
# of treating the full blur tile as a pixel oracle.
BLUR_ROI = [24, 326, 62, 68]
BLUR_CORE_PIXELS = [34, 338, 79, 375]
BLUR_BACKGROUND = (8, 12, 24)
BLUR_SOFT_CHANNEL_DELTA = 12
BLUR_ENERGY_MIN_RATIO = 0.8
BLUR_ENERGY_MAX_RATIO = 1.25
BLUR_SOFT_COUNT_MIN_RATIO = 0.5
BLUR_SOFT_COUNT_MAX_RATIO = 2.0
BLUR_BBOX_MAX_EDGE_DELTA = 6

EXPECTED_BOXES = {
    "cap-asym-box": {"x": 568.0, "y": 86.0, "w": 46.0, "h": 42.0},
    "cap-border-box": {"x": 28.0, "y": 176.0, "w": 92.0, "h": 56.0},
    "cap-content-box": {"x": 28.0, "y": 244.0, "w": 78.0, "h": 46.0},
}
EXPECTED_TEXT_NODES = {
    "cap-text-center": {"x": 496.0, "y": 382.0, "w": 96.0, "lines": 2,
                        "line_height": 15.0 * 1.27272727273},
    "cap-text-right": {"x": 496.0, "y": 422.0, "w": 88.0, "lines": 2,
                       "line_height": 14.0 * 1.27272727273},
}
EXPECTED_DEBUG_NAMES = (
    "cap-asym-box",
    "cap-border-box",
    "cap-content-box",
    "cap-opacity-group",
    "cap-opacity-a",
    "cap-opacity-b",
    "cap-blur-group",
    "cap-blur-a",
    "cap-blur-b",
    "cap-shadow-box",
    "cap-z-high",
    "cap-z-mid",
    "cap-z-low",
    "cap-text-center",
    "cap-text-right",
)


def validate_provenance(metadata_path: Path, reference: Path, scene: Path,
                        width: int, height: int) -> dict:
    if not metadata_path.is_file():
        raise ValueError(f"reference metadata missing: {metadata_path}")
    metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
    for key in ("scene_sha256", "output_sha256", "width", "height", "flags",
                "chrome_version", "platform"):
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
    if ref_count > 0:
        ratio = cand_count / ref_count
        result["coverage_ratio"] = ratio
        if ratio < TEXT_COVERAGE_MIN_RATIO or ratio > TEXT_COVERAGE_MAX_RATIO:
            errors.append(
                f"text coverage changed: reference={ref_count} candidate={cand_count}"
            )
    return result, errors


def blur_region_stats(pixels: bytes, width: int, rect: list[int]) -> dict:
    x, y, w, h = rect
    stride = width * 4
    energy = 0
    count = 0
    min_x = width
    min_y = y + h
    max_x = -1
    max_y = -1
    bg_r, bg_g, bg_b = BLUR_BACKGROUND
    for row in range(y, y + h):
        row_start = row * stride
        for col in range(x, x + w):
            index = row_start + col * 4
            dr = max(0, pixels[index] - bg_r)
            dg = max(0, pixels[index + 1] - bg_g)
            db = max(0, pixels[index + 2] - bg_b)
            energy += dr + dg + db
            if max(dr, dg, db) > BLUR_SOFT_CHANNEL_DELTA:
                count += 1
                if col < min_x:
                    min_x = col
                if col > max_x:
                    max_x = col
                if row < min_y:
                    min_y = row
                if row > max_y:
                    max_y = row
    bbox = [min_x, min_y, max_x, max_y] if max_x >= 0 else None
    return {"energy": energy, "soft_count": count, "bbox": bbox}


def check_blur_halo(reference: bytes, candidate: bytes, width: int) -> tuple[dict, list[str]]:
    errors = []
    ref_stats = blur_region_stats(reference, width, BLUR_ROI)
    cand_stats = blur_region_stats(candidate, width, BLUR_ROI)
    result = {"roi": BLUR_ROI, "core_pixels": BLUR_CORE_PIXELS,
              "reference": ref_stats, "candidate": cand_stats}
    if ref_stats["energy"] <= 0:
        errors.append("blur reference energy is empty")
        return result, errors
    energy_ratio = cand_stats["energy"] / ref_stats["energy"]
    result["energy_ratio"] = energy_ratio
    if energy_ratio < BLUR_ENERGY_MIN_RATIO or energy_ratio > BLUR_ENERGY_MAX_RATIO:
        errors.append(f"blur energy ratio out of range: {energy_ratio:.3f}")
    if cand_stats["bbox"] is None:
        errors.append("blur soft extent is empty")
        return result, errors
    if ref_stats["bbox"] is not None:
        edge_delta = max(
            abs(a - b) for a, b in zip(ref_stats["bbox"], cand_stats["bbox"])
        )
        result["max_edge_delta"] = edge_delta
        if edge_delta > BLUR_BBOX_MAX_EDGE_DELTA:
            errors.append(f"blur extent shifted by {edge_delta}px")
    soft_ratio = (
        cand_stats["soft_count"] / ref_stats["soft_count"]
        if ref_stats["soft_count"] > 0 else 0.0
    )
    result["soft_count_ratio"] = soft_ratio
    if soft_ratio < BLUR_SOFT_COUNT_MIN_RATIO or soft_ratio > BLUR_SOFT_COUNT_MAX_RATIO:
        errors.append(f"blur soft-pixel ratio out of range: {soft_ratio:.3f}")
    bbox = cand_stats["bbox"]
    core_left, core_top, core_right, core_bottom = BLUR_CORE_PIXELS
    if not (bbox[0] <= core_left - 1 and bbox[1] <= core_top - 1 and
            bbox[2] >= core_right + 1 and bbox[3] >= core_bottom + 1):
        errors.append("blur halo does not extend around the unblurred children")
    return result, errors


def check_rect(actual: dict, expected: dict, label: str) -> list[str]:
    errors = []
    for key in ("x", "y", "w", "h"):
        if key not in expected:
            continue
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
    parser.add_argument("--scene-key", default="chromium_capabilities_scene")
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
    rgba_path = work_dir / "wenyi_chromium_capabilities_640x480.rgba"
    layout_path = work_dir / "wenyi_chromium_capabilities_layout.json"
    tree_path = work_dir / "wenyi_chromium_capabilities_tree.json"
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
        layout_errors = []
        boxes = layout.get("boxes", {})
        for name, expected in EXPECTED_BOXES.items():
            layout_errors.extend(check_rect(boxes.get(name, {}), expected, name))
        for name, expected in EXPECTED_TEXT_NODES.items():
            actual = boxes.get(name, {})
            layout_errors.extend(
                check_rect(actual, {"x": expected["x"], "y": expected["y"], "w": expected["w"]},
                           name)
            )
            if not isinstance(actual, dict) or "h" not in actual:
                layout_errors.append(f"{name}: missing h")
            else:
                expected_height = expected["line_height"] * expected["lines"]
                if not math.isfinite(actual["h"]) or abs(actual["h"] - expected_height) > 0.2:
                    layout_errors.append(
                        f"{name}.h: got {actual['h']} expected {expected_height:.4f}"
                    )
        tree_text = tree_path.read_text(encoding="utf-8") if tree_path.is_file() else ""
        for name in EXPECTED_DEBUG_NAMES:
            if f'"debug_name":"{name}"' not in tree_text:
                layout_errors.append(f"tree dump is missing debug name {name}")
        text_extent = {}
        if args.text_backend == "freetype":
            for name in TEXT_REGIONS:
                extent, errors = check_text_extent(
                    reference, candidate, width, regions[name]
                )
                text_extent[name] = extent
                layout_errors.extend(errors)
            text_check = "freetype-extent-and-raster"
        else:
            for name in TEXT_REGIONS:
                extent = {"candidate": bright_bbox(candidate, width, regions[name])}
                text_extent[name] = extent
                if extent["candidate"]["bbox"] is None:
                    layout_errors.append(f"{name}: text bright-pixel extent is empty")
            text_check = "stb-fallback-presence-only"
        blur_result, blur_errors = check_blur_halo(reference, candidate, width)
        layout_errors.extend(blur_errors)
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
        "blur_check": blur_result,
        "text_backend": args.text_backend,
        "text_check": text_check,
        "layout_check": "pass" if not layout_errors else "fail",
        "layout_errors": layout_errors,
        "budget": {
            "max_mean": MAX_MEAN,
            "max_mismatch_gt32": MAX_MISMATCH_GT32,
            "text_region_max_mismatch_gt32": TEXT_MAX_MISMATCH_GT32,
            "text_max_bbox_edge_delta": TEXT_MAX_BBOX_EDGE_DELTA,
            "blur_energy_ratio": [BLUR_ENERGY_MIN_RATIO, BLUR_ENERGY_MAX_RATIO],
            "blur_bbox_max_edge_delta": BLUR_BBOX_MAX_EDGE_DELTA,
        },
    }
    artifact_path = work_dir / "chromium_capabilities_diff.json"
    artifact_path.write_text(json.dumps(artifact, indent=2) + "\n", encoding="utf-8")
    print(
        f"chromium capabilities provenance: chrome={metadata['chrome_version']} "
        f"platform={metadata['platform']} scene={scene_path.name} hash=ok"
    )
    print(
        f"chromium capabilities: size={width}x{height} max={artifact['max']} "
        f"mean={artifact['mean']:.3f} mismatch_gt32={artifact['mismatch_gt32']:.4f} "
        f"layout={artifact['layout_check']} "
        f"blur_energy_ratio={blur_result.get('energy_ratio', 0.0):.3f}"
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
        print("chromium capabilities global diff exceeded documented budget",
              file=sys.stderr)
        failed = True
    for name, metrics in report["regions"].items():
        is_text = name in TEXT_REGIONS
        if is_text and args.text_backend == "stb-fallback":
            continue
        mismatch_limit = TEXT_MAX_MISMATCH_GT32 if is_text else MAX_MISMATCH_GT32
        if metrics["mean"] > MAX_MEAN or metrics["mismatch_gt32"] > mismatch_limit:
            print(f"chromium capabilities region {name} exceeded documented budget",
                  file=sys.stderr)
            failed = True
    if args.text_backend == "stb-fallback":
        print("chromium capabilities text backend: stb fallback "
              "(presence only; global budget applies)")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
