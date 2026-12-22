#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Generate the compiled component registry table from component.schema.json.

The generated header is an implementation detail under src/core; it is not a
public header and it is not a second source of truth. The canonical metadata is
the schema. `--check` verifies the checked-in header is byte-identical to a
fresh generation.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCHEMA_PATH = ROOT / "schemas" / "component.schema.json"
OUTPUT_PATH = ROOT / "src" / "core" / "component_registry_data.h"

EXPECTED_TYPES = {
    1: "Component", 2: "Button", 3: "IconButton", 4: "Checkbox", 5: "Radio",
    6: "Toggle", 7: "Range", 8: "Input", 9: "TextArea", 10: "ScrollArea",
    11: "Scrollbar", 12: "List", 13: "Text", 14: "ProgressBar", 15: "Spinner",
    16: "Badge", 17: "Divider", 18: "Spacer", 19: "Tooltip", 20: "Modal",
    21: "Notification", 22: "FocusScope", 23: "Row", 24: "Column", 25: "Container",
    26: "View3D", 27: "Term", 28: "ContextMenu", 29: "MediaView", 30: "Popup",
}

FLAG_BITS = {
    "reserved": 1,
    "read_only": 2,
    "inherited": 4,
    "required": 8,
    "clamped": 16,
    "type_specific": 32,
    "implemented": 64,
}
TRANSPORT = {"normal": 0, "dedicated": 1, "style_slot": 2}


class SchemaError(RuntimeError):
    pass


def load_schema(path: Path = SCHEMA_PATH) -> tuple[dict, str]:
    raw = path.read_bytes()
    return json.loads(raw.decode("utf-8")), hashlib.sha256(raw).hexdigest()


def c_string(value: str) -> str:
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def flags_for(entry: dict, force_type_specific: bool = False) -> int:
    result = 0
    for name, bit in FLAG_BITS.items():
        if entry.get(name) is True:
            result |= bit
    if force_type_specific:
        result |= FLAG_BITS["type_specific"]
    return result


def check_membership(schema: dict, key: str, contract_key: str, common_key: str) -> set[int]:
    contract = schema[contract_key]
    common = set(schema["common"][common_key])
    for identifier in common:
        if str(identifier) not in contract:
            # The schema dictionaries use hex string keys.
            if f"0x{identifier:04X}" not in contract:
                raise SchemaError(f"common {key} {identifier} missing from {contract_key}")
    for type_id, entry in schema["type_contract"].items():
        items = entry.get(f"extra_{key}", [])
        if len(items) != len(set(items)):
            raise SchemaError(f"type {type_id} has duplicate extra {key}")
        for identifier in items:
            if f"0x{identifier:04X}" not in contract:
                raise SchemaError(f"type {type_id} {key} {identifier} missing from {contract_key}")
    return common


