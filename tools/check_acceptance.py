#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Validate the enterprise acceptance registry.

Default mode is a structural gate: the standard, the registry, CTest names,
evidence paths, gate families, platform matrix and backend matrix must be
consistent. --strict is the release gate: every release-scoped G2/G3
requirement, platform and backend must be "pass"; explicit release:false future
scope rows may stay non-pass with a reason.

Strict is intentionally expected to fail until the documented release blockers
are closed. CI must not weaken the registry to make this command green.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REGISTRY = ROOT / "acceptance" / "enterprise.json"
REQUIRED_FAMILIES = {
    "API", "ABI", "RENDER", "PRESENT", "DAMAGE", "TEXT", "A11Y",
    "PLATFORM", "PERF", "SEC", "CI", "REL", "VEC", "ZOOM",
    "METAL", "D3", "ANIM", "CABI", "DIAG", "WIN", "EXT",
}
VALID_STATUS = {"pass", "partial", "blocked", "not-wired", "exception"}
REQUIRED_TIERS = {"G0", "G1", "G2", "G3"}
REQUIRED_PLATFORMS = {
    "windows-x64-vulkan", "windows-x64-d3d12", "linux-x64-vulkan",
    "macos-arm64-metal", "ios-arm64-metal", "android-arm64-vulkan",
    "harmonyos-arm64-vulkan",
}
REQUIRED_BACKENDS = {
    "software", "gpu-vulkan-2d", "gpu-vulkan-present", "gpu-vulkan-3d",
    "gpu-d3d12", "gpu-metal",
}
LOCAL_ONLY_PREFIXES = ("docs/", "build/", "out/", ".desc/", ".opencode/")
LOCAL_ONLY_FILES = {"AGENTS.md", "AI_POLICY.md"}


def is_local_only_path(entry: str) -> bool:
    return entry in LOCAL_ONLY_FILES or entry.startswith(LOCAL_ONLY_PREFIXES)


def public_checkout() -> bool:
    # Published docs may exist under docs/ (ADR and audit files). A full local
    # checkout is identified by the local-only acceptance standard instead of
    # by the presence of the docs directory itself.
    return not (ROOT / "docs" / "ACCEPTANCE.md").is_file()


def fail(errors: list[str], message: str) -> None:
    errors.append(message)


def ctest_names() -> set[str]:
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    return set(re.findall(r"add_test\s*\(\s*NAME\s+([A-Za-z0-9_]+)", text))


def header_version() -> tuple[int, int, int]:
    text = (ROOT / "include" / "wenyi" / "wenyi.h").read_text(encoding="utf-8")
    version = []
    for part in ("MAJOR", "MINOR", "PATCH"):
        match = re.search(rf"#define\s+WY_VERSION_{part}\s+(\d+)", text)
        if not match:
            raise SystemExit(f"missing WY_VERSION_{part}")
        version.append(int(match.group(1)))
    return tuple(version)  # type: ignore[return-value]


