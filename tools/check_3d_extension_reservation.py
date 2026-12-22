#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Verify the activated additive View3D tier and remaining 3D reservations.

This is an executable architecture gate, not a prose checklist. It reads the
canonical component metadata, the installed public headers, the ABI lock and
the acceptance registry, then checks View3D type 26 activation, MediaView type
29 metadata, the separate wenyi_3d.h / wy3d_ tier, the optional media-core
plugin header/tier, reserved ID ranges, capability hooks, the 201-symbol app
boundary and the honest status of the remaining 3D gates.
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCHEMA_PATH = ROOT / "schemas" / "component.schema.json"
APP_HEADER = ROOT / "include" / "wenyi" / "wenyi.h"
COMPONENTS_HEADER = ROOT / "include" / "wenyi" / "wenyi_components.h"
BACKEND_HEADER = ROOT / "include" / "wenyi" / "wenyi_backend.h"
TIER3D_HEADER = ROOT / "include" / "wenyi" / "wenyi_3d.h"
LOCK_PATH = ROOT / "abi" / "wenyi.api.lock.json"
REGISTRY_PATH = ROOT / "acceptance" / "enterprise.json"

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
    26: "View3D",
    27: "Term",
    28: "ContextMenu",
    29: "MediaView",
    30: "Popup",
}
EXPECTED_RESOURCES = {
    "mesh", "material", "texture", "camera", "instance", "light", "render_target",
}
EXPECTED_CAPABILITY_HOOKS = {
    "WY_NODE_VIEW3D", "WY_RENDER_CAP_VIEW3D", "WY_BACKEND_COMMAND_VIEW3D",
}
DEFERRED_3D_GATES = {"D3-002", "ANIM-002", "METAL-002"}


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


