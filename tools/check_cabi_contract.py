#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""CABI-004 static contract gate for the component C ABI.

This checker is executable evidence, not a prose checklist. It parses the
public headers, the canonical component schema, the API lock and the acceptance
registry and fails on a component theme/token ABI, an IR/VDOM/JSON/XML/YAML/QML/
template/TypeScript/Vue/Qt-signal public surface, a term or future wy3d_ symbol,
a type set other than the current live types, a live View3D type, missing schema metadata, invalid
style IDs or a stale generated registry.

Negative fixtures are planted under tests/cabi/fixtures and must fail the same
scanner; a positive fixture containing the allowed wy_slot and OS
wy_system_theme names must pass.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADERS = [
    ROOT / "include" / "wenyi" / "wenyi.h",
    ROOT / "include" / "wenyi" / "wenyi_3d.h",
    ROOT / "include" / "wenyi" / "wenyi_media_core.h",
    ROOT / "include" / "wenyi" / "wenyi_components.h",
    ROOT / "include" / "wenyi" / "wenyi_diagnostics.h",
    ROOT / "include" / "wenyi" / "wenyi_backend.h",
    ROOT / "include" / "wenyi" / "wenyi_platform.h",
]
SCHEMA_PATH = ROOT / "schemas" / "component.schema.json"
LOCK_PATH = ROOT / "abi" / "wenyi.api.lock.json"
ACCEPTANCE_PATH = ROOT / "acceptance" / "enterprise.json"
CMAKE_PATH = ROOT / "CMakeLists.txt"
FIXTURES = ROOT / "tests" / "cabi" / "fixtures"

EXPECTED_TYPES = {
    1: "Component", 2: "Button", 3: "IconButton", 4: "Checkbox", 5: "Radio",
    6: "Toggle", 7: "Range", 8: "Input", 9: "TextArea", 10: "ScrollArea",
    11: "Scrollbar", 12: "List", 13: "Text", 14: "ProgressBar", 15: "Spinner",
    16: "Badge", 17: "Divider", 18: "Spacer", 19: "Tooltip", 20: "Modal",
    21: "Notification", 22: "FocusScope", 23: "Row", 24: "Column", 25: "Container",
    26: "View3D", 27: "Term", 28: "ContextMenu", 29: "MediaView", 30: "Popup",
}

# These are OS color-scheme/contrast/motion snapshots, not a component theme.
THEME_ALLOWLIST = {
    "wy_system_theme",
    "wy_context_get_system_theme",
    "wy_system_theme_init",
    "WY_EVENT_THEME_CHANGED",
    "WY_WINDOW_EVENT_THEME_CHANGED",
    "WY_SERVICE_CAP_SYSTEM_THEME",
    "WY_PLATFORM_CAPABILITY_SYSTEM_THEME",
    "WY_PLATFORM_EVENT_SYSTEM_THEME_CHANGED",
    "wy_platform_get_system_theme_fn",
}
OS_THEME_PREFIX = "WY_SYSTEM_THEME_"

FORBIDDEN_THEME = re.compile(
    r"(?<![A-Za-z0-9_])("
    r"wy_theme[A-Za-z0-9_]*|wy_component_(?:set|get)_theme[A-Za-z0-9_]*|"
    r"WY_TYPE_THEME|WY_PROP_THEME|WY_EVENT_CLASS_THEME|WY_DOMAIN_THEME|"
    r"theme_token[A-Za-z0-9_]*|theme_registry|global_theme|design_system_theme"
    r")"
)

FORBIDDEN_SURFACE = re.compile(
    r"(?<![A-Za-z0-9_])("
    r"wy_(?:ir|vdom|json|xml|yaml|qml|template|typescript|vue|signal|signal_slot|"
    r"qt_signal|qt_slot)[A-Za-z0-9_]*|"
    r"QObject|qt_signal[A-Za-z0-9_]*|qt_slot[A-Za-z0-9_]*|signal_slot[A-Za-z0-9_]*|"
    r"template_dsl[A-Za-z0-9_]*|vdom[A-Za-z0-9_]*|qml[A-Za-z0-9_]*"
    r")",
    re.IGNORECASE,
)

