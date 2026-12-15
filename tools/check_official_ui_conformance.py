#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Static contract for every official interactive UI.

Demos are public-API consumers: they must create a framework window, drain
input/IME/lifecycle events through the framework pump or poll call, observe
DPI/resize state, and present through wy_context_present. Raw capture and
manual OS blits are diagnostic-only and must not exist in the demo corpus.
"""

from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OFFICIAL_UIS = {
    "canvas_2d": ROOT / "examples" / "canvas_2d" / "main.cpp",
    "cpp_client_demo": ROOT / "examples" / "cpp_client_demo" / "main.cpp",
}
# The terminal emulator is an external project and has no source in this tree.
THIN_CLIENT_UIS = {"cpp_client_demo"}
REQUIRED_MARKERS = (
    ("wy_window_create", "framework window creation"),
    ("wy_context_present", "framework present"),
)
# Thin client demos own no pump, DPI or present call: the client library routes
# those through the public framework C ABI. The static gate therefore requires
# the client run entry point and forbids any raw node/old facade usage.
THIN_CLIENT_MARKERS = (
    ("wenyi::ui::Application::create", "client application creation"),
    ("->create_window(", "client framework window creation"),
    ("->run(", "client framework event/present loop"),
    ("wenyi::client::", "thin client value types"),
    ("wenyi::ui::", "composable client UI layer"),
)
THIN_CLIENT_FORBIDDEN = (
    ("wy_node_", "raw node API in a thin client demo"),
    ("wy_window_create(", "raw window creation instead of the client window"),
    ("wy_context_present(", "raw present instead of the client run loop"),
    ("wy_context_capture(", "raw capture instead of the client capture API"),
    ("wy_box_create(", "raw box assembly instead of composable elements"),
    ("wy_text_create(", "raw text assembly instead of composable elements"),
    ("wenyi.hpp", "legacy C++ facade"),
    ("widgets.hpp", "old C++ widget facade"),
    ("SDL_", "demo-local SDL usage"),
    ("windows.h", "demo-local Win32 window handling"),
)
EVENT_MARKERS = ("wy_window_pump_events", "wy_window_poll_event", ".poll_event(")
DPI_MARKERS = ("wy_window_get_metrics", "WY_WINDOW_EVENT_DPI_CHANGED", ".metrics(")
FORBIDDEN_MARKERS = (
    ("SDL_", "demo-local SDL usage"),
    ("windows.h", "demo-local Win32 window handling"),
    ("wy_image_data(", "manual frame readback/blit"),
    ("wy_context_capture(", "raw per-frame capture instead of present"),
    # Framework windows already feed the current logical client size into
    # wy_context_resize. A demo call restores a fixed design viewport and
    # defeats maximize/resize reflow.
    ("wy_context_resize(", "demo-local fixed layout override"),
)
RETENTION_MARKERS = {}


def check_ui(name: str, path: Path) -> list[str]:
    failures: list[str] = []
    if not path.is_file():
        return [f"{name}: missing official UI source {path.relative_to(ROOT)}"]
    text = path.read_text(encoding="utf-8")
    if name in THIN_CLIENT_UIS:
        for marker, reason in THIN_CLIENT_MARKERS:
            if marker not in text:
                failures.append(f"{path.relative_to(ROOT)}: missing {reason} ({marker})")
        for marker, reason in THIN_CLIENT_FORBIDDEN:
            if marker in text:
                failures.append(f"{path.relative_to(ROOT)}: {reason} ({marker})")
        retention = RETENTION_MARKERS.get(name)
        if retention is not None:
            for marker, reason in retention["required"]:
                if marker not in text:
                    failures.append(f"{path.relative_to(ROOT)}: missing {reason} ({marker})")
            for marker, reason in retention["forbidden"]:
                if marker in text:
                    failures.append(f"{path.relative_to(ROOT)}: {reason} ({marker})")
        return failures
    for marker, reason in REQUIRED_MARKERS:
        if marker not in text:
            failures.append(f"{path.relative_to(ROOT)}: missing {reason} ({marker})")
    if not any(marker in text for marker in EVENT_MARKERS):
        failures.append(
            f"{path.relative_to(ROOT)}: missing framework event pump/poll"
        )
    if not any(marker in text for marker in DPI_MARKERS):
        failures.append(
            f"{path.relative_to(ROOT)}: missing DPI/resize observation through the window metrics"
        )
    for marker, reason in FORBIDDEN_MARKERS:
        if marker in text:
            failures.append(f"{path.relative_to(ROOT)}: {reason} ({marker})")
    retention = RETENTION_MARKERS.get(name)
    if retention is not None:
        for marker, reason in retention["required"]:
            if marker not in text:
                failures.append(f"{path.relative_to(ROOT)}: missing {reason} ({marker})")
        for marker, reason in retention["forbidden"]:
            if marker in text:
                failures.append(f"{path.relative_to(ROOT)}: {reason} ({marker})")
    return failures


def main() -> int:
    failures: list[str] = []
    for name, path in OFFICIAL_UIS.items():
        failures.extend(check_ui(name, path))
    if failures:
        print("official UI conformance failed:")
        for failure in failures:
            print(f"  {failure}")
        return 1
    print("official UI conformance ok: " + ", ".join(sorted(OFFICIAL_UIS)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
