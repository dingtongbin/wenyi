#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Compare two PNG/RGBA captures and report global and per-region errors.

This is the manual cross-platform audit tool: compare Windows Chrome vs Linux
Chrome, Windows wenyi vs Linux wenyi, or Chrome vs wenyi. Region fixtures live
in tests/golden/chromium_regions.json.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from visual_parity import compare_images, load_capture, load_regions, write_diff_png

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_REGIONS = ROOT / "tests" / "golden" / "chromium_regions.json"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=480)
    parser.add_argument("--scene", default=None, help="scene key in the regions JSON")
    parser.add_argument("--regions", type=Path, default=DEFAULT_REGIONS)
    parser.add_argument("--diff-png", type=Path, default=None)
    parser.add_argument("--json-out", type=Path, default=None)
    parser.add_argument("--max-mean", type=float, default=None)
    parser.add_argument("--max-mismatch", type=float, default=None)
    args = parser.parse_args()
    try:
        width, height, reference = load_capture(args.reference, args.width, args.height)
        cand_width, cand_height, candidate = load_capture(args.candidate, width, height)
        if (cand_width, cand_height) != (width, height):
            raise ValueError("capture dimensions differ")
        regions = None
        if args.scene:
            regions = load_regions(args.regions, args.scene)
        report = compare_images(reference, candidate, width, height, regions)
        report["reference"] = str(args.reference)
        report["candidate"] = str(args.candidate)
        if args.scene:
            report["scene"] = args.scene
        if args.diff_png:
            args.diff_png.parent.mkdir(parents=True, exist_ok=True)
            write_diff_png(args.diff_png, reference, candidate, width, height)
            report["diff_png"] = str(args.diff_png)
        if args.json_out:
            args.json_out.parent.mkdir(parents=True, exist_ok=True)
            args.json_out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    except (OSError, ValueError) as error:
        print(str(error), file=sys.stderr)
        return 2
    print(
        f"visual parity: size={width}x{height} max={report['max']} mean={report['mean']:.3f} "
        f"mismatch_gt32={report['mismatch_gt32']:.5f} diff_pixels={report['diff_pixels']}/"
        f"{width * height}"
    )
    for name, metrics in report["regions"].items():
        print(
            f"  {name}: max={metrics['max']} mean={metrics['mean']:.3f} "
            f"mismatch_gt32={metrics['mismatch_gt32']:.5f} "
            f"diff_pixels={metrics['diff_pixels']}/{metrics['rect'][2] * metrics['rect'][3]}"
        )
    failed = False
    if args.max_mean is not None and report["mean"] > args.max_mean:
        print(f"mean {report['mean']:.3f} exceeds {args.max_mean}", file=sys.stderr)
        failed = True
    if args.max_mismatch is not None and report["mismatch_gt32"] > args.max_mismatch:
        print(
            f"mismatch_gt32 {report['mismatch_gt32']:.5f} exceeds {args.max_mismatch}",
            file=sys.stderr,
        )
        failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
