#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Compare the committed Chromium reference crop with the software golden.

The reference is generated offline with Chrome headless from
`tests/golden/chromium_scene.html` by `tools/capture_chromium_reference.py`.
Its JSON sidecar records the Chrome version, platform, pinned flags and scene
hash so a stale or hand-edited reference fails provenance validation. The
reference is an independent visual reference, not a pixel oracle; the budget is
documented in `docs/ACCEPTANCE.md` and recorded as a diff artifact.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from visual_parity import compare_images, decode_png, load_regions, sha256_file

ROOT = Path(__file__).resolve().parents[1]


def display_path(path: Path) -> str:
    try:
        return str(path.relative_to(ROOT)).replace("\\", "/")
    except ValueError:
        return str(path)
REFERENCE = ROOT / "tests" / "golden" / "reference" / "chromium_640x480.png"
BASELINE = ROOT / "tests" / "golden" / "baseline" / "golden_640x480.rgba"
SCENE = ROOT / "tests" / "golden" / "chromium_scene.html"
REGIONS = ROOT / "tests" / "golden" / "chromium_regions.json"
DEFAULT_ARTIFACTS = ROOT / "build" / "acceptance" / "REL-001"

MAX_MEAN = 8.0
MAX_MISMATCH_GT32 = 0.05


def validate_provenance(metadata_path: Path, reference: Path, scene: Path,
                        width: int, height: int) -> dict:
    if not metadata_path.is_file():
        raise ValueError(f"reference metadata missing: {metadata_path}")
    metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
    required = (
        "generated_by",
        "scene_sha256",
        "output_sha256",
        "width",
        "height",
        "flags",
        "chrome_version",
        "platform",
    )
    for key in required:
        if key not in metadata:
            raise ValueError(f"{metadata_path}: missing metadata field {key!r}")
    expected_scene = sha256_file(scene)
    if metadata["scene_sha256"] != expected_scene:
        raise ValueError(
            f"{metadata_path}: scene hash mismatch for {scene.name}; "
            f"metadata={metadata['scene_sha256']} scene={expected_scene}"
        )
    expected_output = sha256_file(reference)
    if metadata["output_sha256"] != expected_output:
        raise ValueError(
            f"{metadata_path}: reference PNG hash mismatch; "
            f"metadata={metadata['output_sha256']} file={expected_output}"
        )
    if (metadata["width"], metadata["height"]) != (width, height):
        raise ValueError(
            f"{metadata_path}: dimensions {metadata['width']}x{metadata['height']} "
            f"do not match reference {width}x{height}"
        )
    if not isinstance(metadata["flags"], list) or "--headless=new" not in metadata["flags"]:
        raise ValueError(f"{metadata_path}: missing pinned headless flags")
    return metadata


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, default=REFERENCE)
    parser.add_argument("--baseline", type=Path, default=BASELINE)
    parser.add_argument("--scene", type=Path, default=SCENE)
    parser.add_argument("--metadata", type=Path, default=None,
                        help="reference provenance sidecar (default: reference .json)")
    parser.add_argument("--regions", type=Path, default=REGIONS)
    parser.add_argument("--scene-key", default="chromium_scene")
    parser.add_argument("--artifacts-dir", type=Path, default=DEFAULT_ARTIFACTS)
    parser.add_argument("--json-out", type=Path, default=None)
    args = parser.parse_args()

    reference_path = args.reference.resolve()
    baseline_path = args.baseline.resolve()
    scene_path = args.scene.resolve()
    metadata_path = (
        args.metadata.resolve() if args.metadata is not None else reference_path.with_suffix(".json")
    )
    try:
        width, height, reference = decode_png(reference_path)
        expected = width * height * 4
        baseline = baseline_path.read_bytes()
        if len(baseline) != expected:
            raise ValueError(
                f"baseline size invalid: {len(baseline)} (expected {expected} for {width}x{height})"
            )
        if (width, height) != (640, 480):
            raise ValueError(f"reference dimensions invalid: {width}x{height}")
        metadata = validate_provenance(metadata_path, reference_path, scene_path, width, height)
        regions = load_regions(args.regions, args.scene_key) if args.regions.is_file() else None
        report = compare_images(reference, baseline, width, height, regions)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        print(str(error), file=sys.stderr)
        return 1

    artifact = {
        "reference": display_path(reference_path),
        "baseline": display_path(baseline_path),
        "scene": display_path(scene_path),
        "chrome_version": metadata["chrome_version"],
        "platform": metadata["platform"],
        "max": report["max"],
        "mean": report["mean"],
        "mismatch_gt32": report["mismatch_gt32"],
        "diff_pixels": report["diff_pixels"],
        "mismatch_bbox_gt32": report["mismatch_bbox_gt32"],
        "regions": report["regions"],
    }
    json_out = args.json_out
    if json_out is None:
        args.artifacts_dir.mkdir(parents=True, exist_ok=True)
        json_out = args.artifacts_dir / "chromium_diff.json"
    else:
        json_out.parent.mkdir(parents=True, exist_ok=True)
    json_out.write_text(json.dumps(artifact, indent=2) + "\n", encoding="utf-8")
    print(
        f"chromium reference provenance: chrome={metadata['chrome_version']} "
        f"platform={metadata['platform']} scene={scene_path.name} hash=ok"
    )
    print(
        f"chromium reference: size={width}x{height} max={artifact['max']} "
        f"mean={artifact['mean']:.3f} mismatch_gt32={artifact['mismatch_gt32']:.4f}"
    )
    # The CSS/SVG reference is intentionally independent; this budget catches
    # missing/blank/wrong-scene captures without pretending it is a pixel oracle.
    if artifact["mean"] > MAX_MEAN or artifact["mismatch_gt32"] > MAX_MISMATCH_GT32:
        print("chromium reference diff exceeded documented budget", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