FORBIDDEN_TERM = re.compile(r"(?<![A-Za-z0-9_])(wy_term[A-Za-z0-9_]*|wenyi_term[A-Za-z0-9_]*)")
FORBIDDEN_WY3D = re.compile(r"(?<![A-Za-z0-9_])(wy3d_[A-Za-z0-9_]*)")
FORBIDDEN_LEGACY_3D = re.compile(
    r"(?<![A-Za-z0-9_])wy_(?:view3d|mesh|material|instance|camera)_"
    r"(?:create|release|destroy|init|desc_init|set_|add_|clear_)[A-Za-z0-9_]*")

IDENTIFIER = re.compile(r"\b(?:wy|WY)_[A-Za-z0-9_]+\b")


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def load_json(path: Path, errors: list[str]) -> dict:
    if not path.is_file():
        errors.append(f"missing required file: {path.relative_to(ROOT)}")
        return {}
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        errors.append(f"invalid JSON in {path.relative_to(ROOT)}: {error}")
        return {}


def scan_text(text: str, errors: list[str], label: str, allow_wy3d: bool = False) -> None:
    """Scan identifiers only; prose/comments and OS-theme allowlist are safe."""
    for match in FORBIDDEN_THEME.finditer(text):
        value = match.group(0)
        if value in THEME_ALLOWLIST or value.startswith(OS_THEME_PREFIX):
            continue
        errors.append(f"{label}: forbidden component-theme identifier {value}")
    for match in FORBIDDEN_SURFACE.finditer(text):
        errors.append(f"{label}: forbidden IR/QML/TS/Qt-signal surface {match.group(0)}")
    for match in FORBIDDEN_TERM.finditer(text):
        errors.append(f"{label}: forbidden term symbol {match.group(0)}")
    for match in FORBIDDEN_LEGACY_3D.finditer(text):
        errors.append(f"{label}: forbidden legacy 3D symbol {match.group(0)}")
    if not allow_wy3d:
        for match in FORBIDDEN_WY3D.finditer(text):
            errors.append(f"{label}: forbidden wy3d_ symbol outside the 3D tier {match.group(0)}")


def parse_functions(text: str) -> list[str]:
    text = strip_comments(text)
    names: list[str] = []
    for match in re.finditer(r"\bWY_API\s+(.*?);", text, flags=re.DOTALL):
        declaration = re.sub(r"\s+", " ", match.group(1))
        name = re.search(r"\b((?:wy|wy3d)_[A-Za-z0-9_]+)\s*\(", declaration)
        if name:
            names.append(name.group(1))
    return sorted(names)