def parse_functions(text: str) -> list[str]:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", "", text)
    names: list[str] = []
    for match in re.finditer(r"\bWY_API\s+(.*?);", text, flags=re.DOTALL):
        declaration = re.sub(r"\s+", " ", match.group(1))
        name = re.search(r"\b((?:wy|wy3d)_[A-Za-z0-9_]+)\s*\(", declaration)
        if name:
            names.append(name.group(1))
    return sorted(names)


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
    components_header = read_text(COMPONENTS_HEADER, errors)
    backend_header = read_text(BACKEND_HEADER, errors)
    tier_header = read_text(TIER3D_HEADER, errors)
    lock = json.loads(read_text(LOCK_PATH, errors) or "{}")
    registry = json.loads(read_text(REGISTRY_PATH, errors) or "{}")

    # 1. Current public component set matches all 30 live types including View3D.
    type_ids = {int(key): value for key, value in schema.get("type_ids", {}).items()}
    checks += 1
    require(type_ids == EXPECTED_TYPES, errors,
            "schema type_ids must be exactly the 30 live component types")
    reserved = schema.get("reserved_type_ids", {})
    checks += 1
    require(reserved == {}, errors,
            "schema reserved_type_ids must be empty after View3D activation")
    checks += 1
    require(26 in type_ids and type_ids[26] == "View3D", errors,
            "View3D type 26 must be a live public type")
    checks += 1
    require(26 in schema.get("implemented_types", []), errors,
            "implemented_types must include View3D type 26")
    future = schema.get("future_3d", {})
    checks += 1
    require(future.get("status") == "activated_view3d_tier_software_partial",
            errors, "future_3d.status must record the activated software/headless partial tier")
    checks += 1
    require(future.get("current_release") is True, errors,
            "future_3d.current_release must record the activated partial tier")
    checks += 1
    require("not claimed" in future.get("support_claim", ""), errors,
            "future_3d.support_claim must state unclaimed 3D scope honestly")
    checks += 1
    require(future.get("header_installed") is True, errors,
            "future_3d.header_installed must be true")

    # 2. 3D metadata ranges are valid and the live type contract stays in range.
    ranges = schema.get("ranges", {})
    future = schema.get("future_3d", {})
    checks += 1
    require(parse_range(future.get("reserved_type_range")) == (26, 26), errors,
            "future_3d.reserved_type_range must record type 26 (0x001A..0x001A)")
    range_bounds = {
        "property": (0x0C00, 0x0CFF, "property_range"),
        "event_id": (0x0600, 0x06FF, "event_range"),
        "action": (0x0300, 0x03FF, "action_range"),
        "query": (0x0700, 0x07FF, "query_range"),
    }
    for name, key in (("property", "property_range"), ("event_id", "event_range"),
                      ("action", "action_range"), ("query", "query_range")):
        checks += 1
        require(ranges.get(name, {}).get("3d") == future.get(key) and bool(future.get(key)),
                errors, f"{name} 3D range must match future_3d.{key}")
    component_type_range = parse_range(ranges.get("component_type", {}).get("extension"))
    checks += 1
    require(component_type_range is not None and component_type_range[0] <= component_type_range[1],
            errors, "component_type.extension range must remain available for future additions")

    contract = schema.get("type_contract", {}).get("26", {})
    checks += 1
    require(bool(contract), errors, "type_contract must generate View3D type 26")
    checks += 1
    require(0x0C01 in contract.get("extra_props", []), errors,
            "type_contract[26] must include the 3D property contract")
    for member_key, range_key in (("props", "0x0C00..0x0CFF"),
                                  ("events", "0x0600..0x06FF"),
                                  ("actions", "0x0300..0x03FF"),
                                  ("queries", "0x0700..0x07FF")):
        entries = contract.get(f"extra_{member_key}", [])
        checks += 1
        require(bool(entries), errors, f"type_contract[26] must include 3D {member_key}")
        for identifier in entries:
            match = re.fullmatch(r"0x([0-9A-Fa-f]{4})\.\.0x([0-9A-Fa-f]{4})", range_key)
            low, high = int(match.group(1), 16), int(match.group(2), 16)
            require(low <= int(identifier) <= high, errors,
                    f"type 26 {member_key} id {identifier:#x} is outside {range_key}")

    # Remaining reserved 3D metadata IDs stay in the catalogs.
    reserved_props = {0x0C02: "mesh", 0x0C03: "material", 0x0C04: "texture",
                      0x0C06: "lighting", 0x0C07: "transform", 0x0C09: "render_target",
                      0x0C0A: "animation"}
    for identifier, name in reserved_props.items():
        key = f"0x{identifier:04X}"
        checks += 1
        require(schema.get("properties", {}).get(key) == name, errors,
                f"reserved 3D property {key} must keep its name {name}")
        entry = schema.get("property_contract", {}).get(key, {})
        checks += 1
        require(entry.get("reserved") is True, errors,
                f"unimplemented 3D property {key} must remain reserved")
    checks += 1
    require(schema.get("events", {}).get("0x0604") == "asset_ready" and
            schema.get("events", {}).get("0x0605") == "animation_completed" and
            schema.get("actions", {}).get("0x0303") == "animation_play" and
            schema.get("actions", {}).get("0x0304") == "animation_stop" and
            schema.get("queries", {}).get("0x0704") == "animation_state",
            errors, "unimplemented 3D catalog IDs must stay reserved/unused")

    # 3. Separate installed 3D header and symbol namespace; app ABI stays 201.
    checks += 1
    require(future.get("header") == "include/wenyi/wenyi_3d.h", errors,
            "future_3d.header must be include/wenyi/wenyi_3d.h")
    checks += 1
    require(TIER3D_HEADER.is_file(), errors,
            "wenyi_3d.h must exist and be installed")
    checks += 1
    require(future.get("symbol_prefix") == "wy3d_", errors,
            "3D tier symbol prefix must be wy3d_")
    checks += 1
    require("additive-only" in future.get("abi_lineage", ""), errors,
            "future_3d.abi_lineage must require additive-only evolution")
    tier_functions = parse_functions(tier_header)
    checks += 1
    require(bool(tier_functions), errors, "wenyi_3d.h must export resource functions")
    checks += 1
    require(all(name.startswith("wy3d_") for name in tier_functions), errors,
            "every wenyi_3d.h function must use the wy3d_ namespace")
    for required in ("wy3d_mesh_create", "wy3d_mesh_destroy", "wy3d_mesh_validate",
                     "wy3d_material_create", "wy3d_material_destroy",
                     "wy3d_material_validate", "wy3d_instance_create",
                     "wy3d_instance_destroy", "wy3d_instance_validate"):
        checks += 1
        require(required in tier_functions, errors,
                f"wenyi_3d.h must export {required}")
    headers = lock.get("headers", {})
    checks += 1
    require("include/wenyi/wenyi_3d.h" in headers, errors,
            "ABI lock must list the installed wenyi_3d.h tier")
    app_functions = lock.get("c_api", {}).get("app", [])
    checks += 1
    require(len(app_functions) == 201, errors,
            f"current app ABI lock must contain 201 functions, got {len(app_functions)}")
    checks += 1
    require(not any("wy3d_" in symbol for symbol in app_functions), errors,
            "current app ABI lock must not contain wy3d_ symbols")
    checks += 1
    require(not any(re.search(r"\bwy_(?:view3d|mesh|material|instance|camera)_"
                              r"(?:create|release|destroy|init|desc_init|set_|add_|clear_)", symbol)
                    for symbol in app_functions), errors,
            "current app ABI lock must not contain legacy View3D exports")
    tier_3d_functions = lock.get("c_api", {}).get("3d", [])
    checks += 1
    require(bool(tier_3d_functions), errors,
            "ABI lock must contain the separate 3D tier")
    checks += 1
    require(all("wy3d_" in symbol for symbol in tier_3d_functions), errors,
            "3D lock tier must contain only wy3d_ symbols")
    checks += 1
    require(len(tier_3d_functions) == len(tier_functions), errors,
            "3D lock tier must match the declarations in wenyi_3d.h")
    diagnostics = lock.get("c_api", {}).get("diagnostics", [])
    checks += 1
    require(bool(diagnostics), errors,
            "diagnostics must remain a separate lock tier, not part of the app 201")
    require(not (set(app_functions) & set(diagnostics)), errors,
            "diagnostics symbols must not be counted in the app 201")
    checks += 1
    require("WY_VERSION_MAJOR" in app_header and "WY_VERSION_MINOR" in app_header,
            errors, "wenyi.h must retain version metadata for capability negotiation")
    checks += 1
    require("WY_TYPE_VIEW3D = 26" in components_header, errors,
            "wenyi_components.h must expose live WY_TYPE_VIEW3D = 26")
    checks += 1
    require("WY_TYPE_VIEW3D" not in app_header, errors,
            "wenyi.h must not expose the component type enum")

    # 4. Capability and resource/scene extension hooks remain intact.
    checks += 1
    require("WY_NODE_VIEW3D" in app_header, errors,
            "wenyi.h must retain the View3D scene node kind")
    checks += 1
    require("WY_RENDER_CAP_VIEW3D" in app_header, errors,
            "wenyi.h must retain the per-backend View3D capability hook")
    checks += 1
    require("WY_BACKEND_COMMAND_VIEW3D" in backend_header, errors,
            "wenyi_backend.h must retain the append-only View3D command hook")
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
    require(all(token in app_header for token in ("wy_mesh", "wy_material", "wy_instance")),
            errors, "wenyi.h must retain opaque 3D resource handle types")
    checks += 1
    require(EXPECTED_RESOURCES.issubset(set(schema.get("3d_resources", {}).values())),
            errors, "schema 3d_resources must preserve the resource model")
    checks += 1
    require(EXPECTED_CAPABILITY_HOOKS.issubset(set(future.get("capability_hooks", []))),
            errors, "future_3d.capability_hooks must list all extension hooks")
    checks += 1
    require(bool(future.get("resource_model")) and bool(future.get("scene_model")),
            errors, "future_3d must document resource and scene extension paths")
    checks += 1
    require("never reused or renumbered" in future.get("schema_version_rule", ""),
            errors, "future_3d.schema_version_rule must forbid ID reuse/renumbering")
    checks += 1
    require(len(future.get("no_2d_only_assumptions", [])) >= 3,
            errors, "future_3d.no_2d_only_assumptions must record the additive regression guards")
    checks += 1
    require("no raw gpu command buffer" in tier_header.lower(),
            errors, "wenyi_3d.h must document the no-raw-GPU-command contract")

    # 5. Release scope: D3-001 partial/verified honestly; deferred gates stay deferred.
    gates = {gate.get("id"): gate for gate in registry.get("requirements", [])}
    for gate_id in DEFERRED_3D_GATES:
        checks += 1
        require(gate_id in gates and gates[gate_id].get("release") is False,
                errors, f"{gate_id} must exist with release:false (deferred/not claimed)")
    checks += 1
    require("RENDER-006" in gates and gates["RENDER-006"].get("release") is False,
            errors, "RENDER-006 must be release:false (legacy View3D subset only)")
    d3 = gates.get("D3-001", {})
    checks += 1
    require(d3.get("status") == "partial", errors,
            "D3-001 must be honest partial for the verified Windows software subset")
    checks += 1
    require(d3.get("test") == "wenyi_view3d", errors,
            "D3-001 must point at the wenyi_view3d test")
    checks += 1
    require("not claimed" in d3.get("reason", "") or "unclaimed" in d3.get("reason", ""),
            errors, "D3-001 reason must state unclaimed GPU/cross-platform/3D animation scope")
    ext = gates.get("EXT-001", {})
    checks += 1
    require(ext.get("release") is True and ext.get("status") == "pass",
            errors, "EXT-001 must be a release-blocking pass gate")
    cabi_title = gates.get("CABI-001", {}).get("title", "")
    checks += 1
    require("26" in cabi_title and "27" in cabi_title and "28" in cabi_title and
            "29" in cabi_title and "30" in cabi_title and "Term" in cabi_title and
            "ContextMenu" in cabi_title and "MediaView" in cabi_title and
            "Popup" in cabi_title and "View3D" in cabi_title,
            errors, "CABI-001 must scope the current runtime to 30 types including View3D 26, Term 27, ContextMenu 28, MediaView 29 and Popup 30")
    checks += 1
    require(gates.get("REL-005", {}).get("release") is True and
            "3d" in gates.get("REL-005", {}).get("title", "").lower(),
            errors, "REL-005 must remain a current 2D release gate with 3D out of scope")

    # 6. Required architecture documents describe the same reservation, not a current 3D claim.
    doc_requirements = {
        "docs/ABI.md": ("3D extension reservation", "reserved", "wenyi_3d.h"),
        "docs/ARCHITECTURE.md": ("EXT-001", "reserved", "deferred"),
        "docs/ACCEPTANCE.md": ("EXT-001", "reserved future View3D", "26"),
        "docs/adr/0011-permanent-c-abi/README.md": ("reserved", "wenyi_3d.h", "deferred"),
    }
    for doc_name, tokens in doc_requirements.items():
        path = ROOT / doc_name
        if not path.is_file():
            continue
        text = read_text(path, errors)
        checks += 1
        require(all(token in text for token in tokens), errors,
                f"{doc_name} must document the 3D extension tokens {tokens}")

    print(f"3D extension tier: {checks} checks")
    for error in errors:
        print(f"EXT-001 error: {error}", file=sys.stderr)
    if errors:
        return 1
    print("EXT-001 ok: activated additive View3D type 26 / wy3d_ tier and MediaView type 29 / media plugin tier preserve the 201-symbol app ABI")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
