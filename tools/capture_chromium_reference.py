#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Capture a deterministic offline Google Chrome reference screenshot.

The tool only loads a local file, disables network access via
--host-resolver-rules and --disable-background-networking, and uses pinned
flags (software raster, sRGB, forced device scale, grayscale no-hinting text)
so Windows and Linux captures are directly comparable. `--scale` captures a
higher-DPI physical screenshot of the same logical CSS viewport. It records the exact
Chrome version, platform, flags, scene hash and output hash in a JSON sidecar.

Examples:
  python tools/capture_chromium_reference.py --scene tests/golden/chromium_scene.html \\
      --output build/reference/win_chromium_640x480.png
  python3 tools/capture_chromium_reference.py --scene ... --output ...
  # From Windows driving Linux Chrome installed in WSL:
  python tools/capture_chromium_reference.py --wsl-distro Ubuntu-24.04 \\
      --scene tests/golden/chromium_scene.html --output build/reference/linux.png
"""

from __future__ import annotations

import argparse
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import uuid
from pathlib import Path
from typing import Optional
from urllib.parse import quote

ROOT = Path(__file__).resolve().parents[1]

PINNED_FLAGS = [
    "--headless=new",
    "--disable-gpu",
    "--hide-scrollbars",
    "--force-device-scale-factor=1",
    "--force-color-profile=srgb",
    "--disable-lcd-text",
    "--font-render-hinting=none",
    "--allow-file-access-from-files",
    "--no-first-run",
    "--no-default-browser-check",
    "--disable-extensions",
    "--disable-background-networking",
    "--disable-component-update",
    "--disable-sync",
    "--disable-default-apps",
    "--metrics-recording-only",
    "--mute-audio",
    "--host-resolver-rules=MAP * ~NOTFOUND",
]


def flags_for_scale(scale: float) -> list[str]:
    scale_text = format(float(scale), "g")
    return [
        f"--force-device-scale-factor={scale_text}"
        if flag.startswith("--force-device-scale-factor=")
        else flag
        for flag in PINNED_FLAGS
    ]


def expected_screenshot_size(width: int, height: int, scale: float) -> tuple[int, int]:
    return (int(round(width * scale)), int(round(height * scale)))

CHROME_VERSION_RE = re.compile(r"(\d+\.\d+\.\d+\.\d+)")


def find_local_chrome(explicit: Optional[str]) -> str:
    if explicit:
        candidate = Path(explicit)
        if not candidate.is_file():
            raise FileNotFoundError(f"Chrome executable not found: {explicit}")
        return str(candidate)
    for env_name in ("WENYI_CHROME", "CHROME_PATH"):
        value = os.environ.get(env_name)
        if value and Path(value).is_file():
            return value
    names = []
    candidates = []
    if os.name == "nt":
        names = ["chrome.exe", "google-chrome.exe"]
        for base in (
            os.environ.get("PROGRAMFILES"),
            os.environ.get("PROGRAMFILES(X86)"),
            os.environ.get("LOCALAPPDATA"),
        ):
            if base:
                candidates.append(str(Path(base) / "Google" / "Chrome" / "Application" / "chrome.exe"))
    else:
        names = ["google-chrome", "google-chrome-stable", "chromium", "chromium-browser", "chrome"]
        candidates = [
            "/usr/bin/google-chrome",
            "/usr/bin/google-chrome-stable",
            "/usr/bin/chromium",
            "/usr/bin/chromium-browser",
            "/opt/google/chrome/chrome",
            "/snap/bin/chromium",
        ]
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return candidate
    raise FileNotFoundError(
        "Google Chrome not found; pass --chrome PATH or set WENYI_CHROME/CHROME_PATH"
    )


def png_dimensions(path: Path) -> tuple[int, int]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        raise ValueError(f"{path}: not a PNG with an IHDR chunk")
    width, height = struct.unpack(">II", data[16:24])
    return width, height


def sha256(path: Path) -> str:
    import hashlib

    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def file_uri(path: Path) -> str:
    return path.resolve().as_uri()


def windows_to_wsl_path(path: Path) -> str:
    resolved = path.resolve()
    drive = resolved.drive
    if len(drive) != 2 or drive[1] != ":":
        raise ValueError(f"cannot map Windows path to WSL: {resolved}")
    rest = str(resolved)[len(drive) :].replace("\\", "/")
    return f"/mnt/{drive[0].lower()}{rest}"


def run_checked(
    command: list[str], *, timeout: int = 120, input_text: Optional[str] = None
) -> subprocess.CompletedProcess:
    result = subprocess.run(
        command,
        input=input_text,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        timeout=timeout,
        encoding="utf-8",
        errors="replace",
    )
    return result


def parse_version(output: str) -> tuple[str, str]:
    raw = " ".join(output.split()).strip()
    match = CHROME_VERSION_RE.search(raw)
    if not match:
        raise RuntimeError(f"could not parse Chrome version from: {raw!r}")
    return match.group(1), raw


def detect_wsl() -> bool:
    if platform.system().lower() != "linux":
        return False
    try:
        return "microsoft" in Path("/proc/version").read_text(encoding="utf-8", errors="ignore").lower()
    except OSError:
        return False


def platform_info(wsl_distro: Optional[str] = None) -> dict:
    system = platform.system().lower()
    if wsl_distro is not None:
        return {
            "platform": "linux",
            "platform_detail": f"WSL distro {wsl_distro}",
            "wsl": True,
            "host_platform": "windows",
            "wsl_distro": wsl_distro,
        }
    if system == "windows":
        return {
            "platform": "windows",
            "platform_detail": f"Windows {platform.release()} ({platform.version()})",
            "wsl": False,
        }
    if system == "linux":
        is_wsl = detect_wsl()
        return {
            "platform": "linux",
            "platform_detail": platform.platform(),
            "wsl": is_wsl,
        }
    return {"platform": system, "platform_detail": platform.platform(), "wsl": False}


def capture_wsl(
    args: argparse.Namespace, scene: Path, output: Path, width: int, height: int
) -> dict:
    if os.name != "nt":
        raise RuntimeError("--wsl-distro is only supported when invoking the tool from Windows")
    distro = args.wsl_distro
    chrome = args.chrome
    if not chrome:
        for candidate in (
            "/usr/bin/google-chrome",
            "/usr/bin/google-chrome-stable",
            "/usr/bin/chromium",
            "/usr/bin/chromium-browser",
            "/opt/google/chrome/chrome",
            "/snap/bin/chromium",
        ):
            probe = run_checked(["wsl.exe", "-d", distro, "--", "test", "-x", candidate])
            if probe.returncode == 0:
                chrome = candidate
                break
        if not chrome:
            raise FileNotFoundError(
                f"Google Chrome not found in WSL distro {distro}; pass --chrome /usr/bin/google-chrome"
            )
    version_result = run_checked(["wsl.exe", "-d", distro, "--", chrome, "--version"])
    if version_result.returncode != 0:
        raise RuntimeError(f"failed to query WSL Chrome version: {version_result.stderr.strip()}")
    version, version_string = parse_version(version_result.stdout)
    euid = run_checked(["wsl.exe", "-d", distro, "--", "id", "-u"]).stdout.strip()
    no_sandbox = euid == "0"
    profile_name = f"/tmp/wenyi-chrome-profile-{uuid.uuid4().hex}"
    wsl_scene = windows_to_wsl_path(scene)
    output.parent.mkdir(parents=True, exist_ok=True)
    wsl_output = windows_to_wsl_path(output)
    url = "file://" + quote(wsl_scene)
    base_flags = flags_for_scale(args.scale)
    flags = base_flags + [f"--window-size={width},{height}"]
    if no_sandbox:
        flags.append("--no-sandbox")
    command = (
        [chrome, *flags, f"--user-data-dir={profile_name}", f"--screenshot={wsl_output}", url]
    )
    metadata_flags = (
        list(base_flags)
        + [f"--window-size={width},{height}"]
        + (["--no-sandbox"] if no_sandbox else [])
        + [
            "--user-data-dir=<temp-profile>",
            "--screenshot=<output>",
            "file://<scene-path>",
        ]
    )
    import shlex

    script = (
        "#!/bin/sh\n"
        f"rm -rf {shlex.quote(profile_name)}\n"
        "exec " + " ".join(shlex.quote(arg) for arg in command) + "\n"
    )
    try:
        result = run_checked(
            ["wsl.exe", "-d", distro, "--", "sh", "-s"],
            timeout=args.timeout,
            input_text=script,
        )
    finally:
        run_checked(["wsl.exe", "-d", distro, "--", "rm", "-rf", profile_name])
    if result.returncode != 0 or not output.is_file():
        raise RuntimeError(
            "Chrome WSL capture failed "
            f"(exit={result.returncode}): {result.stderr.strip()[-400:]}"
        )
    info = platform_info(distro)
    info.update(
        {
            "chrome_executable": chrome,
            "chrome_version": version,
            "chrome_version_string": version_string,
            "no_sandbox": no_sandbox,
            "ran_as_root": no_sandbox,
        }
    )
    return {
        "metadata": {
            **info,
            "flags": metadata_flags,
            "profile": "ephemeral-wsl-tmpdir",
        }
    }


def capture_local(
    args: argparse.Namespace, scene: Path, output: Path, width: int, height: int
) -> dict:
    chrome = find_local_chrome(args.chrome)
    version_result = run_checked([chrome, "--version"])
    if version_result.returncode != 0 or not version_result.stdout.strip():
        raise RuntimeError(f"failed to query Chrome version: {version_result.stderr.strip()}")
    version, version_string = parse_version(version_result.stdout)
    no_sandbox = hasattr(os, "geteuid") and os.geteuid() == 0
    base_flags = flags_for_scale(args.scale)
    flags = base_flags + [f"--window-size={width},{height}"]
    if no_sandbox:
        flags.append("--no-sandbox")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="wenyi-chrome-profile-") as profile:
        command = [
            chrome,
            *flags,
            f"--user-data-dir={profile}",
            f"--screenshot={output}",
            file_uri(scene),
        ]
        result = run_checked(command, timeout=args.timeout)
    if result.returncode != 0 or not output.is_file():
        raise RuntimeError(
            "Chrome capture failed "
            f"(exit={result.returncode}): {result.stderr.strip()[-400:]}"
        )
    metadata_flags = (
        list(base_flags)
        + [f"--window-size={width},{height}"]
        + (["--no-sandbox"] if no_sandbox else [])
        + [
            "--user-data-dir=<temp-profile>",
            "--screenshot=<output>",
            "file://<scene-path>",
        ]
    )
    info = platform_info()
    info.update(
        {
            "chrome_executable": chrome,
            "chrome_version": version,
            "chrome_version_string": version_string,
            "no_sandbox": no_sandbox,
            "ran_as_root": no_sandbox,
        }
    )
    return {
        "metadata": {
            **info,
            "flags": metadata_flags,
            "profile": "ephemeral-tempdir",
        }
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scene", type=Path, required=True, help="local HTML reference scene")
    parser.add_argument("--output", type=Path, required=True, help="output PNG path")
    parser.add_argument(
        "--metadata",
        type=Path,
        default=None,
        help="JSON provenance sidecar (default: output path with .json suffix)",
    )
    parser.add_argument("--chrome", default=None, help="explicit Chrome executable path")
    parser.add_argument(
        "--wsl-distro",
        default=None,
        help="drive Linux Chrome from Windows through WSL in this distro",
    )
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=480)
    parser.add_argument("--scale", type=float, default=1.0,
                        help="forced device scale factor for physical screenshot pixels")
    parser.add_argument("--timeout", type=int, default=120)
    args = parser.parse_args()

    scene = args.scene.resolve()
    output = args.output.resolve()
    if not scene.is_file():
        print(f"scene not found: {scene}", file=sys.stderr)
        return 2
    if args.width <= 0 or args.height <= 0:
        print("width and height must be positive", file=sys.stderr)
        return 2
    if args.scale <= 0.0 or args.scale > 4.0:
        print("scale must be in (0, 4]", file=sys.stderr)
        return 2
    if output.exists():
        output.unlink()
    try:
        if args.wsl_distro:
            captured = capture_wsl(args, scene, output, args.width, args.height)
        else:
            captured = capture_local(args, scene, output, args.width, args.height)
        if not output.is_file():
            raise RuntimeError("Chrome did not write the screenshot")
        shot_width, shot_height = png_dimensions(output)
        expected_width, expected_height = expected_screenshot_size(
            args.width, args.height, args.scale
        )
        if (shot_width, shot_height) != (expected_width, expected_height):
            raise RuntimeError(
                f"Chrome screenshot is {shot_width}x{shot_height}, expected "
                f"{expected_width}x{expected_height} at scale={args.scale}"
            )
    except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired) as error:
        print(str(error), file=sys.stderr)
        return 1

    try:
        scene_label = str(scene.relative_to(ROOT)).replace("\\", "/")
    except ValueError:
        scene_label = scene.name
    metadata = {
        "generated_by": "tools/capture_chromium_reference.py",
        "generated_artifact": True,
        "scene": scene_label,
        "scene_sha256": sha256(scene),
        "output": output.name,
        "output_sha256": sha256(output),
        "width": shot_width,
        "height": shot_height,
        "device_scale_factor": args.scale,
        "logical_width": args.width,
        "logical_height": args.height,
        **captured["metadata"],
    }
    metadata_path = args.metadata
    if metadata_path is None:
        metadata_path = output.with_suffix(".json")
    else:
        metadata_path = metadata_path.resolve()
    metadata_path.parent.mkdir(parents=True, exist_ok=True)
    metadata_path.write_text(json.dumps(metadata, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(
        f"chromium capture: {output} {shot_width}x{shot_height} "
        f"chrome={metadata['chrome_version']} platform={metadata['platform']} "
        f"wsl={metadata['wsl']} metadata={metadata_path}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
