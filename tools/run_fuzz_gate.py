#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Run the libFuzzer/SanitizerCoverage gate for the public C API.

The gate is deterministic: it writes a fixed seed corpus, runs a fixed number of
executions with a fixed libFuzzer seed, and then requires that the binaries were
really instrumented (compiler-rt reported a non-zero inline 8-bit counter count)
and that libFuzzer observed non-zero coverage and features. A run without
instrumentation, a crash, a sanitizer report or a timeout fails the gate.

When no instrumented target exists (non-Clang configuration), the gate exits 77
so CTest records an explicit skip instead of a false pass.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

TARGETS = ("text", "path", "events", "image", "api", "term", "overlay")
SUFFIX = ".exe" if os.name == "nt" else ""

COVERAGE_RE = re.compile(r"cov:\s*(\d+)\s+ft:\s*(\d+)")
COUNTERS_RE = re.compile(r"\((\d+)\s+inline 8-bit counters\)")
EXECUTED_RE = re.compile(r"stat::number_of_executed_units:\s*(\d+)")

FAILURE_MARKERS = (
    "AddressSanitizer",
    "UndefinedBehaviorSanitizer",
    "runtime error:",
    "deadly signal",
    "ERROR: libFuzzer",
    "SUMMARY:",
    "Sanitizer:",
)


def seed_corpus(name: str) -> list[bytes]:
    """Deterministic seeds; no environment or clock input."""
    if name == "text":
        return [
            "wenyi text shaping 中文 العربية עברית 😀".encode("utf-8"),
            b"ASCII shaping seed / Hello, wenyi!",
            bytes(range(32)),
        ]
    if name == "path":
        floats = struct.pack("<8f", 4.0, 4.0, 100.0, 12.0, 30.0, 90.0, 120.0, 60.0)
        return [b"\x04" + floats, b"\x05" + floats + b"\x06" + floats]
    if name == "events":
        return [
            bytes([30, 20, 0, 1, 0, 65, 7, 0]) + b"pointer and key seed",
            bytes([120, 80, 1, 0, 1, 16, 0, 255]) + b"click seed",
        ]
    if name == "image":
        width, height = 4, 4
        header = bytes([width, height]) + bytes(14)
        pixels = bytes((x * 17) & 0xFF for x in range(width * height * 4))
        return [header + pixels, header + bytes(width * height * 4)]
    if name == "api":
        # Two config bytes, one op-count byte, then a fixed opcode stream.
        ops = bytes([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                     22, 23, 0, 1, 2, 3, 0, 0, 0, 0, 0])
        args = bytes([7, 0, 0, 0, 1, 2, 3, 4, 16, 0, 0, 0, 64, 0, 0, 0, 2, 2, 0, 0,
                      1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0])
        return [bytes([120, 120, 40]) + ops + args, bytes([64, 64, 8]) + args]
    if name == "term":
        return [
            b"\x1b[2J\x1b[H\x1b[31mhello\x1b[0m\r\nworld",
            b"\x1b]2;title\x07\x1b[?1049h\x1b[?2004h\x1b[38;2;1;2;3mX",
            b"\x1b]8;;https://example.com\x1b\\link\x1b]8;;\x1b\\",
            b"\xff\xfe\xc3\xa9\xe4\xbd\xa0",
        ]
    if name == "overlay":
        return [
            bytes([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19]),
            bytes([255, 0, 255, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1]),
        ]
    return [b"seed"]


def target_path(build_dir: Path, name: str) -> Path:
    return build_dir / f"wenyi_fuzz_{name}{SUFFIX}"


def parse_ints(output: str) -> tuple[int, int, int, int, int]:
    covers = COVERAGE_RE.findall(output)
    counters = [int(value) for value in COUNTERS_RE.findall(output)]
    executed = [int(value) for value in EXECUTED_RE.findall(output)]
    cov = max((int(value[0]) for value in covers), default=-1)
    features = max((int(value[1]) for value in covers), default=-1)
    counter_count = max(counters, default=0)
    executed_count = max(executed, default=-1)
    return cov, features, counter_count, executed_count, len(covers)


