#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Run the font corpus twice and require identical font and region evidence."""

from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path


def run(exe: Path, out_dir: Path, extra: list[str]) -> tuple[int, dict | None]:
    if out_dir.exists():
        shutil.rmtree(out_dir)
    completed = subprocess.run(
        [str(exe), *extra, "--out", str(out_dir)],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        errors="replace",
        check=False,
    )
    corpus = out_dir / "corpus.json"
    data = None
    if corpus.is_file():
        try:
            data = json.loads(corpus.read_text(encoding="utf-8"))
        except json.JSONDecodeError:
            data = None
    return completed.returncode, data


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True)
    parser.add_argument("--out-root", required=True)
    parser.add_argument("--installed", action="store_true")
    args = parser.parse_args()

    exe = Path(args.exe).resolve()
    root = Path(args.out_root).resolve()
    extra = ["--installed"] if args.installed else []
    first_code, first = run(exe, root / "run1", extra)
    if first_code == 77:
        print("font corpus determinism skipped: corpus gate needs fonts/runtime")
        return 77
    second_code, second = run(exe, root / "run2", extra)
    failures: list[str] = []
    if first_code != 0 or second_code != 0:
        failures.append(f"exit codes first={first_code} second={second_code}")
    if first is None or second is None:
        failures.append("missing or invalid corpus.json")
    else:
        if first.get("fonts") != second.get("fonts"):
            failures.append("font digests differ between runs")
        if first.get("regions") != second.get("regions"):
            failures.append("region hashes differ between runs")
        if first.get("mode") != second.get("mode"):
            failures.append("mode differs between runs")
    frame1 = root / "run1" / "frame.bmp"
    frame2 = root / "run2" / "frame.bmp"
    if not frame1.is_file() or not frame2.is_file():
        failures.append("missing frame.bmp")
    elif frame1.read_bytes() != frame2.read_bytes():
        failures.append("frame.bmp bytes differ between runs")
    if failures:
        print("font corpus determinism failed:")
        for failure in failures:
            print(f"  {failure}")
        return 1
    regions = first.get("regions", []) if first else []
    print(f"font corpus deterministic: runs=2 regions={len(regions)} "
          f"mode={first.get('mode') if first else '?'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
