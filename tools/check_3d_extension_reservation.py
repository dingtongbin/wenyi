#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Verify that the current 2D architecture preserves future enterprise 3D.

This is an executable architecture gate, not a prose checklist. It reads the
canonical component metadata, the installed public headers, the current ABI lock
and the acceptance registry, then checks the reserved type/range IDs, future 3D
header namespace, capability hooks, resource/scene extension paths, additive
schema rules and the deferred release status of every 3D feature gate.

The checker deliberately does not verify a 3D implementation: current product
support is 2D only. It verifies that future 3D can be added without breaking the
current ABI or requiring a new incompatible lineage.
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCHEMA_PATH = ROOT / "schemas" / "component.schema.json"
APP_HEADER = ROOT / "include" / "wenyi" / "wenyi.h"
BACKEND_HEADER = ROOT / "include" / "wenyi" / "wenyi_backend.h"
FUTURE_HEADER = ROOT / "include" / "wenyi" / "wenyi_3d.h"
LOCK_PATH = ROOT / "abi" / "wenyi.api.lock.json"
REGISTRY_PATH = ROOT / "acceptance" / "enterprise.json"
CHECK_ACCEPTANCE = ROOT / "tools" / "check_acceptance.py"

EXPECTED_TYPES = {
    1: "Component",
    2: "Button",
    3: "IconButton",
    4: "Checkbox",
    5: "Radio",
    6: "Toggle",
    7: "Range",
    8: "Input",
    9: "TextArea",
    10: "ScrollArea",
    11: "Scrollbar",
    12: "List",
    13: "Text",
    14: "ProgressBar",
    15: "Spinner",
    16: "Badge",
    17: "Divider",
    18: "Spacer",
    19: "Tooltip",
    20: "Modal",
    21: "Notification",
    22: "FocusScope",
    23: "Row",
    24: "Column",
    25: "Container",
    27: "Term", 28: "ContextMenu",
}
EXPECTED_RESOURCES = {
    "mesh", "material", "texture", "camera", "instance", "light", "render_target",
}
EXPECTED_CAPABILITY_HOOKS = {
    "WY_NODE_VIEW3D", "WY_RENDER_CAP_VIEW3D", "WY_BACKEND_COMMAND_VIEW3D",
}
FUTURE_3D_GATES = {"D3-001", "D3-002", "ANIM-002", "METAL-002"}


def read_text(path: Path, errors: list[str]) -> str:
    if not path.is_file():
        errors.append(f"missing required file: {path.relative_to(ROOT)}")
        return ""
    return path.read_text(encoding="utf-8")


def require(condition: bool, errors: list[str], message: str) -> None:
    if not condition:
        errors.append(message)


def parse_range(value: object) -> tuple[int, int] | None:
    if not isinstance(value, str):
        return None
    match = re.fullmatch(r"0x([0-9A-Fa-f]+)\.\.0x([0-9A-Fa-f]+)", value)
    if not match:
        return None
    return int(match.group(1), 16), int(match.group(2), 16)


def enum_members(text: str, enum_name: str) -> dict[str, int]:
    match = re.search(
        rf"typedef\s+enum\s+{re.escape(enum_name)}\s*\{{(.*?)\}}\s*{re.escape(enum_name)};",
        text,
        re.DOTALL,
    )
    if not match:
        return {}
    members: dict[str, int] = {}
    for name, value in re.findall(r"([A-Z][A-Z0-9_]*)\s*=\s*(\d+)", match.group(1)):
        members[name] = int(value)
    return members


