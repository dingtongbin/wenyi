#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Validate the wenyi skill injection setup.

The detailed agent instructions, skill, plugin and config are local-only (under
`.desc/` and `.opencode/`) and are not published. A public checkout therefore
skips the injection-specific checks and validates only the public governance
entry points. A local checkout with `.opencode/` present validates both the
public entry points and the injection wiring.

When the local skill is present it is injected by two independent paths:

* `.opencode/opencode.jsonc` lists it in `instructions`.
* `.opencode/plugins/wenyi-skill-injector.ts` appends it through the
  OpenCode `context` hook.

The local check keeps the skill, core, plugin, config, docs and runtime test
aligned, and executes the Node plugin test. When the `opencode` executable is
available it also verifies that the installed config exposes the `instructions`
entry and that `wenyi.skill-injector` is loaded; otherwise it reports that the
installed-runtime check was skipped.
"""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCAL_ROOT = ROOT / ".desc"
LOCAL_AGENTS_PATH = LOCAL_ROOT / "AGENTS.md"
LOCAL_AI_DEVELOPMENT_PATH = LOCAL_ROOT / "docs" / "AI_DEVELOPMENT.md"
OPENCODE_DIR = ROOT / ".opencode"
SKILL_ID = "wenyi-engineering-protocol"
SKILL_REL = f".opencode/skills/{SKILL_ID}/SKILL.md"
SKILL_PATH = ROOT / SKILL_REL
PLUGIN_PATH = ROOT / ".opencode" / "plugins" / "wenyi-skill-injector.ts"
CORE_PATH = ROOT / ".opencode" / "lib" / "wenyi-skill-injector-core.ts"
TEST_PATH = ROOT / ".opencode" / "tests" / "plugin.test.mjs"
STUB_PATH = ROOT / ".opencode" / "tests" / "plugin-stub.mjs"
CONFIG_PATH = ROOT / ".opencode" / "opencode.jsonc"
ACTIVATION_TOKEN = "WENYI_PROTOCOL_ACTIVE"
MARKER = "<!-- wenyi-skill-injector: injected -->"
MISSING_MARKER = "<!-- wenyi-skill-injector: missing -->"

PUBLIC_FILES = (
    "AGENTS.md",
    "GOVERNANCE.md",
    "AI_POLICY.md",
    "CONTRIBUTING.md",
    "MAINTAINERS.md",
    "RELEASES.md",
    "docs/DESIGN.md",
    "docs/DEV_EXPERIENCE.md",
    "docs/CODING_STYLE.md",
    "docs/RESEARCH.md",
    "include/wenyi/wenyi.h",
    "CMakePresets.json",
    "tools/check_comments.py",
)

LOCAL_FILES = (
    ".desc/AGENTS.md",
    ".desc/docs/AI_DEVELOPMENT.md",
    SKILL_REL,
    ".opencode/lib/wenyi-skill-injector-core.ts",
    ".opencode/plugins/wenyi-skill-injector.ts",
    ".opencode/tests/plugin.test.mjs",
    ".opencode/tests/plugin-stub.mjs",
)

REQUIRED_HEADINGS = (
    "## 0. Binding sources",
    "## 1. Evidence contract",
    "## 2. No-shortcut rules",
    "## 3. No token/context budgeting",
    "## 4. Invariants you must not break",
    "## 5. Modern C++ and open-source baseline",
    "## 6. Execution sequence",
    "## 7. Current gate map",
    "## 8. Definition of Done",
    "## 9. Reporting format",
    "## 10. Authoritative references",
)

REQUIRED_URLS = (
    "https://eel.is/c++draft/",
    "https://isocpp.github.io/CppCoreGuidelines/",
    "https://google.github.io/styleguide/cppguide.html",
    "https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html",
    "https://clang.llvm.org/docs/ClangFormat.html",
    "https://clang.llvm.org/extra/clang-tidy/",
    "https://clang.llvm.org/docs/AddressSanitizer.html",
    "https://clang.llvm.org/docs/UndefinedBehaviorSanitizer.html",
    "https://clang.llvm.org/docs/ThreadSanitizer.html",
    "https://google.github.io/googletest/",
    "https://llvm.org/docs/LibFuzzer/",
    "https://google.github.io/oss-fuzz/",
    "https://bestpractices.coreinfrastructure.org/en",
    "https://github.com/ossf/scorecard",
    "https://semver.org/",
    "https://spdx.dev/learn/handling-license-info/",
    "https://reuse.software/spec/",
    "https://cyclonedx.org/specification/overview/",
    "https://opencode.ai/docs/build/plugins/server/",
    "https://opencode.ai/docs/skills/",
    "https://opencode.ai/docs/instructions/",
    "https://opencode.ai/docs/config/",
)


def fail(errors: list[str], message: str) -> None:
    errors.append(message)


def check_public_files(errors: list[str]) -> None:
    for relative in PUBLIC_FILES:
        if not (ROOT / relative).exists():
            fail(errors, f"referenced public file is missing: {relative}")

    agents_path = ROOT / "AGENTS.md"
    if not agents_path.is_file():
        return
    agents = agents_path.read_text(encoding="utf-8")
    for required in ("GOVERNANCE.md", "AI_POLICY.md", "CONTRIBUTING.md"):
        if required not in agents:
            fail(errors, f"AGENTS.md does not reference {required}")


def check_skill(errors: list[str]) -> None:
    if not SKILL_PATH.is_file():
        fail(errors, f"missing skill: {SKILL_PATH.relative_to(ROOT)}")
        return

    text = SKILL_PATH.read_text(encoding="utf-8")
    frontmatter = re.match(r"^---\r?\n(.*?)\r?\n---\r?\n", text, re.DOTALL)
    if not frontmatter:
        fail(errors, "SKILL.md must start with YAML frontmatter")
    else:
        data = frontmatter.group(1)
        if not re.search(r"^name:\s*\S+", data, re.MULTILINE):
            fail(errors, "SKILL.md frontmatter is missing a name")
        if not re.search(r"^description:\s*\S+", data, re.MULTILINE):
            fail(errors, "SKILL.md frontmatter is missing a description")

    if ACTIVATION_TOKEN not in text:
        fail(errors, f"SKILL.md is missing activation token {ACTIVATION_TOKEN}")
    if MARKER not in text:
        fail(errors, f"SKILL.md is missing injection marker {MARKER}")
    if MISSING_MARKER in text:
        fail(errors, "SKILL.md must not contain the missing-protocol marker")

    for heading in REQUIRED_HEADINGS:
        if heading not in text:
            fail(errors, f"SKILL.md is missing heading: {heading}")

    for url in REQUIRED_URLS:
        if url not in text:
            fail(errors, f"SKILL.md is missing authoritative source: {url}")

    for relative in LOCAL_FILES:
        if not (ROOT / relative).exists():
            fail(errors, f"referenced local file is missing: {relative}")

    for placeholder in ("TODO", "TBD", "FIXME"):
        if re.search(rf"^\s*{placeholder}\b", text, re.MULTILINE):
            fail(errors, f"SKILL.md contains placeholder line: {placeholder}")


def check_core(errors: list[str]) -> None:
    if not CORE_PATH.is_file():
        fail(errors, f"missing injector core: {CORE_PATH.relative_to(ROOT)}")
        return

    text = CORE_PATH.read_text(encoding="utf-8")
    needles = (
        f'export const skillID = "{SKILL_ID}"',
        f'export const marker = "{MARKER}"',
        f'export const missingMarker = "{MISSING_MARKER}"',
        f'export const activationToken = "{ACTIVATION_TOKEN}"',
        "export function findSkill",
        "export function loadSkill",
        "export function injectionText",
        "export function missingInjection",
        "export function hasInjection",
        "export function inject",
    )
    for needle in needles:
        if needle not in text:
            fail(errors, f"injector core is missing: {needle}")


def check_plugin(errors: list[str]) -> None:
    if not PLUGIN_PATH.is_file():
        fail(errors, f"missing injector plugin: {PLUGIN_PATH.relative_to(ROOT)}")
        return

    text = PLUGIN_PATH.read_text(encoding="utf-8")
    needles = (
        'import { Plugin } from "@opencode/plugin"',
        'from "../lib/wenyi-skill-injector-core.ts"',
        'const pluginID = "wenyi.skill-injector"',
        "ctx.session.hook(\"context\"",
        "ctx.location.project?.canonical",
        "import.meta.url",
        "inject(event.system",
        "missingInjection(searchedPaths(), lastError)",
    )
    for needle in needles:
        if needle not in text:
            fail(errors, f"injector plugin is missing: {needle}")

    if "process.env" in text:
        fail(errors, "injector plugin must not expose an environment-variable opt-out")
    if "ctx.options" in text:
        fail(errors, "injector plugin must not expose a plugin-option opt-out")
    for auxiliary in ("title", "compaction", "generate"):
        if f'ctx.session.hook("{auxiliary}"' in text:
            fail(errors, f"injector plugin must not inject the full protocol into {auxiliary}")


def check_config(errors: list[str]) -> None:
    if not CONFIG_PATH.is_file():
        fail(errors, f"missing project config: {CONFIG_PATH.relative_to(ROOT)}")
        return

    try:
        config = json.loads(CONFIG_PATH.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        fail(errors, f"invalid JSON in {CONFIG_PATH.relative_to(ROOT)}: {exc}")
        return

    instructions = config.get("instructions")
    if not isinstance(instructions, list) or SKILL_REL not in instructions:
        fail(errors, f"project config must list {SKILL_REL} in instructions")

    permissions = config.get("permissions")
    if not isinstance(permissions, list):
        fail(errors, "project config must define a permissions array")
        return

    allowed = any(
        isinstance(rule, dict)
        and rule.get("action") == "skill"
        and rule.get("resource") == SKILL_ID
        and rule.get("effect") == "allow"
        for rule in permissions
    )
    if not allowed:
        fail(errors, f"project config does not allow skill {SKILL_ID}")


def check_docs(errors: list[str]) -> None:
    for path in (LOCAL_AGENTS_PATH, LOCAL_AI_DEVELOPMENT_PATH):
        if not path.is_file():
            fail(errors, f"missing local agent document: {path.relative_to(ROOT)}")
            continue
        text = path.read_text(encoding="utf-8")
        relative = path.relative_to(ROOT)
        if SKILL_ID not in text:
            fail(errors, f"{relative} does not mention {SKILL_ID}")
        if "instructions" not in text:
            fail(errors, f"{relative} does not mention the instructions fallback")

    if LOCAL_AGENTS_PATH.is_file():
        agents = LOCAL_AGENTS_PATH.read_text(encoding="utf-8")
        if "agent-loop" not in agents:
            fail(errors, ".desc/AGENTS.md does not describe the agent-loop injection scope")
        if "node --test .opencode/tests/plugin.test.mjs" not in agents:
            fail(errors, ".desc/AGENTS.md does not list the plugin runtime test")


def check_runtime(errors: list[str]) -> None:
    if not TEST_PATH.is_file():
        fail(errors, f"missing plugin runtime test: {TEST_PATH.relative_to(ROOT)}")
        return

    node = shutil.which("node")
    if node is None:
        fail(errors, "node executable not found; the OpenCode injector runtime test requires Node 22.15+")
        return

    result = subprocess.run(
        [node, "--test", str(TEST_PATH)],
        cwd=ROOT,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if result.returncode != 0:
        fail(errors, f"plugin runtime test failed (exit {result.returncode})")
        if result.stdout:
            print(result.stdout, file=sys.stderr)
        if result.stderr:
            print(result.stderr, file=sys.stderr)


def check_opencode_runtime(errors: list[str]) -> None:
    """Prove the installed OpenCode sees both injection paths.

    This is intentionally optional for build-only CI images: the static
    config and Node hook tests still run without the OpenCode binary. When
    OpenCode is present, a missing instruction or plugin is a hard failure
    because the mandatory-injection claim would be false in that environment.
    """

    executable = shutil.which("opencode")
    if executable is None:
        print(
            "check_skill_injection: opencode not found; skipped installed-runtime config/plugin check",
            file=sys.stderr,
        )
        return

    try:
        config = subprocess.run(
            [executable, "debug", "config"],
            cwd=ROOT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=120,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        fail(errors, f"opencode debug config could not run: {exc}")
        return
    if config.returncode != 0:
        fail(errors, f"opencode debug config failed (exit {config.returncode})")
        if config.stderr:
            print(config.stderr, file=sys.stderr)
    else:
        if SKILL_REL not in config.stdout:
            fail(errors, f"opencode debug config does not expose {SKILL_REL}")
        if '"instructions"' not in config.stdout:
            fail(errors, "opencode debug config does not expose an instructions entry")

    try:
        plugins = subprocess.run(
            [executable, "plugin", "list"],
            cwd=ROOT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=120,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        fail(errors, f"opencode plugin list could not run: {exc}")
        return
    if plugins.returncode != 0:
        fail(errors, f"opencode plugin list failed (exit {plugins.returncode})")
        if plugins.stderr:
            print(plugins.stderr, file=sys.stderr)
    elif "wenyi.skill-injector" not in plugins.stdout:
        fail(errors, "opencode plugin list does not expose wenyi.skill-injector")


def main() -> int:
    errors: list[str] = []
    check_public_files(errors)
    if OPENCODE_DIR.is_dir():
        check_skill(errors)
        check_core(errors)
        check_plugin(errors)
        check_config(errors)
        check_docs(errors)
        check_runtime(errors)
        check_opencode_runtime(errors)
    else:
        print(
            "check_skill_injection: .opencode not present; skipped local injection checks",
            file=sys.stderr,
        )

    if errors:
        for message in errors:
            print(f"check_skill_injection: {message}", file=sys.stderr)
        return 1

    print("skill injection check ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