def render(schema_path: Path = SCHEMA_PATH) -> str:
    schema, schema_hash = load_schema(schema_path)

    type_ids = {int(key): value for key, value in schema["type_ids"].items()}
    if type_ids != EXPECTED_TYPES:
        raise SchemaError(
            "type_ids must be exactly the 30 live component types (original 25 plus View3D type 26, Term type 27, ContextMenu type 28, MediaView type 29 and Popup type 30)"
        )
    reserved = {int(key): value for key, value in schema.get("reserved_type_ids", {}).items()}
    if reserved:
        raise SchemaError("reserved_type_ids must be empty after View3D type 26 activation")

    implemented = {int(value) for value in schema.get("implemented_types", [])}
    if not implemented <= set(type_ids):
        raise SchemaError("implemented_types must only contain current live types")

    kinds = schema["value_kinds"]
    event_classes = schema["event_class_indices"]
    property_contract = schema["property_contract"]
    event_contract = schema["event_contract"]
    action_contract = schema["action_contract"]
    query_contract = schema["query_contract"]

    if set(property_contract) != set(schema["properties"]):
        raise SchemaError("property_contract keys must match properties")
    if set(event_contract) != set(schema["events"]):
        raise SchemaError("event_contract keys must match events")
    if set(action_contract) != set(schema["actions"]):
        raise SchemaError("action_contract keys must match actions")
    if set(query_contract) != set(schema["queries"]):
        raise SchemaError("query_contract keys must match queries")

    common_props = check_membership(schema, "props", "property_contract", "props")
    common_events = check_membership(schema, "events", "event_contract", "events")
    common_actions = check_membership(schema, "actions", "action_contract", "actions")
    common_queries = check_membership(schema, "queries", "query_contract", "queries")

    lines: list[str] = [
        "// SPDX-FileCopyrightText: 2026 dingtongbin",
        "// SPDX-License-Identifier: Apache-2.0",
        "// GENERATED FILE - DO NOT EDIT.",
        "// Generated by tools/generate_component_registry.py from",
        "// schemas/component.schema.json.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace wenyi::component_registry {",
        "",
        f'inline constexpr char kSchemaSha256[] = "{schema_hash}";',
        "",
        "struct TypeDef {",
        "  uint32_t id;",
        "  uint32_t base_type;",
        "  uint32_t flags;",
        "  const char* name;",
        "};",
        "",
        "struct PropertyDef {",
        "  uint32_t id;",
        "  uint32_t value_kind;",
        "  uint32_t flags;",
        "  uint32_t transport;",
        "  uint8_t animatable;",
        "  uint8_t has_min;",
        "  uint8_t has_max;",
        "  uint8_t reserved;",
        "  const char* name;",
        "  int64_t default_i64;",
        "  double default_f64;",
        "  const char* default_str;",
        "  double min_f64;",
        "  double max_f64;",
        "};",
        "",
        "struct MemberDef {",
        "  uint32_t owner;",
        "  uint32_t id;",
        "  uint32_t flags;",
        "};",
        "",
        "struct EventDef {",
        "  uint32_t id;",
        "  uint32_t event_class;",
        "  uint32_t flags;",
        "  const char* name;",
        "};",
        "",
        "struct ActionDef {",
        "  uint32_t id;",
        "  uint32_t min_args;",
        "  uint32_t max_args;",
        "  uint32_t result_kind;",
        "  uint32_t flags;",
        "  const char* name;",
        "};",
        "",
        "struct QueryDef {",
        "  uint32_t id;",
        "  uint32_t result_kind;",
        "  uint32_t flags;",
        "  const char* name;",
        "};",
        "",
        "struct StyleDef {",
        "  uint32_t id;",
        "  uint32_t value_kind;",
        "  const char* name;",
        "};",
        "",
        "struct NameDef {",
        "  uint32_t id;",
        "  uint32_t flags;",
        "  const char* name;",
        "};",
        "",
        "struct FeatureDef {",
        "  uint32_t bit;",
        "  uint32_t supported;",
        "  const char* name;",
        "};",
        "",
        "struct DomainDef {",
        "  uint32_t id;",
        "  const char* name;",
        "};",
        "",
    ]

    lines.append(f"inline constexpr TypeDef kTypes[{len(type_ids)}] = {{")
    for type_id in sorted(type_ids):
        base_type = 0 if type_id == 1 else 1
        flags = FLAG_BITS["implemented"] if type_id in implemented else 0
        lines.append(
            f"    {{{type_id}u, {base_type}u, {flags}u, {c_string(type_ids[type_id])}}},"
        )
    lines.append("};")
    lines.append("")
    if reserved:
        lines.append(f"inline constexpr TypeDef kReservedTypes[{len(reserved)}] = {{")
        for type_id in sorted(reserved):
            lines.append(
                f"    {{{type_id}u, 0u, {FLAG_BITS['reserved']}u, {c_string(reserved[type_id])}}},"
            )
    else:
        # A zero-sized array is not standard C++; keep one inert sentinel entry
        # so the generated table remains portable and no reserved type exists.
        lines.append("inline constexpr TypeDef kReservedTypes[1] = {")
        lines.append('    {0u, 0u, 0u, ""},')
        lines.append("};")
    lines.append("")

    def scalar_default(entry: dict, kind: str) -> tuple[int, float, str]:
        default = entry.get("default", None)
        if kind == "bool":
            return (1 if default is True else 0, 0.0, '""')
        if kind in ("i64", "u64", "handle", "duration_ms", "index"):
            value = int(default) if isinstance(default, (int, float)) else 0
            return (value, 0.0, '""')
        if kind == "f64":
            value = float(default) if isinstance(default, (int, float)) else 0.0
            return (0, value, '""')
        if kind == "str":
            return (0, 0.0, c_string(default if isinstance(default, str) else ""))
        return (0, 0.0, '""')

    def numeric_range(entry: dict) -> tuple[int, int, float, float]:
        minimum = entry.get("min", None)
        maximum = entry.get("max", None)
        has_min = 1 if isinstance(minimum, (int, float)) else 0
        has_max = 1 if isinstance(maximum, (int, float)) else 0
        return (
            has_min,
            has_max,
            float(minimum) if has_min else 0.0,
            float(maximum) if has_max else 0.0,
        )

    lines.append(f"inline constexpr PropertyDef kProperties[{len(property_contract)}] = {{")
    for key in sorted(property_contract, key=lambda item: int(item, 16)):
        entry = property_contract[key]
        kind_name = entry["value_kind"]
        if kind_name not in kinds:
            raise SchemaError(f"property {key} has unknown value kind {kind_name}")
        kind = kinds[kind_name]
        default_i64, default_f64, default_str = scalar_default(entry, kind_name)
        has_min, has_max, min_f64, max_f64 = numeric_range(entry)
        lines.append(
            "    {"
            f"{int(key, 16)}u, {kind}u, {flags_for(entry)}u, "
            f"{TRANSPORT.get(entry.get('transport', 'normal'), 0)}u, "
            f"{1 if entry.get('animatable') else 0}u, {has_min}u, {has_max}u, 0u, "
            f"{c_string(entry['name'])}, {default_i64}, {default_f64!r}, {default_str}, "
            f"{min_f64!r}, {max_f64!r}}},"
        )
    lines.append("};")
    lines.append("")

    def member_rows(key: str) -> list[tuple[int, int, int]]:
        contract = {
            "props": property_contract,
            "events": event_contract,
            "actions": action_contract,
            "queries": query_contract,
        }[key]
        rows: list[tuple[int, int, int]] = []
        common = {
            "props": common_props, "events": common_events,
            "actions": common_actions, "queries": common_queries,
        }[key]
        for type_id in sorted(type_ids):
            extras = set(schema["type_contract"].get(str(type_id), {}).get(f"extra_{key}", []))
            for identifier in sorted(common | extras):
                entry = contract.get(f"0x{identifier:04X}")
                if entry is None:
                    raise SchemaError(f"{key} {identifier} missing")
                rows.append((type_id, identifier, flags_for(entry, identifier not in common)))
        return rows

    for key, array_name in (("props", "kTypeProps"), ("events", "kTypeEvents"),
                            ("actions", "kTypeActions"), ("queries", "kTypeQueries")):
        rows = member_rows(key)
        lines.append(f"inline constexpr MemberDef {array_name}[{len(rows)}] = {{")
        for owner, identifier, flags in rows:
            lines.append(f"    {{{owner}u, {identifier}u, {flags}u}},")
        lines.append("};")
        lines.append("")

    lines.append(f"inline constexpr EventDef kEvents[{len(event_contract)}] = {{")
    for key in sorted(event_contract, key=lambda item: int(item, 16)):
        entry = event_contract[key]
        class_name = entry["event_class"]
        if class_name not in event_classes:
            raise SchemaError(f"event {key} has unknown class {class_name}")
        lines.append(
            f"    {{{int(key, 16)}u, {event_classes[class_name]}u, "
            f"{flags_for(entry)}u, {c_string(entry['name'])}}},"
        )
    lines.append("};")
    lines.append("")

    lines.append(f"inline constexpr ActionDef kActions[{len(action_contract)}] = {{")
    for key in sorted(action_contract, key=lambda item: int(item, 16)):
        entry = action_contract[key]
        result_kind = kinds.get(entry.get("result_kind", "none"), kinds["unknown"])
        lines.append(
            "    {"
            f"{int(key, 16)}u, {int(entry.get('min_args', 0))}u, "
            f"{int(entry.get('max_args', 0))}u, {result_kind}u, "
            f"{flags_for(entry)}u, {c_string(entry['name'])}}},"
        )
    lines.append("};")
    lines.append("")

    lines.append(f"inline constexpr QueryDef kQueries[{len(query_contract)}] = {{")
    for key in sorted(query_contract, key=lambda item: int(item, 16)):
        entry = query_contract[key]
        result_kind = kinds.get(entry.get("result_kind", "none"), kinds["unknown"])
        query_flags = flags_for(entry)
        if entry.get("multi") is True:
            query_flags |= FLAG_BITS["type_specific"]
        lines.append(
            f"    {{{int(key, 16)}u, {result_kind}u, {query_flags}u, {c_string(entry['name'])}}},"
        )
    lines.append("};")
    lines.append("")

    style_kinds = schema["style_property_value_kinds"]
    style_props = schema["style_properties"]
    lines.append(f"inline constexpr StyleDef kStyleProperties[{len(style_props)}] = {{")
    for key in sorted(style_props, key=lambda item: int(item)):
        kind_name = style_kinds[key]
        lines.append(
            f"    {{{int(key)}u, {kinds[kind_name]}u, {c_string(style_props[key])}}},"
        )
    lines.append("};")
    lines.append("")

    style_states = schema["style_states"]
    lines.append(f"inline constexpr NameDef kStyleStates[{len(style_states)}] = {{")
    for key in sorted(style_states, key=lambda item: int(item)):
        lines.append(f"    {{{int(key)}u, 0u, {c_string(style_states[key])}}},")
    lines.append("};")
    lines.append("")

    roles = schema["a11y_roles"]
    lines.append(f"inline constexpr NameDef kA11yRoles[{len(roles)}] = {{")
    for key in sorted(roles, key=lambda item: int(item)):
        lines.append(f"    {{{int(key)}u, 0u, {c_string(roles[key])}}},")
    lines.append("};")
    lines.append("")

    features = schema["features"]
    lines.append(f"inline constexpr FeatureDef kFeatures[{len(features)}] = {{")
    for entry in features:
        lines.append(
            f"    {{{int(entry['bit'])}u, {1 if entry.get('supported') else 0}u, "
            f"{c_string(entry['name'])}}},"
        )
    lines.append("};")
    lines.append("")

    animation = schema["animation_capabilities"]
    current_animation = set(schema["animation_capabilities_current"])
    lines.append(f"inline constexpr NameDef kAnimationCapabilities[{len(animation)}] = {{")
    for key in sorted(animation, key=lambda item: int(item)):
        flags = 0 if int(key) in current_animation else FLAG_BITS["reserved"]
        lines.append(f"    {{{int(key)}u, {flags}u, {c_string(animation[key])}}},")
    lines.append("};")
    lines.append("")

    resources = schema["3d_resources"]
    implemented_resources = {
        int(item) for item in schema.get("3d_resources_implemented", [])
    }
    lines.append(f"inline constexpr NameDef kResources3D[{len(resources)}] = {{")
    for key in sorted(resources, key=lambda item: int(item)):
        resource_flags = 0 if int(key) in implemented_resources else FLAG_BITS["reserved"]
        lines.append(f"    {{{int(key)}u, {resource_flags}u, {c_string(resources[key])}}},")
    lines.append("};")
    lines.append("")

    domains = schema["domains"]
    lines.append(f"inline constexpr DomainDef kDomains[{len(domains)}] = {{")
    for key in sorted(domains, key=lambda item: int(item)):
        lines.append(f"    {{{int(key)}u, {c_string(domains[key])}}},")
    lines.append("};")
    lines.append("")
    lines.append("}  // namespace wenyi::component_registry")
    lines.append("")
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--schema", default=str(SCHEMA_PATH))
    parser.add_argument("--output", default=str(OUTPUT_PATH))
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()

    try:
        text = render(Path(args.schema))
    except (SchemaError, KeyError, ValueError) as error:
        print(f"component registry generation failed: {error}", file=sys.stderr)
        return 1

    output = Path(args.output)
    if args.check:
        if not output.is_file():
            print(f"generated registry missing: {output}", file=sys.stderr)
            return 1
        current = output.read_text(encoding="utf-8").replace("\r\n", "\n")
        if current != text:
            print("generated component registry is stale; run tools/generate_component_registry.py",
                  file=sys.stderr)
            return 1
        print("component registry is generated from the schema")
        return 0

    output.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