def check_schema(schema: dict, errors: list[str]) -> None:
    type_ids = {int(key): value for key, value in schema.get("type_ids", {}).items()}
    if type_ids != EXPECTED_TYPES:
        errors.append("schema type_ids must match the current live component types")
    reserved = {int(key): value for key, value in schema.get("reserved_type_ids", {}).items()}
    if reserved:
        errors.append("schema reserved_type_ids must be empty after View3D activation")
    if 26 not in type_ids or "26" not in schema.get("type_contract", {}):
        errors.append("View3D type 26 must be a live generated component type")
    future = schema.get("future_3d", {})
    if future.get("status") != "activated_view3d_tier_software_partial":
        errors.append("future_3d must record the activated software/headless partial tier")
    if future.get("header_installed") is not True:
        errors.append("wenyi_3d.h must be installed as a separate tier")
    if future.get("symbol_prefix") != "wy3d_":
        errors.append("3D tier namespace must be wy3d_")

    ranges = schema.get("ranges", {})
    for key, name, expected in (
            ("property", "property", "0x0D00..0x0DFF"),
            ("event_id", "event", "0x0700..0x07FF"),
            ("action", "action", "0x0400..0x04FF"),
            ("query", "query", "0x0800..0x08FF")):
        if ranges.get(key, {}).get("term") != expected:
            errors.append(f"ranges.{name}.term must be {expected}")
    for key, name in (("property", "property"), ("event_id", "event"),
                      ("action", "action"), ("query", "query")):
        start_end = ranges.get(key, {}).get("3d", "")
        if not re.fullmatch(r"0x[0-9A-Fa-f]{4}\.\.0x[0-9A-Fa-f]{4}", start_end):
            errors.append(f"ranges.{name}.3d must be a reserved hex range")

    value_kinds = schema.get("value_kinds", {})
    for kind in ("none", "i64", "u64", "f64", "bool", "str", "color", "rect",
                 "insets", "size", "corners", "handle", "pointer", "duration_ms",
                 "index", "unknown", "opaque"):
        if kind not in value_kinds:
            errors.append(f"value_kinds is missing {kind}")

    classes = schema.get("event_class_indices", {})
    if (len(classes) < 20 or classes.get("3D") != 16 or classes.get("CUSTOM") != 17 or
            classes.get("TERM") != 18 or classes.get("MEDIA") != 19):
        errors.append("event_class_indices must define the 20 current class indices")

    properties = set(schema.get("properties", {}))
    property_contract = set(schema.get("property_contract", {}))
    if properties != property_contract:
        errors.append("property_contract must cover every property ID")
    events = set(schema.get("events", {}))
    event_contract = set(schema.get("event_contract", {}))
    if events != event_contract:
        errors.append("event_contract must cover every event ID")
    actions = set(schema.get("actions", {}))
    action_contract = set(schema.get("action_contract", {}))
    if actions != action_contract:
        errors.append("action_contract must cover every action ID")
    queries = set(schema.get("queries", {}))
    query_contract = set(schema.get("query_contract", {}))
    if queries != query_contract:
        errors.append("query_contract must cover every query ID")

    for key, entry in schema.get("property_contract", {}).items():
        if entry.get("name") != schema.get("properties", {}).get(key):
            errors.append(f"property {key} name disagrees with the catalog")
        kind = entry.get("value_kind")
        if kind not in value_kinds:
            errors.append(f"property {key} has invalid value_kind {kind}")
        if "default" not in entry and "read_only" not in entry and not entry.get("pending"):
            errors.append(f"property {key} lacks a default/read-only/pending decision")
        if entry.get("read_only") and entry.get("transport") not in (None, "dedicated", "style_slot"):
            errors.append(f"property {key} has an invalid transport")
    for key, entry in schema.get("event_contract", {}).items():
        if entry.get("name") != schema.get("events", {}).get(key):
            errors.append(f"event {key} name disagrees with the catalog")
        if entry.get("event_class") not in classes:
            errors.append(f"event {key} has an unknown event class")
    for key, entry in schema.get("action_contract", {}).items():
        if entry.get("name") != schema.get("actions", {}).get(key):
            errors.append(f"action {key} name disagrees with the catalog")
        if entry.get("min_args", 0) > entry.get("max_args", 0):
            errors.append(f"action {key} has an invalid argument range")
    for key, entry in schema.get("query_contract", {}).items():
        if entry.get("name") != schema.get("queries", {}).get(key):
            errors.append(f"query {key} name disagrees with the catalog")

    style_properties = {int(key) for key in schema.get("style_properties", {})}
    if style_properties != set(range(1, 11)):
        errors.append("style property IDs must be exactly 1..10")
    style_states = {int(key) for key in schema.get("style_states", {})}
    if style_states != set(range(1, 8)):
        errors.append("style state IDs must be exactly 1..7")

    common = schema.get("common", {})
    for key, contract_key in (("props", "property_contract"), ("events", "event_contract"),
                              ("actions", "action_contract"), ("queries", "query_contract")):
        for identifier in common.get(key, []):
            if f"0x{identifier:04X}" not in schema.get(contract_key, {}):
                errors.append(f"common {key} {identifier} is missing from {contract_key}")
    for type_id, entry in schema.get("type_contract", {}).items():
        if int(type_id) not in EXPECTED_TYPES:
            errors.append(f"type_contract contains non-current type {type_id}")
            continue
        for key, contract_key in (("props", "property_contract"), ("events", "event_contract"),
                                  ("actions", "action_contract"), ("queries", "query_contract")):
            items = entry.get(f"extra_{key}", [])
            if len(items) != len(set(items)):
                errors.append(f"type {type_id} has duplicate extra {key}")
            for identifier in items:
                if f"0x{identifier:04X}" not in schema.get(contract_key, {}):
                    errors.append(f"type {type_id} {key} {identifier} is missing from {contract_key}")

    generated = schema.get("implementation_status", "")
    if "slice2" not in generated or "partial" not in generated:
        errors.append("implementation_status must record the honest implemented-partial state")
    implemented = set(schema.get("implemented_types", []))
    if implemented != set(EXPECTED_TYPES):
        errors.append("implemented_types must list exactly the current live runtimes")
    features = {entry.get("name"): entry for entry in schema.get("features", [])}
    if features.get("2d_animation", {}).get("supported") is not True:
        errors.append("2d_animation must be marked supported after the animation core lands")
    if features.get("3d", {}).get("supported") is not True:
        errors.append("3d must be marked supported after View3D type 26 activation")


