#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Verify that examples/cpp_client_demo documents the whole public API surface.

The checker independently parses:
- every WY_API export in the four public C ABI headers;
- every public class/struct/enum in wenyi::client and wenyi::ui;
- every public method (including constructors, destructors and operators);
- every public namespace-scope free function outside namespace detail.

It also verifies category metadata, bilingual entry/category descriptions, category-only
navigation, live demo branches and duplicate catalog/branch identifiers.

A method may be documented on its owner page or inherited from a documented
base page. The inherited lookup is explicit: the checker walks the parsed base
classes and verifies the base page contains the method. Element methods are
therefore checked on the wenyi::ui::Element page for every Element-derived
component, never silently ignored.

Run from the repository root:

    python tools/check_demo_api_coverage.py
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / "examples" / "cpp_client_demo" / "api_catalog.hpp"
DEMO_MAIN = ROOT / "examples" / "cpp_client_demo" / "main.cpp"
ABI_HEADERS = (
    ROOT / "include" / "wenyi" / "wenyi.h",
    ROOT / "include" / "wenyi" / "wenyi_components.h",
    ROOT / "include" / "wenyi" / "wenyi_app.h",
    ROOT / "include" / "wenyi" / "wenyi_diagnostics.h",
)
CLIENT_HEADERS = tuple((ROOT / "clients" / "cpp" / "include" / "wenyi" / "client").glob("*.hpp"))
UI_HEADERS = tuple((ROOT / "clients" / "cpp" / "include" / "wenyi" / "ui").glob("*.hpp"))


def strip_comments_and_literals(text: str) -> str:
    """Remove comments and literal contents while preserving positions/newlines."""
    out: list[str] = []
    index = 0
    length = len(text)
    while index < length:
        if text.startswith("//", index):
            end = text.find("\n", index)
            if end < 0:
                break
            out.append(" " * (end - index))
            index = end
        elif text.startswith("/*", index):
            end = text.find("*/", index + 2)
            if end < 0:
                break
            chunk = text[index:end + 2]
            out.append("".join("\n" if ch == "\n" else " " for ch in chunk))
            index = end + 2
        elif text[index] in ('"', "'"):
            quote = text[index]
            end = index + 1
            while end < length:
                if text[end] == "\\":
                    end += 2
                    continue
                if text[end] == quote:
                    end += 1
                    break
                end += 1
            out.append(" " * (end - index))
            index = end
        else:
            out.append(text[index])
            index += 1
    return "".join(out)


