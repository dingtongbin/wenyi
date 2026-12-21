#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 dingtongbin
# SPDX-License-Identifier: Apache-2.0
"""Verify the Windows install tree and an out-of-tree CMake consumer.

The check installs the current build into a disposable prefix, asserts the
public headers, CMake package files, license files and native library are
present, rejects a build-machine source path in exported text files, then
configures, builds and runs ``tests/package/consumer`` against that prefix.
Non-Windows hosts skip with exit code 77.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REQUIRED_FILES = (
    "include/wenyi/wenyi.h",
    "include/wenyi/wenyi_3d.h",
    "include/wenyi/wenyi_media_core.h",
    "include/wenyi/wenyi_platform.h",
    "include/wenyi/wenyi_backend.h",
    "include/wenyi/wenyi.hpp",
    "include/wenyi/client/client.hpp",
    "include/wenyi/client/app_runtime.hpp",
    "include/wenyi/client/diagnostics.hpp",
    "lib/cmake/wenyi/wenyiConfig.cmake",
    "lib/cmake/wenyi/wenyiTargets.cmake",
    "share/wenyi/LICENSE",
)
TEXT_SUFFIXES = {".cmake", ".h", ".hpp", ".pc", ".txt"}


def cache_value(cache: Path, key: str) -> str | None:
    if not cache.is_file():
        return None
    pattern = re.compile(rf"^{re.escape(key)}:[^=]*=(.*)$")
    for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
        match = pattern.match(line)
        if match:
            return match.group(1).strip()
    return None


def run(command: list[str], cwd: Path, env: dict[str, str]) -> int:
    print("+ " + " ".join(str(part) for part in command), flush=True)
    return subprocess.run(command, cwd=str(cwd), env=env, check=False).returncode


def library_present(install: Path) -> bool:
    library_dir = install / "lib"
    if not library_dir.is_dir():
        return False
    for candidate in library_dir.iterdir():
        if "wenyi" in candidate.name.lower() and candidate.suffix.lower() in (
                ".a", ".dylib", ".lib", ".so"):
            return True
    return False


def leaks_source_path(install: Path, source_root: Path) -> Path | None:
    marker = str(source_root)
    for path in install.rglob("*"):
        if path.is_file() and path.suffix.lower() in TEXT_SUFFIXES:
            text = path.read_text(encoding="utf-8", errors="replace")
            if marker in text:
                return path
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", default=str(ROOT / "build" / "dev"))
    parser.add_argument("--work-dir", default=str(ROOT / "build" / "package-check"))
    args = parser.parse_args()

    if sys.platform != "win32":
        print("windows package check skipped: not Windows")
        return 77

    build_dir = Path(args.build_dir).resolve()
    work_dir = Path(args.work_dir).resolve()
    cache = build_dir / "CMakeCache.txt"
    if not cache.is_file():
        print(f"missing build directory cache: {cache}", file=sys.stderr)
        return 1

    generator = cache_value(cache, "CMAKE_GENERATOR")
    platform = cache_value(cache, "CMAKE_GENERATOR_PLATFORM")
    build_type = cache_value(cache, "CMAKE_BUILD_TYPE")
    multi_config = cache_value(cache, "CMAKE_CONFIGURATION_TYPES") is not None
    cxx_flags = cache_value(cache, "CMAKE_CXX_FLAGS")
    exe_linker_flags = cache_value(cache, "CMAKE_EXE_LINKER_FLAGS")

    if work_dir.exists():
        shutil.rmtree(work_dir)
    install = work_dir / "install"
    install.mkdir(parents=True)

    env = os.environ.copy()
    env["PATH"] = str(install / "bin") + os.pathsep + env.get("PATH", "")

    install_command = ["cmake", "--install", str(build_dir), "--prefix", str(install)]
    if multi_config:
        install_command.extend(["--config", build_type or "RelWithDebInfo"])
    if run(install_command, ROOT, env) != 0:
        print("cmake --install failed", file=sys.stderr)
        return 1
    missing = [name for name in REQUIRED_FILES if not (install / name).exists()]
    if missing:
        print(f"installed package is missing: {', '.join(missing)}", file=sys.stderr)
        return 1
    if not library_present(install):
        print("installed package has no wenyi library", file=sys.stderr)
        return 1

    leak = leaks_source_path(install, ROOT)
    if leak is not None:
        print(f"installed file leaks the source path: {leak}", file=sys.stderr)
        return 1

    consumer = work_dir / "consumer"
    configure = [
        "cmake",
        "-S",
        str(ROOT / "tests" / "package" / "consumer"),
        "-B",
        str(consumer),
        f"-DCMAKE_PREFIX_PATH={install}",
    ]
    if generator:
        configure.extend(["-G", generator])
    if platform:
        configure.extend(["-A", platform])
    if cxx_flags:
        configure.append(f"-DCMAKE_CXX_FLAGS={cxx_flags}")
    if exe_linker_flags:
        configure.append(f"-DCMAKE_EXE_LINKER_FLAGS={exe_linker_flags}")
    if run(configure, ROOT, env) != 0:
        print("consumer configure failed", file=sys.stderr)
        return 1

    build = ["cmake", "--build", str(consumer)]
    if multi_config:
        build.extend(["--config", build_type or "RelWithDebInfo"])
    if run(build, ROOT, env) != 0:
        print("consumer build failed", file=sys.stderr)
        return 1

    executables = sorted(consumer.rglob("wenyi_package_consumer.exe"))
    if not executables:
        print("consumer executable missing", file=sys.stderr)
        return 1
    result = subprocess.run(
        [str(executables[0])], cwd=str(consumer), env=env, capture_output=True, text=True)
    sys.stdout.write(result.stdout)
    sys.stderr.write(result.stderr)
    if result.returncode != 0 or "package consumer ok" not in result.stdout:
        print("consumer run failed", file=sys.stderr)
        return 1

    print(f"windows package ok: {install}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