def check_headers(errors: list[str]) -> None:
    app_header = ROOT / "include" / "wenyi" / "wenyi.h"
    tier_3d_header = ROOT / "include" / "wenyi" / "wenyi_3d.h"
    media_header = ROOT / "include" / "wenyi" / "wenyi_media_core.h"
    components_header = ROOT / "include" / "wenyi" / "wenyi_components.h"
    if not app_header.is_file() or not components_header.is_file() or not tier_3d_header.is_file():
        errors.append("public component or 3D headers are missing")
        return
    if not media_header.is_file():
        errors.append("optional external media-core plugin header is missing")
    else:
        media_text = strip_comments(media_header.read_text(encoding="utf-8"))
        if "WY_MEDIA_CORE_ABI_VERSION 1u" not in media_text:
            errors.append("wenyi_media_core.h must define WY_MEDIA_CORE_ABI_VERSION 1u")
        if "wy_media_core_get_api" not in media_text:
            errors.append("wenyi_media_core.h must declare wy_media_core_get_api")
        for forbidden in ("avcodec_", "avformat_", "ffmpeg", "SDL_", "VkDevice",
                          "ID3D12Device", "MTLDevice"):
            if forbidden in media_text:
                errors.append(f"wenyi_media_core.h leaks forbidden codec/device type {forbidden}")
    installed = {path.name for path in HEADERS}
    if "wenyi_3d.h" not in installed:
        errors.append("wenyi_3d.h must be installed as the separate 3D tier")
    if "term.h" in installed:
        errors.append("term must not be installed in the app C ABI")

    for header in HEADERS:
        if not header.is_file():
            errors.append(f"missing public header {header.relative_to(ROOT)}")
            continue
        text = strip_comments(header.read_text(encoding="utf-8"))
        allow_wy3d = header.name == "wenyi_3d.h"
        scan_text(text, errors, f"header {header.name}", allow_wy3d=allow_wy3d)
        for identifier in IDENTIFIER.findall(text):
            if identifier in THEME_ALLOWLIST or identifier.startswith(OS_THEME_PREFIX):
                continue
            if "theme" in identifier.lower():
                errors.append(f"header {header.name}: unallowlisted theme identifier {identifier}")
            if identifier.lower().startswith("wy_term") or identifier.lower().startswith(
                    "wenyi_term"):
                errors.append(f"header {header.name}: unallowlisted term identifier {identifier}")
            if "wy3d_" in identifier.lower() and not allow_wy3d:
                errors.append(f"header {header.name}: unallowlisted 3D identifier {identifier}")

    app_text = app_header.read_text(encoding="utf-8")
    if "WY_TYPE_VIEW3D" in app_text:
        errors.append("wenyi.h must not expose a live WY_TYPE_VIEW3D")
    if "WY_NODE_VIEW3D" not in app_text:
        errors.append("wenyi.h must retain the WY_NODE_VIEW3D hook")
    if "WY_RENDER_CAP_VIEW3D" not in app_text:
        errors.append("wenyi.h must retain the WY_RENDER_CAP_VIEW3D hook")
    if "wy_component_set_theme" in app_text or "wy_component_get_theme" in app_text:
        errors.append("component theme functions must not exist")

    tier_3d_text = tier_3d_header.read_text(encoding="utf-8")
    tier_3d_functions = parse_functions(tier_3d_text)
    if not tier_3d_functions:
        errors.append("wenyi_3d.h must export wy3d_ resource functions")
    if any(not name.startswith("wy3d_") for name in tier_3d_functions):
        errors.append("wenyi_3d.h functions must all use the wy3d_ namespace")
    if "wy_mesh" not in tier_3d_text and "wy_mesh" not in app_text:
        errors.append("3D tier must expose the public wy_mesh/wy_material/wy_instance handles")

    components_text = components_header.read_text(encoding="utf-8")
    for required in ("wy_component_create", "wy_component_set", "wy_component_get",
                     "wy_component_subscribe", "wy_component_unsubscribe",
                     "wy_component_invoke", "wy_component_query",
                     "wy_abi_query", "wy_registry_count"):
        if required not in components_text:
            errors.append(f"component header is missing {required}")
    if "WY_TYPE_VIEW3D = 26" not in components_text:
        errors.append("component header must expose live WY_TYPE_VIEW3D = 26")
    if "wy_component_set_theme" in components_text:
        errors.append("component theme setter must not exist")