def run_target(executable: Path, corpus: Path, artifacts: Path, runs: int, seed: int,
               max_len: int, timeout: int, env: dict[str, str]) -> dict[str, object]:
    artifacts.mkdir(parents=True, exist_ok=True)
    command = [
        str(executable),
        f"-runs={runs}",
        f"-seed={seed}",
        f"-max_len={max_len}",
        "-timeout=10",
        "-rss_limit_mb=2048",
        "-detect_leaks=0",
        "-reload=0",
        "-print_final_stats=1",
        f"-artifact_prefix={artifacts}{os.sep}",
        str(corpus),
    ]
    try:
        completed = subprocess.run(
            command,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors="replace",
            timeout=timeout,
            env=env,
            check=False,
        )
    except subprocess.TimeoutExpired as error:
        output = (error.stdout or "") if isinstance(error.stdout, str) else ""
        return {"exit": "timeout", "output": output, "command": command}

    output = completed.stdout or ""
    cov, features, counters, executed, cov_lines = parse_ints(output)
    crash_artifact = sorted(path.name for path in artifacts.glob("crash-*"))
    sanitizer = [marker for marker in FAILURE_MARKERS if marker in output]
    return {
        "exit": completed.returncode,
        "cov": cov,
        "ft": features,
        "counters": counters,
        "executed": executed,
        "coverage_lines": cov_lines,
        "sanitizer_markers": sanitizer,
        "artifacts": crash_artifact,
        "command": command,
        "output": output,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--out-dir", required=True)
    parser.add_argument("--targets", default=",".join(TARGETS))
    parser.add_argument("--compiler", default="")
    parser.add_argument("--runs", type=int, default=1200)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--max-len", type=int, default=4096)
    parser.add_argument("--min-cov", type=int, default=8)
    parser.add_argument("--min-ft", type=int, default=8)
    parser.add_argument("--target-timeout", type=int, default=180)
    args = parser.parse_args()

    build_dir = Path(args.build_dir).resolve()
    out_dir = Path(args.out_dir).resolve()
    names = [name.strip() for name in args.targets.split(",") if name.strip()]

    existing = [name for name in names if target_path(build_dir, name).is_file()]
    if not existing:
        print(
            "fuzz coverage skipped: no instrumented fuzz targets under "
            f"{build_dir} (configure with Clang and -DWY_BUILD_FUZZERS=ON)"
        )
        return 77
    missing = [name for name in names if name not in existing]
    if missing:
        print(f"fuzz coverage failed: missing targets: {', '.join(missing)}")
        return 1

    env = dict(os.environ)
    if args.compiler:
        compiler_path = Path(args.compiler)
        if not compiler_path.is_file():
            resolved = shutil.which(args.compiler)
            if resolved:
                compiler_path = Path(resolved)
        env["PATH"] = str(compiler_path.resolve().parent) + os.pathsep + env.get("PATH", "")
        try:
            version = subprocess.run(
                [str(compiler_path), "--version"], capture_output=True, text=True,
                errors="replace", check=False, timeout=30, env=env
            ).stdout.splitlines()
            compiler_version = version[0] if version else args.compiler
        except (OSError, subprocess.SubprocessError):
            compiler_version = args.compiler
    else:
        compiler_version = ""
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0:abort_on_error=1")
    env.setdefault("UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1")

    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True)

    report: dict[str, object] = {
        "compiler": compiler_version,
        "runs": args.runs,
        "seed": args.seed,
        "max_len": args.max_len,
        "targets": {},
    }
    failures: list[str] = []
    for name in names:
        executable = target_path(build_dir, name)
        corpus = out_dir / "corpus" / name
        artifacts = out_dir / "artifacts" / name
        corpus.mkdir(parents=True)
        for index, content in enumerate(seed_corpus(name)):
            (corpus / f"seed_{index}").write_bytes(content)
        result = run_target(executable, corpus, artifacts, args.runs, args.seed,
                            args.max_len, args.target_timeout, env)
        output = str(result.pop("output", ""))
        result["corpus_seeds"] = len(seed_corpus(name))
        report["targets"][name] = result
        if result.get("exit") != 0:
            failures.append(
                f"{name}: exit={result.get('exit')} sanitizer="
                f"{result.get('sanitizer_markers')} artifacts={result.get('artifacts')}"
            )
        elif result.get("sanitizer_markers"):
            failures.append(f"{name}: sanitizer markers {result.get('sanitizer_markers')}")
        elif result.get("counters", 0) <= 0:
            failures.append(f"{name}: no SanitizerCoverage counters (uninstrumented build)")
        elif result.get("cov", -1) < args.min_cov or result.get("ft", -1) < args.min_ft:
            failures.append(
                f"{name}: cov={result.get('cov')} ft={result.get('ft')} below "
                f"{args.min_cov}/{args.min_ft}"
            )
        elif result.get("executed", -1) < args.runs:
            failures.append(
                f"{name}: executed={result.get('executed')} < requested {args.runs}"
            )
        if failures and failures[-1].startswith(f"{name}:"):
            tail = "\n".join(output.splitlines()[-40:])
            print(f"fuzz coverage target failed: {name}\n{tail}")
        print(
            f"fuzz target {name}: exit={result.get('exit')} cov={result.get('cov')} "
            f"ft={result.get('ft')} counters={result.get('counters')} "
            f"executed={result.get('executed')} seeds={result.get('corpus_seeds')}"
        )

    report["failures"] = failures
    report_path = out_dir / "report.json"
    report_path.write_text(json.dumps(report, indent=2), encoding="utf-8")
    if failures:
        print("fuzz coverage failed:", "; ".join(failures))
        print(f"report: {report_path}")
        return 1
    print(
        f"fuzz coverage ok: targets={len(names)} runs={args.runs} seed={args.seed} "
        f"report={report_path}"
    )
    if compiler_version:
        print(f"compiler: {compiler_version}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