def check_evidence(errors: list[str], requirement: dict, key: str,
                   skip_local_only: bool) -> None:
    evidence = requirement.get(key)
    if not isinstance(evidence, list) or not evidence:
        fail(errors, f"{requirement.get('id')}: missing {key}")
        return
    for entry in evidence:
        if not isinstance(entry, str) or not entry:
            fail(errors, f"{requirement.get('id')}: invalid {key} entry")
            continue
        if skip_local_only and is_local_only_path(entry):
            continue
        path = ROOT / entry
        if not path.exists():
            fail(errors, f"{requirement.get('id')}: missing evidence path {entry}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--strict", action="store_true",
                        help="fail unless every release requirement/platform/backend passes")
    parser.add_argument("--json", action="store_true", help="emit a JSON report")
    args = parser.parse_args()

    errors: list[str] = []
    strict_failures: list[str] = []

    if not REGISTRY.exists():
        print(f"acceptance registry missing: {REGISTRY}", file=sys.stderr)
        return 2
    try:
        registry = json.loads(REGISTRY.read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        print(f"acceptance registry is not valid JSON: {error}", file=sys.stderr)
        return 2

    standard_doc = registry.get("standard_doc", "")
    standard_path = ROOT / standard_doc
    public = public_checkout()
    skip_local_docs = public and is_local_only_path(standard_doc)
    if not standard_path.is_file():
        if not skip_local_docs:
            fail(errors, f"missing standard doc: {standard_doc}")
        standard_text = ""
    else:
        standard_text = standard_path.read_text(encoding="utf-8")

    tiers = registry.get("tiers")
    if not isinstance(tiers, dict):
        fail(errors, "tiers must be an object")
        tiers = {}
    for tier in REQUIRED_TIERS:
        if tier not in tiers:
            fail(errors, f"missing tier {tier}")

    budgets = registry.get("budgets")
    if not isinstance(budgets, dict) or not budgets:
        fail(errors, "budgets must be a non-empty object")
    else:
        for name, value in budgets.items():
            if not isinstance(value, (int, float)) or value < 0:
                fail(errors, f"budget {name} must be non-negative")

    platforms = registry.get("platforms")
    if not isinstance(platforms, list):
        fail(errors, "platforms must be an array")
        platforms = []
    platform_ids = {entry.get("id") for entry in platforms if isinstance(entry, dict)}
    for required in REQUIRED_PLATFORMS - platform_ids:
        fail(errors, f"missing platform matrix entry: {required}")

    backends = registry.get("backends")
    if not isinstance(backends, list):
        fail(errors, "backends must be an array")
        backends = []
    backend_ids = {entry.get("id") for entry in backends if isinstance(entry, dict)}
    for required in REQUIRED_BACKENDS - backend_ids:
        fail(errors, f"missing backend matrix entry: {required}")

    registered_tests = ctest_names()
    requirements = registry.get("requirements")
    if not isinstance(requirements, list) or not requirements:
        fail(errors, "requirements must be a non-empty array")
        requirements = []

    ids: set[str] = set()
    families: set[str] = set()
    for requirement in requirements:
        if not isinstance(requirement, dict):
            fail(errors, "requirement entry must be an object")
            continue
        gate_id = requirement.get("id")
        if not isinstance(gate_id, str) or not re.fullmatch(r"[A-Z][A-Z0-9]*-[0-9]{3}", gate_id):
            fail(errors, f"invalid gate id: {gate_id!r}")
            continue
        if gate_id in ids:
            fail(errors, f"duplicate gate id: {gate_id}")
        ids.add(gate_id)
        families.add(gate_id.split("-", 1)[0])
        if not skip_local_docs and gate_id not in standard_text:
            fail(errors, f"{gate_id}: not documented in {standard_doc}")

        tier = requirement.get("tier")
        if tier not in REQUIRED_TIERS:
            fail(errors, f"{gate_id}: invalid tier {tier!r}")
        status = requirement.get("status")
        if status not in VALID_STATUS:
            fail(errors, f"{gate_id}: invalid status {status!r}")
        if not isinstance(requirement.get("owner"), str) or not requirement["owner"]:
            fail(errors, f"{gate_id}: owner is required")
        if not isinstance(requirement.get("title"), str) or not requirement["title"]:
            fail(errors, f"{gate_id}: title is required")
        if requirement.get("release") and tier not in {"G2", "G3"}:
            fail(errors, f"{gate_id}: release gate must be G2/G3")
        if status != "pass" and not isinstance(requirement.get("reason"), str):
            fail(errors, f"{gate_id}: non-pass gate needs a reason")
        if status == "pass":
            test = requirement.get("test")
            command = requirement.get("command")
            if not test and not command:
                fail(errors, f"{gate_id}: pass gate needs test or command evidence")
            if test and test not in registered_tests:
                fail(errors, f"{gate_id}: test {test!r} is not registered in CMakeLists.txt")
            check_evidence(errors, requirement, "evidence", public)
        elif requirement.get("test") and requirement["test"] not in registered_tests:
            fail(errors, f"{gate_id}: test {requirement['test']!r} is not registered in CMakeLists.txt")

        if args.strict and requirement.get("release") and status != "pass":
            strict_failures.append(f"{gate_id}: {status}")

    for family in REQUIRED_FAMILIES - families:
        fail(errors, f"missing gate family: {family}")

    for entry in platforms:
        if isinstance(entry, dict) and entry.get("status") != "pass" and not entry.get("reason"):
            fail(errors, f"platform {entry.get('id')}: non-pass entry needs a reason")
    for entry in backends:
        if isinstance(entry, dict) and entry.get("status") != "pass" and not entry.get("reason"):
            fail(errors, f"backend {entry.get('id')}: non-pass entry needs a reason")

    if args.strict:
        for entry in platforms:
            if (isinstance(entry, dict) and entry.get("release", True) and
                    entry.get("status") != "pass"):
                strict_failures.append(f"platform {entry.get('id')}: {entry.get('status')}")
        for entry in backends:
            if (isinstance(entry, dict) and entry.get("release", True) and
                    entry.get("status") != "pass"):
                strict_failures.append(f"backend {entry.get('id')}: {entry.get('status')}")

    version = header_version()
    lock_path = ROOT / "abi" / "wenyi.api.lock.json"
    if not lock_path.exists():
        fail(errors, "missing abi/wenyi.api.lock.json")
    else:
        lock = json.loads(lock_path.read_text(encoding="utf-8"))
        lock_version = lock.get("version", {})
        if (lock_version.get("major"), lock_version.get("minor"),
                lock_version.get("patch")) != version:
            fail(errors, "API lock version does not match WY_VERSION_*")

    report = {
        "standard_version": registry.get("standard_version"),
        "requirements": len(requirements),
        "families": sorted(families),
        "platforms": len(platforms),
        "backends": len(backends),
        "errors": errors,
        "strict_failures": strict_failures,
    }
    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        print(f"acceptance registry: {len(requirements)} gates, "
              f"{len(families)} families, {len(platforms)} platforms, "
              f"{len(backends)} backends")
        for error in errors:
            print(f"acceptance error: {error}", file=sys.stderr)
        if args.strict:
            for failure in strict_failures:
                print(f"release blocker: {failure}", file=sys.stderr)

    if errors:
        return 1
    if args.strict and strict_failures:
        return 1
    print("acceptance registry ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