def check_lock(lock: dict, errors: list[str]) -> None:
    c_api = lock.get("c_api", {})
    app = c_api.get("app", [])
    app_core = c_api.get("app_core", [])
    components = c_api.get("components", [])
    diagnostics = c_api.get("diagnostics", [])
    tier_3d = c_api.get("3d", [])
    if len(app) != 201:
        errors.append(f"app ABI lock must remain exactly 201 exports, got {len(app)}")
    if not components:
        errors.append("components family is missing from the app lock")
    if sorted(set(app_core) | set(components)) != sorted(app):
        errors.append("app lock must equal the app_core + component families")
    if set(app) & set(diagnostics):
        errors.append("diagnostics symbols must not be part of the app 201")
    if set(app_core) & set(components):
        errors.append("app_core and component families must not overlap")
    all_symbols = "\n".join(app + diagnostics)
    scan_text(all_symbols, errors, "api lock")
    if "wy3d_" in all_symbols:
        errors.append("app/diagnostics lock must not contain wy3d_ symbols")
    if not tier_3d:
        errors.append("separate 3D lock tier is missing")
    if any("wy3d_" not in symbol for symbol in tier_3d):
        errors.append("3D lock tier must contain only wy3d_ symbols")
    if any(FORBIDDEN_LEGACY_3D.search(symbol) for symbol in app):
        errors.append("legacy 3D exports must remain outside the app 201")
    if len(components) != len(set(components)):
        errors.append("components lock contains duplicate declarations")
    header_functions = parse_functions((ROOT / "include" / "wenyi" / "wenyi_components.h")
                                      .read_text(encoding="utf-8"))
    core_functions = parse_functions((ROOT / "include" / "wenyi" / "wenyi.h")
                                     .read_text(encoding="utf-8"))
    diagnostic_functions = parse_functions((ROOT / "include" / "wenyi" / "wenyi_diagnostics.h")
                                           .read_text(encoding="utf-8"))
    tier_3d_functions = parse_functions((ROOT / "include" / "wenyi" / "wenyi_3d.h")
                                        .read_text(encoding="utf-8"))
    locked_functions = sorted(
        match.group(1) for symbol in components
        if (match := re.search(r"\b(wy_[A-Za-z0-9_]+)\s*\(", symbol))
    )
    locked_core = sorted(
        match.group(1) for symbol in app_core
        if (match := re.search(r"\b(wy_[A-Za-z0-9_]+)\s*\(", symbol))
    )
    locked_diagnostics = sorted(
        match.group(1) for symbol in diagnostics
        if (match := re.search(r"\b(wy_[A-Za-z0-9_]+)\s*\(", symbol))
    )
    locked_3d = sorted(
        match.group(1) for symbol in tier_3d
        if (match := re.search(r"\b(wy3d_[A-Za-z0-9_]+)\s*\(", symbol))
    )
    if header_functions != locked_functions:
        errors.append("components header and lock function sets do not match")
    if core_functions != locked_core:
        errors.append("app core header and lock function sets do not match")
    if diagnostic_functions != locked_diagnostics:
        errors.append("diagnostics header and lock function sets do not match")
    if tier_3d_functions != locked_3d:
        errors.append("3D header and lock function sets do not match")
    headers = lock.get("headers", {})
    if "include/wenyi/wenyi_3d.h" not in headers:
        errors.append("3D lock must include include/wenyi/wenyi_3d.h")
    if "include/wenyi/wenyi_media_core.h" not in headers:
        errors.append("media-core plugin lock must include include/wenyi/wenyi_media_core.h")
    tier_media = c_api.get("media_core", [])
    if len(tier_media) != 1 or "wy_media_core_get_api" not in tier_media[0]:
        errors.append("media_core plugin tier must contain the single wy_media_core_get_api entry point")
    if set(tier_media) & (set(app) | set(diagnostics) | set(tier_3d)):
        errors.append("media_core plugin tier must not leak into the app/3D/diagnostics locks")


