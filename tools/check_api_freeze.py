#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Enforce the frozen wenyi public API surface.

The frozen surface is:
  * include/wenyi/wenyi.h             (app core C ABI)
  * include/wenyi/wenyi_components.h  (app component-runtime family)
  * include/wenyi/wenyi_diagnostics.h (separate diagnostics tier)
  * include/wenyi/wenyi_platform.h    (versioned platform adapter C ABI)
  * include/wenyi/wenyi_backend.h     (versioned render backend C ABI)
  * include/wenyi/wenyi.hpp           (public C++ wrapper)
  * 64-bit C struct layout (size/alignment/field offsets)
  * 32-bit C struct layout (separate pointer-size ABI)

The one app surface is exactly 201 exports: app_core + component family. The
diagnostics tier is separate and is rejected if it overlaps app.

This is intentionally a hard gate. An intentional API change must:
  1. update the header/wrappers/tests,
  2. update the semantic version as required,
  3. run this script with --update and review the generated diff.

CI must never run --update.
"""

from __future__ import annotations

import argparse
import difflib
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path


HEADERS = [
    "include/wenyi/wenyi.h",
    "include/wenyi/wenyi_3d.h",
    "include/wenyi/wenyi_media_core.h",
    "include/wenyi/wenyi_app.h",
    "include/wenyi/wenyi_components.h",
    "include/wenyi/wenyi_diagnostics.h",
    "include/wenyi/wenyi_platform.h",
    "include/wenyi/wenyi_backend.h",
    "include/wenyi/wenyi.hpp",
]
C_TIERS = {
    "app_core": "include/wenyi/wenyi.h",
    "app_runtime": "include/wenyi/wenyi_app.h",
    "components": "include/wenyi/wenyi_components.h",
    "diagnostics": "include/wenyi/wenyi_diagnostics.h",
    "platform": "include/wenyi/wenyi_platform.h",
    "backend": "include/wenyi/wenyi_backend.h",
    "3d": "include/wenyi/wenyi_3d.h",
    "media_core": "include/wenyi/wenyi_media_core.h",
}

# The one final application surface is exactly 201 exports. The 48 component
# runtime declarations are counted inside it, not as a second permanent tier.
FINAL_APP_EXPORTS = 201
LEGACY_3D_EXPORTS = {
    "wy_camera_init",
    "wy_instance_desc_init",
    "wy_instance_release",
    "wy_material_desc_init",
    "wy_material_release",
    "wy_mesh_desc_init",
    "wy_mesh_release",
    "wy_view3d_add_instance",
    "wy_material_create",
    "wy_mesh_create",
    "wy_view3d_create",
    "wy_instance_set_transform",
    "wy_view3d_clear_instances",
    "wy_view3d_set_camera",
    "wy_view3d_desc_init",
}
LOCK_PATH = "abi/wenyi.api.lock.json"
TEXT_PATH = "abi/wenyi.api.txt"


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def normalize(text: str) -> str:
    text = strip_comments(text)
    text = re.sub(r"\s+", " ", text)
    return text.strip()


def digest(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def read_normalized(path: Path) -> str:
    return normalize(path.read_text(encoding="utf-8"))


def c_functions(header_text: str, macro: str = "WY_API") -> list[str]:
    text = "\n".join(
        line for line in strip_comments(header_text).splitlines()
        if not line.lstrip().startswith("#")
    )
    text = re.sub(r"\s+", " ", text)
    declarations: list[str] = []
    for match in re.finditer(rf"\b{re.escape(macro)}\s+(.*?);", text, flags=re.DOTALL):
        declaration = re.sub(r"\s+", " ", match.group(1)).strip()
        if re.search(r"\b(?:wy|wy3d)_[A-Za-z0-9_]+\s*\(", declaration):
            declarations.append(declaration)
    return sorted(declarations)


def c_version(header_text: str) -> dict[str, int]:
    result: dict[str, int] = {}
    for part in ("MAJOR", "MINOR", "PATCH"):
        match = re.search(rf"#define\s+WY_VERSION_{part}\s+(\d+)", header_text)
        if not match:
            raise SystemExit(f"missing WY_VERSION_{part}")
        result[part.lower()] = int(match.group(1))
    return result


def run_layout_probe(probe: Path) -> list[dict[str, object]]:
    output = subprocess.check_output([str(probe)], text=True, encoding="utf-8")
    payload = json.loads(output)
    return payload.get("structs", [])


def platform_key() -> str:
    return "x64" if sys.maxsize > 2**32 else "x86"


def load_lock(root: Path) -> dict[str, object]:
    path = root / LOCK_PATH
    if not path.exists():
        raise SystemExit(f"missing API lock: {path}; run with --update after an intentional review")
    return json.loads(path.read_text(encoding="utf-8"))


def build_state(root: Path, probe: Path | None, probe32: Path | None) -> dict[str, object]:
    headers: dict[str, str] = {}
    for relative in HEADERS:
        path = root / relative
        if not path.exists():
            raise SystemExit(f"missing frozen public header: {relative}")
        headers[relative] = digest(read_normalized(path))
    parsed = {
        tier: c_functions((root / relative).read_text(encoding="utf-8"),
                          "WY_MEDIA_CORE_API" if tier == "media_core" else "WY_API")
        for tier, relative in C_TIERS.items()
    }
    app = sorted(set(parsed["app_core"]) | set(parsed["components"]))
    c_api = {
        "app": app,
        "app_core": parsed["app_core"],
        "app_runtime": parsed["app_runtime"],
        "components": parsed["components"],
        "diagnostics": parsed["diagnostics"],
        "platform": parsed["platform"],
        "backend": parsed["backend"],
        "3d": parsed["3d"],
        "media_core": parsed["media_core"],
    }
    version = c_version((root / C_TIERS["app_core"]).read_text(encoding="utf-8"))
    state: dict[str, object] = {
        "format": 2,
        "version": version,
        "headers": headers,
        "c_api": c_api,
    }
    if probe is not None:
        state["layout"] = run_layout_probe(probe)
        state["layout_key"] = platform_key()
    if probe32 is not None:
        state["layout32"] = run_layout_probe(probe32)
        state["layout32_key"] = "x86"
    return state


def write_text_surface(root: Path, state: dict[str, object]) -> None:
    lines = [
        "wenyi frozen public API",
        "",
        "This file is generated by tools/check_api_freeze.py --update.",
        "Do not edit it by hand.",
        "",
        f"version: {state['version']['major']}.{state['version']['minor']}.{state['version']['patch']}",
        "",
    ]
    app_total = len(state["c_api"]["app"])
    lines.append(
        f"C ABI functions (app: {app_total} = {len(state['c_api']['app_core'])} core + "
        f"{len(state['c_api']['components'])} component):")
    lines.extend(f"  {declaration}" for declaration in state["c_api"]["app"])
    lines.append("")
    for tier in ("app_runtime", "diagnostics", "platform", "backend", "3d", "media_core"):
        lines.append(f"C ABI functions ({tier}: {C_TIERS[tier]}):")
        lines.extend(f"  {declaration}" for declaration in state["c_api"][tier])
        lines.append("")
    (root / TEXT_PATH).write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def diff_values(name: str, expected: object, actual: object) -> bool:
    if expected == actual:
        return False
    print(f"API FREEZE FAILURE: {name} changed")
    if isinstance(expected, str) and isinstance(actual, str):
        print(f"  expected {expected}")
        print(f"  actual   {actual}")
    else:
        expected_text = json.dumps(expected, indent=2, sort_keys=True).splitlines()
        actual_text = json.dumps(actual, indent=2, sort_keys=True).splitlines()
        for line in difflib.unified_diff(expected_text, actual_text, fromfile="locked", tofile="current"):
            print(line)
    return True


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=str(Path(__file__).resolve().parents[1]))
    parser.add_argument("--layout-probe", default=None)
    parser.add_argument("--layout-probe32", default=None)
    parser.add_argument("--update", action="store_true", help="rewrite the lock; intentional changes only")
    args = parser.parse_args()
    root = Path(args.root).resolve()
    probe = Path(args.layout_probe).resolve() if args.layout_probe else None
    probe32 = Path(args.layout_probe32).resolve() if args.layout_probe32 else None
    state = build_state(root, probe, probe32)

    app = set(state["c_api"]["app"])
    app_runtime = set(state["c_api"]["app_runtime"])
    diagnostics = set(state["c_api"]["diagnostics"])
    tier_3d = set(state["c_api"]["3d"])
    tier_media = set(state["c_api"]["media_core"])
    problems: list[str] = []
    if len(app) != FINAL_APP_EXPORTS:
        problems.append(
            f"app surface must be exactly {FINAL_APP_EXPORTS} exports, got {len(app)}")
    if len(tier_media) != 1 or any(
            "wy_media_core_" not in symbol for symbol in tier_media):
        problems.append("media_core plugin tier must contain only the wy_media_core_get_api entry point")
    if tier_media & (app | app_runtime | diagnostics | tier_3d):
        problems.append("media_core plugin symbols must not leak into other ABI tiers")
    if app & diagnostics:
        problems.append("diagnostics symbols leaked into the app surface: " +
                        ", ".join(sorted(app & diagnostics)))
    if app & app_runtime:
        problems.append("application runtime symbols leaked into the 201 app surface: " +
                        ", ".join(sorted(app & app_runtime)))
    leaked_3d = sorted(app & LEGACY_3D_EXPORTS)
    if leaked_3d:
        problems.append("legacy 3D symbols leaked into the app surface: " +
                        ", ".join(leaked_3d))
    if not tier_3d:
        problems.append("separate 3D tier must contain the wy3d_ resource functions")
    if any(not symbol.split("(")[0].strip().split()[-1].startswith("wy3d_")
           for symbol in tier_3d):
        problems.append("the separate 3D tier may contain only wy3d_ symbols")
    if app & tier_3d or diagnostics & tier_3d or app_runtime & tier_3d:
        problems.append("3D tier symbols must not leak into other ABI tiers")
    if any("wy3d_" in symbol for symbol in app | diagnostics | app_runtime):
        problems.append("wy3d_ symbols must stay in the separate 3D tier")
    if problems:
        for problem in problems:
            print(f"API FREEZE FAILURE: {problem}")
        return 1

    if args.update:
        lock_path = root / LOCK_PATH
        lock_path.parent.mkdir(parents=True, exist_ok=True)
        # Preserve the separately generated 32-bit layout when this host has no
        # 32-bit probe; the 64-bit update must not erase unrelated evidence.
        if probe32 is None and lock_path.exists():
            previous = json.loads(lock_path.read_text(encoding="utf-8"))
            for key in ("layout32", "layout32_key"):
                if key in previous:
                    state[key] = previous[key]
        lock_path.write_text(json.dumps(state, indent=2, sort_keys=True) + "\n", encoding="utf-8",
                             newline="\n")
        write_text_surface(root, state)
        print(f"updated frozen API lock: {lock_path}")
        return 0

    locked = load_lock(root)
    failed = False
    for key in ("format", "version"):
        failed |= diff_values(key, locked.get(key), state.get(key))
    locked_headers = locked.get("headers", {})
    actual_headers = state["headers"]
    for relative in HEADERS:
        failed |= diff_values(f"header:{relative}", locked_headers.get(relative), actual_headers.get(relative))
    failed |= diff_values("c_api", locked.get("c_api"), state.get("c_api"))
    if probe is not None:
        failed |= diff_values("layout", locked.get("layout"), state.get("layout"))
        failed |= diff_values("layout_key", locked.get("layout_key"), state.get("layout_key"))
    if probe32 is not None:
        failed |= diff_values("layout32", locked.get("layout32"), state.get("layout32"))
        failed |= diff_values("layout32_key", locked.get("layout32_key"), state.get("layout32_key"))
    if failed:
        print("Public API is frozen. Restore the declaration or update the lock with an intentional versioned change.")
        return 1
    app_count = len(state["c_api"]["app"])
    core_count = len(state["c_api"]["app_core"])
    components_count = len(state["c_api"]["components"])
    runtime_count = len(state["c_api"]["app_runtime"])
    diagnostics_count = len(state["c_api"]["diagnostics"])
    platform_count = len(state["c_api"]["platform"])
    backend_count = len(state["c_api"]["backend"])
    tier_3d_count = len(state["c_api"]["3d"])
    media_core_count = len(state["c_api"]["media_core"])
    print(
        f"API freeze ok: {app_count} app C functions ({core_count} core + "
        f"{components_count} component), {runtime_count} app-runtime, "
        f"{diagnostics_count} diagnostics, {platform_count} platform, "
        f"{backend_count} backend, {tier_3d_count} 3d, {media_core_count} media_core plugin, "
        f"{len(state['headers'])} headers"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
