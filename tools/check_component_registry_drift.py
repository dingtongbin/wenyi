#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Executable CABI-003 registry drift/freeze gate.

Cross-checks the canonical component schema, the generated registry table,
the public component header constants, the ABI lock counts and the schema's
selfcheck matrix totals. The gate fails on stale generated data, mismatched
IDs/names, missing implemented type metadata or an inconsistent 30-card /
260-interaction conformance matrix.
"""

from __future__ import annotations

import hashlib
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCHEMA_PATH = ROOT / "schemas" / "component.schema.json"
GENERATED_PATH = ROOT / "src" / "core" / "component_registry_data.h"
COMPONENTS_HEADER = ROOT / "include" / "wenyi" / "wenyi_components.h"
APP_HEADER = ROOT / "include" / "wenyi" / "wenyi.h"
LOCK_PATH = ROOT / "abi" / "wenyi.api.lock.json"

EXPECTED_TYPES = {
    1: "Component", 2: "Button", 3: "IconButton", 4: "Checkbox", 5: "Radio",
    6: "Toggle", 7: "Range", 8: "Input", 9: "TextArea", 10: "ScrollArea",
    11: "Scrollbar", 12: "List", 13: "Text", 14: "ProgressBar", 15: "Spinner",
    16: "Badge", 17: "Divider", 18: "Spacer", 19: "Tooltip", 20: "Modal",
    21: "Notification", 22: "FocusScope", 23: "Row", 24: "Column", 25: "Container",
    26: "View3D", 27: "Term", 28: "ContextMenu", 29: "MediaView", 30: "Popup",
}
EXPECTED_STYLE_PROPERTIES = {
    1: "color", 2: "background", 3: "border", 4: "radius", 5: "shadow",
    6: "opacity", 7: "cursor", 8: "typography", 9: "spacing", 10: "layout",
}
EXPECTED_STYLE_STATES = {
    1: "normal", 2: "hover", 3: "pressed", 4: "disabled", 5: "focus",
    6: "selected", 7: "error",
}
EXPECTED_ROLES = {
    0: "none", 1: "generic", 2: "button", 3: "checkbox", 4: "radio",
    5: "switch", 6: "slider", 7: "text_input", 8: "label", 9: "image",
    10: "list", 11: "list_item", 12: "dialog", 13: "progress", 14: "group",
    15: "tooltip", 16: "status", 17: "alert", 18: "menu", 19: "menu_item",
}
EXPECTED_FEATURES = {
    0: "component_runtime", 1: "content_registry", 2: "style_primitives",
    3: "text_input", 4: "component_subscriptions", 5: "2d_animation",
    6: "diagnostics", 7: "3d", 8: "context_post", 9: "app_subscriptions",
    10: "app_defined_types",
}
EXPECTED_ANIMATION_CAPABILITIES = {
    1: "transform", 2: "camera", 3: "material", 4: "reduced_motion",
    5: "timeline", 6: "callback",
}
EXPECTED_ANIMATION_CURRENT = {1, 4, 5, 6}
EXPECTED_3D_RESOURCES = {
    1: "mesh", 2: "material", 3: "texture", 4: "camera", 5: "instance",
    6: "light", 7: "render_target",
}
EXPECTED_DOMAINS = {
    1: "abi", 2: "argument", 3: "state", 4: "memory", 5: "io", 6: "gpu",
    7: "platform", 8: "component", 9: "query", 10: "resource", 11: "a11y",
    12: "style", 13: "data", 14: "dialog", 15: "animation",
    16: "diagnostics", 17: "3d",
}


def c_constant_name(prefix: str, name: str) -> str:
    snake = re.sub(r"(?<=[a-z])(?=[A-Z])", "_", name)
    snake = re.sub(r"(?<=[A-Z])(?=[A-Z][a-z])", "_", snake)
    return prefix + re.sub(r"[^A-Za-z0-9]+", "_", snake).upper()


def parse_header_constants(text: str) -> dict[str, int]:
    constants: dict[str, int] = {}
    for name, value in re.findall(
            r"\b(WY_[A-Z0-9_]+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)u?", text):
        constants[name] = int(value, 0)
    for name, value in re.findall(
            r"#define\s+(WY_[A-Z0-9_]+)\s+\(?((?:0x[0-9A-Fa-f]+)|\d+)u?\)?", text):
        constants.setdefault(name, int(value, 0))
    return constants


def main() -> int:
    errors: list[str] = []
    schema_raw = SCHEMA_PATH.read_bytes()
    schema = json.loads(schema_raw.decode("utf-8"))
    schema_hash = hashlib.sha256(schema_raw).hexdigest()

    # 1. Schema identity and current/reserved type sets.
    type_ids = {int(key): value for key, value in schema.get("type_ids", {}).items()}
    if type_ids != EXPECTED_TYPES:
        errors.append("schema type_ids drift from the current live component types")
    reserved = {int(key): value for key, value in schema.get("reserved_type_ids", {}).items()}
    if reserved:
        errors.append("schema reserved_type_ids must be empty after View3D activation")
    if 26 not in type_ids or "26" not in schema.get("type_contract", {}):
        errors.append("View3D type 26 must be generated in the current type contract")
    implemented = {int(value) for value in schema.get("implemented_types", [])}
    if implemented != set(EXPECTED_TYPES):
        errors.append("implemented_types must be exactly the current live types")
    future = schema.get("future_3d", {})
    if future.get("status") != "activated_view3d_tier_software_partial":
        errors.append("future_3d must record the activated software/headless partial tier")
    if future.get("current_release") is not True or "not claimed" not in future.get(
            "support_claim", ""):
        errors.append("future_3d must record honest partial support and unclaimed 3D scope")
    if future.get("header_installed") is not True:
        errors.append("future_3d.header_installed must be true")
    if future.get("reserved_type_ids") != []:
        errors.append("future_3d.reserved_type_ids must be empty")
    if future.get("reserved_type_range") != "0x001A..0x001A":
        errors.append("future_3d.reserved_type_range must record type 26 (0x001A..0x001A)")
    view3d_contract = schema.get("type_contract", {}).get("26", {})
    expected_view3d_props = {
        0x0C01, 0x0C05, 0x0C08, 0x0C0B, 0x0C0C, 0x0C0D, 0x0C0E, 0x0C0F, 0x0C10,
    }
    if set(view3d_contract.get("extra_props", [])) != expected_view3d_props:
        errors.append("type 26 property contract must match the live View3D properties")
    if set(view3d_contract.get("extra_actions", [])) != {
            0x0301, 0x0302, 0x0305, 0x0306, 0x0307, 0x0308, 0x0309}:
        errors.append("type 26 action contract must match the live View3D actions")
    if set(view3d_contract.get("extra_queries", [])) != {0x0701, 0x0702, 0x0703, 0x0705}:
        errors.append("type 26 query contract must match the live View3D queries")
    if set(view3d_contract.get("extra_events", [])) != {0x0601, 0x0602, 0x0603}:
        errors.append("type 26 event contract must match the live View3D events")

    # 2. ID catalogs and contract membership.
    catalogs = {
        "property": schema.get("properties", {}),
        "event": schema.get("events", {}),
        "action": schema.get("actions", {}),
        "query": schema.get("queries", {}),
    }
    contracts = {
        "property": schema.get("property_contract", {}),
        "event": schema.get("event_contract", {}),
        "action": schema.get("action_contract", {}),
        "query": schema.get("query_contract", {}),
    }
    for name in catalogs:
        if set(catalogs[name]) != set(contracts[name]):
            errors.append(f"{name} catalog and contract key sets differ")
    for key, entry in contracts["property"].items():
        catalog_name = catalogs["property"].get(key)
        if entry.get("name") != catalog_name:
            errors.append(f"property {key} name disagrees with catalog")
        if entry.get("value_kind") not in schema.get("value_kinds", {}):
            errors.append(f"property {key} has invalid value_kind")
        if "default" not in entry and "read_only" not in entry and not entry.get("pending"):
            errors.append(f"property {key} lacks default/read-only/pending decision")
    classes = schema.get("event_class_indices", {})
    for key, entry in contracts["event"].items():
        if entry.get("name") != catalogs["event"].get(key):
            errors.append(f"event {key} name disagrees with catalog")
        if entry.get("event_class") not in classes:
            errors.append(f"event {key} has unknown event class")
    for key, entry in contracts["action"].items():
        if entry.get("name") != catalogs["action"].get(key):
            errors.append(f"action {key} name disagrees with catalog")
        if entry.get("min_args", 0) > entry.get("max_args", 0):
            errors.append(f"action {key} has invalid arg range")
    for key, entry in contracts["query"].items():
        if entry.get("name") != catalogs["query"].get(key):
            errors.append(f"query {key} name disagrees with catalog")

    common = schema.get("common", {})
    for member_key, contract_name in (("props", "property"), ("events", "event"),
                                      ("actions", "action"), ("queries", "query")):
        for identifier in common.get(member_key, []):
            if f"0x{int(identifier):04X}" not in contracts[contract_name]:
                errors.append(f"common {member_key} {identifier} missing from {contract_name} contract")
        for type_key, entry in schema.get("type_contract", {}).items():
            type_id = int(type_key)
            if type_id not in EXPECTED_TYPES:
                errors.append(f"type_contract contains non-current type {type_id}")
                continue
            items = entry.get(f"extra_{member_key}", [])
            if len(items) != len(set(items)):
                errors.append(f"type {type_id} has duplicate extra {member_key}")
            for identifier in items:
                if f"0x{int(identifier):04X}" not in contracts[contract_name]:
                    errors.append(f"type {type_id} extra {member_key} {identifier} missing")

    # 3. Style, a11y, features, capabilities, resources and domains.
    checks = (
        ("style_properties", EXPECTED_STYLE_PROPERTIES),
        ("style_states", EXPECTED_STYLE_STATES),
        ("a11y_roles", EXPECTED_ROLES),
        ("animation_capabilities", EXPECTED_ANIMATION_CAPABILITIES),
        ("3d_resources", EXPECTED_3D_RESOURCES),
        ("domains", EXPECTED_DOMAINS),
    )
    for key, expected in checks:
        actual = {int(item): value for item, value in schema.get(key, {}).items()}
        if actual != expected:
            errors.append(f"schema {key} drift")
    features = {int(entry.get("bit", -1)): entry for entry in schema.get("features", [])}
    if {bit: entry.get("name") for bit, entry in features.items()} != EXPECTED_FEATURES:
        errors.append("schema feature bits/names drift")
    supported_expected = {0, 1, 2, 3, 4, 5, 7}
    for bit, entry in features.items():
        supported = bool(entry.get("supported"))
        if supported != (bit in supported_expected):
            errors.append(f"feature {bit} supported flag drift")
    if set(schema.get("animation_capabilities_current", [])) != EXPECTED_ANIMATION_CURRENT:
        errors.append("animation_capabilities_current drift")

    # 4. Selfcheck matrix: 30 cards / 260 observed interactions.
    cards = schema.get("selfcheck_cards", [])
    totals = schema.get("selfcheck_totals", {})
    if len(cards) != 30:
        errors.append(f"selfcheck_cards must have 30 cards, got {len(cards)}")
    observed = sum(int(card.get("observed", 0)) for card in cards)
    required = sum(int(card.get("required", 0)) for card in cards)
    if observed != 260 or required != 239:
        errors.append(f"selfcheck matrix totals must be 239 required / 260 observed, got {required}/{observed}")
    if totals != {"cards": 30, "required": 239, "observed": 260}:
        errors.append("selfcheck_totals must record 30 cards / 239 required / 260 observed")

    # 5. Generated registry table is byte-stable and pinned to this schema hash.
    sys.path.insert(0, str(ROOT / "tools"))
    try:
        import generate_component_registry as generator  # type: ignore
    except Exception as error:  # noqa: BLE001
        errors.append(f"cannot import component registry generator: {error}")
        generator = None
    if generator is not None:
        expected_text = generator.render(SCHEMA_PATH)
        actual_text = GENERATED_PATH.read_text(encoding="utf-8").replace("\r\n", "\n") \
            if GENERATED_PATH.is_file() else ""
        if not actual_text:
            errors.append("generated component_registry_data.h is missing")
        elif actual_text != expected_text:
            errors.append("generated component_registry_data.h is stale")
        match = re.search(r'kSchemaSha256\[\]\s*=\s*"([0-9a-f]{64})"', actual_text)
        if not match or match.group(1) != schema_hash:
            errors.append("generated header schema hash does not match component.schema.json")
        for array_name, expected_size in (
                ("kTypes", len(EXPECTED_TYPES)), ("kReservedTypes", 1),
                ("kProperties", len(contracts["property"])),
                ("kEvents", len(contracts["event"])),
                ("kActions", len(contracts["action"])),
                ("kQueries", len(contracts["query"])),
                ("kStyleProperties", 10), ("kStyleStates", 7),
                ("kA11yRoles", len(EXPECTED_ROLES)), ("kFeatures", 11),
                ("kAnimationCapabilities", 6), ("kResources3D", 7),
                ("kDomains", 17)):
            pattern = f" {array_name}[{expected_size}] = "
            if pattern not in expected_text:
                errors.append(f"generated table {array_name} does not declare expected size {expected_size}")

    # 6. Public header constants match the schema catalogs.
    header_constants = parse_header_constants(COMPONENTS_HEADER.read_text(encoding="utf-8"))
    for type_id, name in EXPECTED_TYPES.items():
        expected_constant = c_constant_name("WY_TYPE_", name)
        if header_constants.get(expected_constant) != type_id:
            errors.append(f"header missing {expected_constant} = {type_id}")
    if header_constants.get("WY_TYPE_VIEW3D") != 26:
        errors.append("header must expose live WY_TYPE_VIEW3D = 26")
    for prefix, catalog_key in (
            ("WY_PROP_", "property"),
            ("WY_ACTION_", "action"),
            ("WY_QUERY_", "query")):
        valid = {}
        for key, name in catalogs[catalog_key].items():
            valid[int(key, 16)] = name
        for const_name, value in header_constants.items():
            if not const_name.startswith(prefix):
                continue
            if const_name == "WY_QUERY_STOP":
                continue
            if value == 0 or value not in valid:
                continue
            expected_name = c_constant_name(prefix, valid[value])
            if const_name != expected_name and const_name != expected_name.replace(
                    "WY_EVENT_", "WY_COMPONENT_EVENT_"):
                errors.append(f"header constant {const_name}={value:#x} disagrees with schema name {valid[value]!r}")
    event_valid = {int(key, 16): name for key, name in catalogs["event"].items()}
    for const_name, value in header_constants.items():
        if not (const_name.startswith("WY_EVENT_") or
                const_name.startswith("WY_COMPONENT_EVENT_")):
            continue
        if any(token in const_name for token in (
                "CLASS_", "FLAG_", "EVENT_CONTINUE", "EVENT_STOP", "_MASK")):
            continue
        if value in event_valid:
            expected_name = c_constant_name("WY_COMPONENT_EVENT_", event_valid[value])
            alt_name = c_constant_name("WY_EVENT_", event_valid[value])
            if const_name not in (expected_name, alt_name):
                errors.append(f"header constant {const_name}={value:#x} disagrees with schema event {event_valid[value]!r}")
    for const_name, value in header_constants.items():
        if const_name.startswith("WY_STYLE_PROPERTY_"):
            name = const_name[len("WY_STYLE_PROPERTY_"):].lower()
            if EXPECTED_STYLE_PROPERTIES.get(value) != name:
                errors.append(f"header style property constant drift: {const_name}={value}")
        if const_name.startswith("WY_STYLE_STATE_"):
            name = const_name[len("WY_STYLE_STATE_"):].lower()
            if EXPECTED_STYLE_STATES.get(value) != name:
                errors.append(f"header style state constant drift: {const_name}={value}")
        if const_name.startswith("WY_FEATURE_"):
            name = const_name[len("WY_FEATURE_"):].lower()
            if EXPECTED_FEATURES.get(value) != name:
                errors.append(f"header feature constant drift: {const_name}={value}")
        if const_name.startswith("WY_DOMAIN_"):
            name = const_name[len("WY_DOMAIN_"):].lower()
            if EXPECTED_DOMAINS.get(value) != name:
                errors.append(f"header domain constant drift: {const_name}={value}")

    # 7. Header ABI macros and lock counts agree with the schema and each other.
    header_text = APP_HEADER.read_text(encoding="utf-8")
    components_text = COMPONENTS_HEADER.read_text(encoding="utf-8")
    abi = schema.get("abi", {})
    for part, macro in (("major", "WY_VERSION_MAJOR"), ("minor", "WY_VERSION_MINOR"),
                        ("revision", "WY_VERSION_PATCH"),
                        ("feature_level", "WY_ABI_FEATURE_LEVEL")):
        source = header_text if macro.startswith("WY_VERSION_") else components_text
        match = re.search(rf"#define\s+{macro}\s+(\d+)", source)
        if not match or int(match.group(1)) != int(abi.get(part, -1)):
            errors.append(f"schema abi.{part} disagrees with {macro}")
    if "WY_TYPE_VIEW3D" in header_text:
        errors.append("wenyi.h must not expose live WY_TYPE_VIEW3D")
    if LOCK_PATH.is_file():
        lock = json.loads(LOCK_PATH.read_text(encoding="utf-8"))
        c_api = lock.get("c_api", {})
        if len(c_api.get("app", [])) != 201:
            errors.append("lock app surface must remain exactly 201")
        if len(c_api.get("components", [])) != 48:
            errors.append("lock component subset must remain 48")
        if len(c_api.get("app_runtime", [])) != 123:
            errors.append("lock app_runtime tier must remain 123")
        if len(c_api.get("diagnostics", [])) != 54:
            errors.append("lock diagnostics tier must remain 54")
        tier_3d = c_api.get("3d", [])
        if len(tier_3d) != 18:
            errors.append("lock 3D tier must contain 18 wy3d_ resource functions")
        if any("wy3d_" not in symbol for symbol in tier_3d):
            errors.append("lock 3D tier must contain only wy3d_ symbols")
        if "include/wenyi/wenyi_3d.h" not in lock.get("headers", {}):
            errors.append("lock headers must include include/wenyi/wenyi_3d.h")
        tier_media = c_api.get("media_core", [])
        if len(tier_media) != 1 or not tier_media[0].strip().startswith("const wy_media_core_api*"):
            errors.append("lock media_core plugin tier must contain the wy_media_core_get_api entry point")
        if "include/wenyi/wenyi_media_core.h" not in lock.get("headers", {}):
            errors.append("lock headers must include include/wenyi/wenyi_media_core.h")

    if errors:
        print("component registry drift gate failed:")
        for error in errors:
            print(f"  {error}")
        return 1
    print("component registry drift gate ok: schema/generated/header/selfcheck/lock consistent "
          f"({len(type_ids)} live types including View3D 26, MediaView 29 and Popup 30, 239/260 matrix, sha256 {schema_hash[:12]})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