def match_brace(text: str, open_index: int) -> int:
    depth = 0
    for index in range(open_index, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return index
    return len(text) - 1


def declaration_name(segment: str) -> str | None:
    """Extract a member/function name from one public declaration."""
    text = re.sub(r"^\s*template\s*<.*?>\s*", "", segment, flags=re.S).strip()
    if not text or text.startswith(("friend ", "using ", "typedef ", "static_assert")):
        return None
    operator = re.search(r"\boperator\s*([^\s(]*)\s*\(", text)
    if operator is not None:
        symbol = operator.group(1)
        if symbol and symbol[0].isalpha():
            return "operator " + symbol
        return "operator" + symbol
    destructor = re.search(r"~\s*([A-Za-z_]\w*)\s*\(", text)
    if destructor is not None:
        return "~" + destructor.group(1)
    position = text.find("(")
    if position < 0:
        return None
    identifiers = re.findall(r"[A-Za-z_]\w*", text[:position])
    if not identifiers:
        return None
    name = identifiers[-1]
    if name in {"if", "for", "while", "switch", "return", "sizeof", "alignof", "decltype"}:
        return None
    return name


def parse_classes(text: str) -> list[dict]:
    stripped = strip_comments_and_literals(text)
    classes: list[dict] = []
    for match in re.finditer(r"(?<!enum\s)\b(class|struct)\s+([A-Za-z_]\w*)", stripped):
        kind = match.group(1)
        name = match.group(2)
        position = match.end()
        while position < len(stripped):
            whitespace = re.match(r"\s+", stripped[position:])
            if whitespace is not None:
                position += whitespace.end()
                continue
            if stripped.startswith("final", position):
                position += len("final")
                continue
            break
        cursor = position
        while cursor < len(stripped) and stripped[cursor] not in "{;":
            cursor += 1
        if cursor >= len(stripped) or stripped[cursor] == ";":
            continue
        body_start = cursor
        body_end = match_brace(stripped, body_start)
        if any(entry["body_start"] <= match.start() <= entry["body_end"] for entry in classes):
            continue
        header = stripped[position:body_start]
        bases: list[str] = []
        if ":" in header:
            for base in re.finditer(
                r"(?:public|protected|private)?\s*([A-Za-z_][\w:]*)", header.split(":", 1)[1]
            ):
                candidate = base.group(1)
                if candidate not in {"public", "protected", "private"}:
                    bases.append(candidate)
        classes.append(
            {
                "kind": kind,
                "name": name,
                "body": stripped[body_start + 1:body_end],
                "bases": bases,
                "body_start": body_start,
                "body_end": body_end,
            }
        )
    return classes


def parse_methods(body: str, default_access: str) -> dict[str, str]:
    methods: dict[str, str] = {}
    index = 0
    length = len(body)
    access = default_access
    segment_start = 0
    paren_depth = 0
    while index < length:
        if body.startswith("public:", index):
            access = "public"
            index += len("public:")
            segment_start = index
            paren_depth = 0
            continue
        if body.startswith("private:", index):
            access = "private"
            index += len("private:")
            segment_start = index
            paren_depth = 0
            continue
        if body.startswith("protected:", index):
            access = "protected"
            index += len("protected:")
            segment_start = index
            paren_depth = 0
            continue
        ch = body[index]
        if ch == "(":
            paren_depth += 1
            index += 1
            continue
        if ch == ")":
            paren_depth = max(0, paren_depth - 1)
            index += 1
            continue
        if ch == "{":
            segment = body[segment_start:index].strip()
            # A brace inside a parameter list or after '=' is a default/aggregate
            # initializer, not the function body.
            if paren_depth > 0 or (segment and segment.rstrip().endswith("=")):
                index = match_brace(body, index) + 1
                continue
            if re.search(r"\b(class|struct|enum)\b", segment):
                index = match_brace(body, index) + 1
                segment_start = index
                continue
            if "(" in segment and "std::function<" not in segment:
                name = declaration_name(segment)
                if name is not None and access == "public":
                    methods.setdefault(name, segment)
            index = match_brace(body, index) + 1
            segment_start = index
            continue
        if ch == ";":
            segment = body[segment_start:index].strip()
            if "(" in segment and "std::function<" not in segment:
                name = declaration_name(segment)
                if name is not None and access == "public":
                    methods.setdefault(name, segment)
            segment_start = index + 1
            index += 1
            continue
        index += 1
    return methods


def parse_free_functions(text: str, namespace: str = "") -> list[list[str]]:
    stripped = strip_comments_and_literals(text)
    blanked = list(stripped)
    for entry in parse_classes(text):
        for index in range(entry["body_start"], entry["body_end"] + 1):
            if blanked[index] != "\n":
                blanked[index] = " "
    body = "".join(blanked)
    functions: list[list[str]] = []
    index = 0
    length = len(body)
    while index < length:
        if body.startswith("namespace", index) and (
            index == 0 or not (body[index - 1].isalnum() or body[index - 1] == "_")
        ):
            cursor = index + len("namespace")
            while cursor < length and body[cursor] in " \t\n":
                cursor += 1
            name_start = cursor
            while cursor < length and (body[cursor].isalnum() or body[cursor] in "_:"):
                cursor += 1
            name = body[name_start:cursor]
            while cursor < length and body[cursor] != "{":
                cursor += 1
            if cursor >= length:
                break
            end = match_brace(body, cursor)
            inner = namespace + (("::" if namespace else "") + name if name else "")
            functions.extend(parse_free_function_body(body[cursor + 1:end], inner))
            index = end + 1
            continue
        index += 1
    return functions


def parse_free_function_body(body: str, namespace: str) -> list[list[str]]:
    functions: list[list[str]] = []
    index = 0
    length = len(body)
    segment_start = 0
    paren_depth = 0
    while index < length:
        ch = body[index]
        if ch == "(":
            paren_depth += 1
            index += 1
            continue
        if ch == ")":
            paren_depth = max(0, paren_depth - 1)
            index += 1
            continue
        if ch == "{":
            segment = body[segment_start:index].strip()
            if paren_depth > 0 or (segment and segment.rstrip().endswith("=")):
                index = match_brace(body, index) + 1
                continue
            _record_free_function(segment, namespace, functions)
            index = match_brace(body, index) + 1
            segment_start = index
            continue
        if ch == ";":
            _record_free_function(body[segment_start:index].strip(), namespace, functions)
            segment_start = index + 1
            index += 1
            continue
        index += 1
    return functions


def _record_free_function(segment: str, namespace: str, functions: list[list[str]]) -> None:
    if "(" not in segment:
        return
    position = segment.find("(")
    before = segment[:position]
    # Out-of-class member definitions look like Type Class::method(...).
    if re.search(r"[A-Za-z_]\w*\s*::\s*[A-Za-z_]\w*\s*$", before):
        return
    name = declaration_name(segment)
    if name is None or namespace.endswith("detail") or namespace.endswith("<anonymous>"):
        return
    functions.append([namespace + "::" + name, segment])


def parse_public_surface() -> tuple[dict[str, dict], set[str], set[str]]:
    """Return (classes, enums, free functions)."""
    classes: dict[str, dict] = {}
    enums: set[str] = set()
    functions: set[str] = set()
    for namespace, headers in (("wenyi::client", CLIENT_HEADERS), ("wenyi::ui", UI_HEADERS)):
        for path in headers:
            if path.name == "visual.hpp":
                continue
            text = path.read_text(encoding="utf-8")
            for entry in parse_classes(text):
                full = namespace + "::" + entry["name"]
                methods = parse_methods(
                    entry["body"], "public" if entry["kind"] == "struct" else "private"
                )
                if full in classes:
                    classes[full]["methods"].update(methods)
                    classes[full]["bases"].extend(
                        base for base in entry["bases"] if base not in classes[full]["bases"]
                    )
                else:
                    classes[full] = {
                        "name": entry["name"],
                        "kind": entry["kind"],
                        "methods": methods,
                        "bases": list(entry["bases"]),
                    }
            for match in re.finditer(r"^enum\s+class\s+([A-Za-z_]\w*)", text, re.M):
                enums.add(namespace + "::" + match.group(1))
            for full, _segment in parse_free_functions(text):
                functions.add(full)
    return classes, enums, functions


def _array_section(marker: str) -> str:
    text = CATALOG.read_text(encoding="utf-8")
    start = text.find(marker)
    if start < 0:
        return ""
    start = text.find("{", start)
    end = text.find("\n};", start)
    return text[start:end] if end >= 0 else text[start:]


def parse_catalog_blocks() -> list[dict]:
    section = _array_section("inline constexpr ApiEntry kApiEntries[]")
    blocks: list[str] = []
    current: list[str] | None = None
    for line in section.splitlines():
        if current is None and re.match(r'^\s*\{"', line):
            current = [line]
        elif current is not None:
            current.append(line)
        if current is not None and line.rstrip().endswith("},"):
            blocks.append("\n".join(current))
            current = None

    entries: list[dict] = []
    for block in blocks:
        initializer = block[block.find("{") + 1:block.rfind("}")]
        arguments = _split_initializer_arguments(initializer)
        if len(arguments) < 7:
            continue
        entry_id = _decode_cpp_string(arguments[0])
        if not entry_id:
            continue
        entries.append(
            {
                "id": entry_id,
                "category": _decode_cpp_string(arguments[1]),
                "display": _decode_cpp_string(arguments[2]),
                "summary_en": _decode_cpp_string(arguments[3]),
                "summary_zh": _decode_cpp_string(arguments[4]),
                "api": _decode_cpp_string(arguments[5]),
                "demo": arguments[6].strip() == "true",
            }
        )
    return entries


def parse_catalog_categories() -> list[dict]:
    section = _array_section("inline constexpr ApiCategory kApiCategories[]")
    categories: list[dict] = []
    for block in re.findall(r"\{([^{}]*)\}", section):
        arguments = _split_initializer_arguments(block)
        if len(arguments) < 5:
            continue
        name = _decode_cpp_string(arguments[0])
        if not name:
            continue
        categories.append(
            {
                "name": name,
                "title_en": _decode_cpp_string(arguments[1]),
                "title_zh": _decode_cpp_string(arguments[2]),
                "summary_en": _decode_cpp_string(arguments[3]),
                "summary_zh": _decode_cpp_string(arguments[4]),
            }
        )
    return categories


def _split_initializer_arguments(initializer: str) -> list[str]:
    arguments: list[str] = []
    buffer: list[str] = []
    in_string = False
    escaped = False
    for ch in initializer:
        if in_string:
            buffer.append(ch)
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                in_string = False
            continue
        if ch == '"':
            in_string = True
            buffer.append(ch)
        elif ch == ",":
            arguments.append("".join(buffer).strip())
            buffer = []
        else:
            buffer.append(ch)
    if buffer:
        arguments.append("".join(buffer).strip())
    return arguments


def _decode_cpp_string(argument: str) -> str:
    literals = re.findall(r'"((?:\\.|[^"\\])*)"', argument)
    text = "".join(literals)

    def unescape(match: re.Match[str]) -> str:
        return {
            "n": "\n",
            "r": "\r",
            "t": "\t",
            '"': '"',
            "\\": "\\",
        }.get(match.group(1), match.group(1))

    return re.sub(r"\\(.)", unescape, text)


def contains_method(api_text: str, method: str) -> bool:
    escaped = re.escape(method)
    if method.startswith("operator"):
        pattern = rf"(?<![A-Za-z0-9_]){escaped}(?![A-Za-z0-9_=!<>+\-*/%&|^~])"
    else:
        pattern = rf"(?<![A-Za-z0-9_]){escaped}(?![A-Za-z0-9_])"
    return re.search(pattern, api_text) is not None


def resolve_bases(classes: dict[str, dict]) -> dict[str, list[str]]:
    resolved: dict[str, list[str]] = {}
    for full, info in classes.items():
        namespace = full.rsplit("::", 1)[0]
        bases: list[str] = []
        for base in info["bases"]:
            short = base.split("::")[-1]
            candidate = base if base in classes else namespace + "::" + short
            if candidate in classes and candidate != full:
                bases.append(candidate)
        resolved[full] = bases
    return resolved


def collect_ancestors(classes: dict[str, dict], bases: dict[str, list[str]]) -> dict[str, list[str]]:
    cache: dict[str, list[str]] = {}

    def visit(full: str, stack: set[str]) -> list[str]:
        if full in cache:
            return cache[full]
        if full in stack:
            return []
        result: list[str] = []
        for base in bases.get(full, []):
            result.append(base)
            for ancestor in visit(base, stack | {full}):
                if ancestor not in result:
                    result.append(ancestor)
        cache[full] = result
        return result

    for full in classes:
        visit(full, set())
    return cache


def is_inheritable(method: str, owner_name: str) -> bool:
    if method.startswith("~") or method == "operator=":
        return False
    return method != owner_name


def main() -> int:
    if not CATALOG.is_file() or not DEMO_MAIN.is_file():
        print("missing demo catalog or main.cpp")
        return 1

    abi = parse_abi_exports()
    classes, enums, free_functions = parse_public_surface()
    entries = parse_catalog_blocks()
    categories = parse_catalog_categories()
    entries_by_id = {entry["id"]: entry for entry in entries}
    catalog_ids = set(entries_by_id)
    demo_ids = {entry["id"] for entry in entries if entry["demo"]}
    demo_branches = parse_demo_branches()
    bases = resolve_bases(classes)
    ancestors = collect_ancestors(classes, bases)

    category_names = [category["name"] for category in categories]
    category_names_set = set(category_names)
    entry_categories = {entry["category"] for entry in entries}
    missing_category_metadata = sorted(entry_categories - category_names_set)
    unused_categories = sorted(category_names_set - entry_categories)
    navigation_rows = 1 + len([name for name in category_names if name != "Overview"])
    overview_entries = sum(1 for entry in entries if entry["category"] == "Overview")
    category_page_entries = len(entries) - overview_entries
    duplicate_categories = sorted(
        {name for name in category_names if category_names.count(name) > 1}
    )
    entry_bilingual_issues: list[tuple[str, str]] = []
    for entry in entries:
        for field in ("display", "summary_en", "summary_zh"):
            if not entry[field].strip():
                entry_bilingual_issues.append((entry["id"], field))
        if entry["summary_en"].startswith("Handles "):
            entry_bilingual_issues.append((entry["id"], "summary_en placeholder"))
        if entry["summary_zh"].startswith("处理"):
            entry_bilingual_issues.append((entry["id"], "summary_zh placeholder"))
    category_bilingual_issues: list[tuple[str, str]] = []
    for category in categories:
        for field in ("title_en", "title_zh", "summary_en", "summary_zh"):
            if not category[field].strip():
                category_bilingual_issues.append((category["name"], field))
    main_text = DEMO_MAIN.read_text(encoding="utf-8")
    demo_branch_matches = re.findall(r'id == "([^"]+)"', main_text)
    duplicate_demo_branches = sorted(
        {name for name in demo_branch_matches if demo_branch_matches.count(name) > 1}
    )
    sidebar_body = _between(main_text, "void BuildSidebar()", "void BuildDetail()")
    overview_body = _between(main_text, "void ShowOverview()", "void ShowCategory(")
    category_body = _between(main_text, "void ShowCategory(", "void BuildEntrySection(")
    navigation_problems: list[str] = []
    if "kApiCategories" not in sidebar_body or "kApiEntryCount" in sidebar_body:
        navigation_problems.append("sidebar must iterate categories only")
    if "kApiCategories" not in overview_body or "RequestCategory" not in overview_body:
        navigation_problems.append("overview must iterate categories and open them")
    if (
        "kApiEntryCount" not in category_body
        or "entry.category" not in category_body
        or "BuildEntrySection(entry);" not in category_body
    ):
        navigation_problems.append("category page must render every matching entry inline")
    navigation_markers = (
        "for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories)",
        "BuildEntrySection(entry);",
        "ShowCategory(name);",
        "name != entry.category",
    )
    missing_navigation = [marker for marker in navigation_markers if marker not in main_text]
    category_loop_count = main_text.count(
        "for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories)"
    )

    public_types = set(classes) | enums
    missing_abi = sorted(abi - catalog_ids)
    missing_types = sorted(public_types - catalog_ids)
    missing_free_functions = sorted(free_functions - catalog_ids)
    missing_demos = sorted(demo_ids - demo_branches)
    extra_demos = sorted(demo_branches - demo_ids)

    own_method_total = sum(len(info["methods"]) for info in classes.values())
    own_missing: list[tuple[str, str]] = []
    inherited_total = 0
    inherited_verified = 0
    inherited_missing: list[tuple[str, str, str]] = []

    for full, info in classes.items():
        owner_api = entries_by_id.get(full, {}).get("api", "")
        own_methods = set(info["methods"])
        for method in sorted(own_methods):
            if not contains_method(owner_api, method):
                own_missing.append((full, method))
        for ancestor in ancestors[full]:
            ancestor_api = entries_by_id.get(ancestor, {}).get("api", "")
            for method in sorted(classes[ancestor]["methods"]):
                if method in own_methods or not is_inheritable(method, classes[ancestor]["name"]):
                    continue
                inherited_total += 1
                if contains_method(owner_api, method) or contains_method(ancestor_api, method):
                    inherited_verified += 1
                else:
                    inherited_missing.append((full, method, ancestor))

    element_full = "wenyi::ui::Element"
    element_methods = classes.get(element_full, {}).get("methods", {})
    element_api = entries_by_id.get(element_full, {}).get("api", "")
    element_covered = sum(1 for method in element_methods if contains_method(element_api, method))
    duplicate_hint = len(entries) != len(catalog_ids)

    print(
        f"catalog: {len(entries)} entries, {len(catalog_ids)} unique ids, {len(demo_ids)} demoable"
    )
    print(
        f"navigation: {navigation_rows} rows "
        f"(1 overview + {navigation_rows - 1} categories), "
        f"{len(categories)} category records"
    )
    print(
        f"category rendering: {category_page_entries} entries in category pages + "
        f"{overview_entries} overview entry = {category_page_entries + overview_entries} total"
    )
    print(f"WY_API exports: {len(abi)} covered: {len(abi) - len(missing_abi)}")
    print(
        f"public C++ types: {len(public_types)} "
        f"({len(classes)} classes/structs, {len(enums)} enums) "
        f"covered: {len(public_types) - len(missing_types)}"
    )
    print(
        f"public C++ methods (owner/name): {own_method_total} "
        f"covered: {own_method_total - len(own_missing)}"
    )
    print(
        f"public C++ free functions: {len(free_functions)} "
        f"covered: {len(free_functions) - len(missing_free_functions)}"
    )
    print(f"Element page methods: {element_covered}/{len(element_methods)}")
    print(
        f"inherited method checks: {inherited_verified}/{inherited_total} "
        f"(base pages verified)"
    )
    print(f"live demo branches: {len(demo_branches)} for {len(demo_ids)} demoable entries")
    print(
        f"bilingual descriptions: {len(entries) - len(entry_bilingual_issues)}/{len(entries)} entries, "
        f"{len(categories) - len(category_bilingual_issues)}/{len(categories)} categories"
    )

    ok = True
    if missing_category_metadata:
        ok = False
        print("catalog categories missing from kApiCategories:")
        for name in missing_category_metadata:
            print(f"  {name}")
    if unused_categories:
        ok = False
        print("kApiCategories records without entry categories:")
        for name in unused_categories:
            print(f"  {name}")
    if duplicate_categories:
        ok = False
        print("duplicate kApiCategories records:")
        for name in duplicate_categories:
            print(f"  {name}")
    if entry_bilingual_issues:
        ok = False
        print("entries with missing or placeholder bilingual descriptions:")
        for entry_id, field in entry_bilingual_issues:
            print(f"  {entry_id}: {field}")
    if category_bilingual_issues:
        ok = False
        print("categories with missing bilingual metadata:")
        for name, field in category_bilingual_issues:
            print(f"  {name}: {field}")
    if duplicate_demo_branches:
        ok = False
        print("duplicate live demo branches:")
        for name in duplicate_demo_branches:
            print(f"  {name}")
    if category_loop_count < 2:
        ok = False
        print("sidebar/overview category loop is missing")
    if navigation_problems:
        ok = False
        for problem in navigation_problems:
            print(f"navigation: {problem}")
    if missing_navigation:
        ok = False
        print("category page builder markers missing:")
        for marker in missing_navigation:
            print(f"  {marker}")
    if missing_abi:
        ok = False
        print("missing C ABI entries:")
        for name in missing_abi:
            print(f"  {name}")
    if missing_types:
        ok = False
        print("missing C++ type entries:")
        for name in missing_types:
            print(f"  {name}")
    if missing_free_functions:
        ok = False
        print("missing C++ free function entries:")
        for name in missing_free_functions:
            print(f"  {name}")
    if own_missing:
        ok = False
        print("owner pages missing public methods:")
        for full, method in own_missing:
            print(f"  {full}::{method}")
    if inherited_missing:
        ok = False
        print("inherited methods missing from both owner and base pages:")
        for full, method, base in inherited_missing:
            print(f"  {full}::{method} (expected on {base})")
    if missing_demos:
        ok = False
        print("demoable entries without a live demo branch:")
        for name in missing_demos:
            print(f"  {name}")
    if extra_demos:
        ok = False
        print("live demo branches not marked demoable:")
        for name in extra_demos:
            print(f"  {name}")
    if duplicate_hint:
        ok = False
        print(f"catalog has duplicate or unparseable ids ({len(entries)} rows, {len(catalog_ids)} ids)")
    if not classes:
        ok = False
        print("no public C++ classes parsed")

    if ok:
        print("demo API coverage ok")
        return 0
    return 1


def parse_abi_exports() -> set[str]:
    names: set[str] = set()
    for path in ABI_HEADERS:
        pending: list[str] = []
        for raw_line in path.read_text(encoding="utf-8").splitlines():
            line = raw_line.strip()
            if not pending and not line.startswith("WY_API"):
                continue
            pending.append(line)
            if ";" not in line:
                continue
            declaration = " ".join(pending)
            pending.clear()
            match = re.search(r"\b(wy_[a-z0-9_]+)\s*\(", declaration)
            if match is not None:
                names.add(match.group(1))
    return names


def parse_demo_branches() -> set[str]:
    text = DEMO_MAIN.read_text(encoding="utf-8")
    return set(re.findall(r'id == "([^"]+)"', text))


def _between(text: str, start_marker: str, end_marker: str) -> str:
    start = text.find(start_marker)
    if start < 0:
        return ""
    end = text.find(end_marker, start + len(start_marker))
    return text[start:end] if end >= 0 else text[start:]


if __name__ == "__main__":
    sys.exit(main())