def main() -> int:
    errors: list[str] = []
    checks = 0

    schema = json.loads(read_text(SCHEMA_PATH, errors) or "{}")
    app_header = read_text(APP_HEADER, errors)
    backend_header = read_text(BACKEND_HEADER, errors)
    lock = json.loads(read_text(LOCK_PATH, errors) or "{}")
    registry = json.loads(read_text(REGISTRY_PATH, errors) or "{}")
    acceptance_checker = read_text(CHECK_ACCEPTANCE, errors)

    # 1. Current public component set matches EXPECTED_TYPES (27 live types);
    # View3D type 26 is reserved.
    type_ids = {int(key): value for key, value in schema.get("type_ids", {}).items()}
    checks += 1
    require(type_ids == EXPECTED_TYPES, errors,
            "schema type_ids must be exactly the current live component types")
    reserved = schema.get("reserved_type_ids", {})
    checks += 1
    require(reserved == {"26": "View3D"}, errors,
            "schema reserved_type_ids must contain only future View3D type 26")
    checks += 1
    require(26 not in type_ids, errors,
            "View3D type 26 must not be listed as a current public type")
    checks += 1
    require(schema.get("future_3d", {}).get("status") == "deferred_future_enterprise_target",
            errors, "future_3d.status must be deferred_future_enterprise_target")
    checks += 1
    require(schema.get("future_3d", {}).get("current_release") is False,
            errors, "future_3d.current_release must be false")
    checks += 1
    require(schema.get("future_3d", {}).get("support_claim") == "none",
            errors, "future_3d.support_claim must be none")

    # 2. Reserved type and metadata ranges are disjoint extension slots.
    ranges = schema.get("ranges", {})
    future = schema.get("future_3d", {})
    component_range = parse_range(future.get("reserved_type_range"))
    checks += 1
    require(component_range is not None and component_range[0] <= 26 <= component_range[1],
            errors, "future_3d.reserved_type_range must contain type 26")
    checks += 1
    require(component_range is not None and component_range == (26, 26),
            errors, "future_3d.reserved_type_range must reserve type 26 only (Term 27 and ContextMenu 28 are live)")
    extension_range = parse_range(ranges.get("component_type", {}).get("extension"))
    checks += 1
    require(extension_range is not None and extension_range[0] <= extension_range[1],
            errors, "component_type.extension range must remain available for future additions")
    for name, key in (
        ("property", "property_range"),
        ("event_id", "event_range"),
        ("action", "action_range"),
        ("query", "query_range"),
    ):
        checks += 1
        require(ranges.get(name, {}).get("3d") == future.get(key) and bool(future.get(key)),
                errors, f"{name} 3D range must match future_3d.{key}")
    checks += 1
    require(26 not in {int(key) for key in schema.get("type_contract", {})},
            errors, "type_contract must not generate current wrappers for reserved type 26")
    checks += 1
    require(bool(future.get("type_contract")), errors,
            "future_3d.type_contract must preserve the reserved View3D metadata")

    # 3. Separate future header and symbol namespace; current ABI stays 2D/app-only.
    checks += 1
    require(future.get("header") == "include/wenyi/wenyi_3d.h",
            errors, "future_3d.header must be include/wenyi/wenyi_3d.h")
    checks += 1
    require(future.get("header_installed") is False and not FUTURE_HEADER.exists(),
            errors, "wenyi_3d.h must not be installed or claimed live in the current release")
    checks += 1
    require(future.get("symbol_prefix") == "wy3d_",
            errors, "future_3d.symbol_prefix must isolate the future tier as wy3d_")
    checks += 1
    require("additive-only" in future.get("abi_lineage", ""),
            errors, "future_3d.abi_lineage must require additive-only evolution")
    checks += 1
    require("2D reaches an excellent production state" in future.get("activation_condition", ""),
            errors, "future_3d.activation_condition must defer activation until 2D excellence")
    headers = lock.get("headers", {})
    checks += 1
    require(all("wenyi_3d.h" not in key for key in headers),
            errors, "current ABI lock must not list the future wenyi_3d.h tier")
    app_functions = lock.get("c_api", {}).get("app", [])
    checks += 1
    require(len(app_functions) == 201,
            errors, f"current app ABI lock must contain 201 functions, got {len(app_functions)}")
    checks += 1
    require(not any("wy3d_" in symbol for symbol in app_functions),
            errors, "current app ABI lock must not contain future wy3d_ symbols")
    checks += 1
    require(not any(re.search(r"\bwy_(?:view3d|mesh|material|instance|camera)_", symbol)
                    for symbol in app_functions),
            errors, "current app ABI lock must not contain legacy View3D exports")
    checks += 1
    diagnostics = lock.get("c_api", {}).get("diagnostics", [])
    require(bool(diagnostics), errors,
            "diagnostics must be a separate lock tier, not part of the app 201")
    require(not (set(app_functions) & set(diagnostics)), errors,
            "diagnostics symbols must not be counted in the app 201")
    checks += 1
    require("WY_VERSION_MAJOR" in app_header and "WY_VERSION_MINOR" in app_header,
            errors, "wenyi.h must retain version metadata for future capability negotiation")

    # 4. Backend/platform capability and resource/scene extension hooks remain.
    checks += 1
    require("WY_NODE_VIEW3D" in app_header,
            errors, "wenyi.h must retain the View3D scene node kind extension point")
    checks += 1
    require("WY_RENDER_CAP_VIEW3D" in app_header,
            errors, "wenyi.h must retain the per-backend View3D capability hook")
    checks += 1
    require("WY_BACKEND_COMMAND_VIEW3D" in backend_header,
            errors, "wenyi_backend.h must retain the append-only View3D command hook")
    checks += 1
    require("uint32_t capabilities" in backend_header and "wy_render_capability" in backend_header,
            errors, "render backend adapter must carry the shared render-capability mask")
    node_kinds = enum_members(app_header, "wy_node_kind")
    checks += 1
    require(bool(node_kinds) and node_kinds.get("WY_NODE_VIEW3D") == max(node_kinds.values()),
            errors, "WY_NODE_VIEW3D must remain the append-only last scene node kind")
    backend_commands = enum_members(backend_header, "wy_backend_command_kind")
    checks += 1
    require(bool(backend_commands) and
            backend_commands.get("WY_BACKEND_COMMAND_VIEW3D") == max(backend_commands.values()),
            errors, "WY_BACKEND_COMMAND_VIEW3D must remain the append-only last backend command")
    checks += 1
    require("WY_TYPE_VIEW3D" not in app_header,
            errors, "the current app header must not expose a live generic WY_TYPE_VIEW3D")
    checks += 1
    require(all(token in app_header for token in ("wy_mesh", "wy_material", "wy_instance")),
            errors, "wenyi.h must retain opaque 3D resource handle types")
    checks += 1
    require(EXPECTED_RESOURCES.issubset(set(schema.get("3d_resources", {}).values())),
            errors, "schema 3d_resources must preserve the future resource model")
    checks += 1
    require(EXPECTED_CAPABILITY_HOOKS.issubset(set(future.get("capability_hooks", []))),
            errors, "future_3d.capability_hooks must list all current extension hooks")
    checks += 1
    require(bool(future.get("resource_model")) and bool(future.get("scene_model")),
            errors, "future_3d must document resource and scene extension paths")
    checks += 1
    require("never reused or renumbered" in future.get("schema_version_rule", ""),
            errors, "future_3d.schema_version_rule must forbid ID reuse/renumbering")
    checks += 1
    require(len(future.get("no_2d_only_assumptions", [])) >= 3,
            errors, "future_3d.no_2d_only_assumptions must record the 2D-only regression guards")

    # 5. Release scope: current 3D gates are deferred; the 2D component contract stays.
    gates = {gate.get("id"): gate for gate in registry.get("requirements", [])}
    for gate_id in FUTURE_3D_GATES:
        checks += 1
        require(gate_id in gates and gates[gate_id].get("release") is False,
                errors, f"{gate_id} must exist with release:false (deferred future 3D)")
    checks += 1
    require("RENDER-006" in gates and gates["RENDER-006"].get("release") is False,
            errors, "RENDER-006 must be release:false (legacy View3D subset only)")
    checks += 1
    ext = gates.get("EXT-001", {})
    require(ext.get("release") is True and ext.get("status") == "pass",
            errors, "EXT-001 must be a release-blocking pass gate")
    checks += 1
    cabi_title = gates.get("CABI-001", {}).get("title", "")
    require("26" in cabi_title and "27" in cabi_title and "28" in cabi_title and
            "Term" in cabi_title and "ContextMenu" in cabi_title and "View3D" in cabi_title,
            errors, "CABI-001 must scope the current runtime to 27 types with Term 27 and ContextMenu 28 plus reserved View3D type 26")
    checks += 1
    require(gates.get("REL-005", {}).get("release") is True and
            "future 3d" in gates.get("REL-005", {}).get("title", "").lower(),
            errors, "REL-005 must remain a current 2D release gate with future 3D out of scope")
    checks += 1
    require("EXT" in acceptance_checker and "REQUIRED_FAMILIES" in acceptance_checker,
            errors, "tools/check_acceptance.py must require the EXT gate family")

    # 6. Required architecture documents describe the same reservation, not a current 3D claim.
    doc_requirements = {
        "docs/ABI.md": ("3D extension reservation", "reserved", "wenyi_3d.h"),
        "docs/ARCHITECTURE.md": ("EXT-001", "reserved", "deferred"),
        "docs/ACCEPTANCE.md": ("EXT-001", "reserved future View3D", "26"),
        "docs/adr/0011-permanent-c-abi/README.md": ("reserved", "wenyi_3d.h", "deferred"),
    }
    for doc_name, tokens in doc_requirements.items():
        # Internal design documents are local-only and not part of the public
        # repository; verify them when present, otherwise fall back to the
        # machine-readable schema and acceptance checks above.
        path = ROOT / doc_name
        if not path.is_file():
            continue
        text = read_text(path, errors)
        checks += 1
        require(all(token in text for token in tokens), errors,
                f"{doc_name} must document the 3D extension reservation tokens {tokens}")

    print(f"3D extension reservation: {checks} checks")
    for error in errors:
        print(f"EXT-001 error: {error}", file=sys.stderr)
    if errors:
        return 1
    print("EXT-001 ok: current 2D ABI reserves future enterprise 3D without a current 3D claim")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