def check_acceptance(acceptance: dict, errors: list[str]) -> None:
    requirements = {entry.get("id"): entry for entry in acceptance.get("requirements", [])}
    for identifier in ("CABI-001", "CABI-002", "CABI-003", "CABI-004"):
        if identifier not in requirements:
            errors.append(f"acceptance registry is missing {identifier}")
    cabi4 = requirements.get("CABI-004", {})
    if cabi4.get("test") not in (None, "wenyi_cabi_contract"):
        errors.append("CABI-004 must point at wenyi_cabi_contract or remain non-pass")
    if cabi4.get("status") == "pass" and not cabi4.get("test"):
        errors.append("CABI-004 cannot pass without an executable test")


def check_generated_registry(errors: list[str]) -> None:
    try:
        sys.path.insert(0, str(ROOT / "tools"))
        import generate_component_registry  # type: ignore
    except Exception as error:  # noqa: BLE001
        errors.append(f"cannot import component registry generator: {error}")
        return
    try:
        expected = generate_component_registry.render()
    except Exception as error:  # noqa: BLE001
        errors.append(f"component registry generation failed: {error}")
        return
    path = ROOT / "src" / "core" / "component_registry_data.h"
    if not path.is_file():
        errors.append("generated component registry is missing")
        return
    actual = path.read_text(encoding="utf-8").replace("\r\n", "\n")
    if actual != expected:
        errors.append("generated component registry is stale; rerun "
                      "tools/generate_component_registry.py")


def run_fixtures(errors: list[str]) -> None:
    if not FIXTURES.is_dir():
        errors.append("negative fixture directory is missing")
        return
    negatives = sorted(FIXTURES.glob("negative_*.h"))
    if len(negatives) < 4:
        errors.append("at least four negative contract fixtures are required")
    for fixture in negatives:
        local: list[str] = []
        scan_text(strip_comments(fixture.read_text(encoding="utf-8")), local, fixture.name)
        if not local:
            errors.append(f"negative fixture did not fail: {fixture.name}")
    positive = FIXTURES / "positive_allowed.h"
    if not positive.is_file():
        errors.append("positive allowlist fixture is missing")
    else:
        local = []
        scan_text(strip_comments(positive.read_text(encoding="utf-8")), local, positive.name)
        errors.extend(local)


def check_cmake(errors: list[str]) -> None:
    text = CMAKE_PATH.read_text(encoding="utf-8")
    if "include/wenyi/wenyi_components.h" not in text:
        errors.append("wenyi_components.h must be installed")
    if "include/wenyi/wenyi_diagnostics.h" not in text:
        errors.append("wenyi_diagnostics.h must be installed as a separate tier")
    if "include/wenyi/wenyi_3d.h" not in text:
        errors.append("wenyi_3d.h must be installed as the separate 3D tier")
    if "include/wenyi/wenyi_media_core.h" not in text:
        errors.append("wenyi_media_core.h must be installed as the optional plugin tier")
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped.startswith("include/wenyi/"):
            continue
        if "term.h" in stripped:
            errors.append("term header must not be installed in the app ABI")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true",
                        help="also require every planted negative fixture to fail")
    parser.parse_args()

    errors: list[str] = []
    schema = load_json(SCHEMA_PATH, errors)
    lock = load_json(LOCK_PATH, errors)
    acceptance = load_json(ACCEPTANCE_PATH, errors)
    if schema:
        check_schema(schema, errors)
    check_headers(errors)
    if lock:
        check_lock(lock, errors)
    if acceptance:
        check_acceptance(acceptance, errors)
    check_generated_registry(errors)
    check_cmake(errors)
    run_fixtures(errors)

    if errors:
        print("CABI contract check failed:")
        for error in errors:
            print(f"  {error}")
        return 1
    print("CABI contract static gate ok: one 201 app export line, separate 3D/diagnostics/media plugin tiers, "
          "no theme/IR/QML/TS/Qt-signal/term/legacy-3D surface, "
          f"{len(EXPECTED_TYPES)} live types including View3D 26, MediaView 29 and Popup 30, schema metadata complete")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
