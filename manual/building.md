# Building and testing

Release version: **0.1.0**. The currently implemented profile is **Windows x64**.

## Requirements

- Windows x64.
- CMake 3.16 or newer and Ninja.
- A C++23-capable compiler. The Windows profile is built with MSYS2 UCRT64
  GCC or Clang.
- FreeType and HarfBuzz development libraries.
- SDL3 for the GPU/window backend (optional when using a software-only or
  headless configuration).
- Python 3 for helper scripts and test checks.

The repository does not use a C++ package manager. CMake finds the compiler
and libraries from the active toolchain environment.

## Presets

The main presets are defined in `CMakePresets.json`:

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

- `dev` builds the library, tests and official examples with
  `RelWithDebInfo`.
- `dev-fast` keeps release semantics with `-O1 -g1`, uses ccache/lld when
  available and disables benchmarks. Build only the target you need:

  ```sh
  cmake --preset dev-fast
  cmake --build --preset dev-fast --target wenyi_cpp_client_demo
  cmake --build --preset dev-fast --target wenyi_cpp_client_tests
  ctest --preset dev-fast -R "wenyi_cpp_client"
  ```

- `werror` enables warnings as errors.
- `cpp20` checks the C++20 compatibility profile.
- `android` / `android-x86_64` cross-build the shared `libwenyi.so` with the
  Android NDK r28c (`28.2.13676358`) toolchain wrapper
  `cmake/android-toolchain.cmake`; they require `WY_SDL3_SOURCE_DIR` to point at
  an SDL3 source tree (release 3.4.14 tested) or an Android SDL3 CMake package
  via `SDL3_DIR`. Tests/benchmarks/examples and host pkg-config text backends
  are disabled for the cross build.

## Android build and emulator host

Android is a **partial** platform row; see
[`platform/android/README.md`](../platform/android/README.md) for measured
toolchain findings, emulator evidence and remaining blockers. Typical commands
on the Windows host:

```powershell
$env:WY_SDL3_SOURCE_DIR = 'D:/code/wenyi/build/android-deps/SDL'
cmake --preset android
cmake --build --preset android -j 8
```

The debug APK is built from `platform/android/` with Gradle 9.1 + Android Gradle
Plugin 9.0.1 using JDK 17+ (the Android Studio JBR 25 at
`D:\tools\android\jbr` works; the host default JDK 8 is rejected by
`sdkmanager`/`avdmanager`). Create untracked
`platform/android/local.properties` with `sdk.dir` and `sdl3.source.dir`, then
run `gradle assembleDebug` with `JAVA_HOME` and `ANDROID_HOME` set. The output
is `platform/android/app/build/outputs/apk/debug/app-debug.apk`.

## Useful build options

| Option | Default | Purpose |
| --- | --- | --- |
| `WY_BUILD_SHARED` | `OFF` | Build wenyi as a shared library |
| `WY_BUILD_TESTS` | `ON` | Build tests and test targets |
| `WY_BUILD_BENCH` | `ON` | Build benchmarks |
| `WY_BUILD_EXAMPLES` | `ON` | Build examples |
| `WY_ENABLE_GPU` | `ON` | Build the optional SDL3 GPU 2D backend |
| `WY_USE_SYSTEM_FREETYPE` | `ON` | Use system FreeType |
| `WY_USE_SYSTEM_HARFBUZZ` | `ON` | Use system HarfBuzz |
| `WY_CPP20_COMPAT` | `OFF` | Build with the C++20 compatibility profile |
| `WY_WARNINGS_AS_ERRORS` | `OFF` | Treat compiler warnings as errors |
| `WY_ENABLE_API_FREEZE` | `ON` | Enforce the public API/ABI lock |
| `WY_BUILD_EXTENSIONS` | `ON` | Enable optional in-tree extension wiring |

## Installing the library

```sh
cmake --install build/dev --prefix D:/wenyi-install
```

The install includes public headers, the CMake package files, `wenyiConfig.cmake`,
`wenyiConfigVersion.cmake` and the library/runtime files for the selected
configuration.

Package consumers can use:

```cmake
find_package(wenyi CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE wenyi::wenyi)
```

The header-only C++ client target is available as `wenyi::client` when using the
repository build/export. For a standalone client build see
[cpp-client.md](cpp-client.md).

## Tests and examples

Run the full test suite:

```sh
ctest --preset dev --output-on-failure
```

Some tests are deliberately skipped when the host cannot support a feature, for
example an unavailable display color space or an opt-in real IME capture. A
skipped test is not a pass.

The main examples are built when `WY_BUILD_EXAMPLES=ON`:

```sh
./build/dev/wenyi_hello
./build/dev/wenyi_cpp_client_demo
./build/dev/wenyi_debug --help
```

The C++ client demo supports deterministic headless captures:

```sh
./build/dev/wenyi_cpp_client_demo --headless --frames 3 \
  --capture build/debug/demo.bmp --tree build/debug/demo.json
```

## Manual ABI and repository checks

When Python 3 is available, the repository also provides checks for public
headers, the component schema, ABI lock examples and coding rules:

```sh
python tools/check_public_headers.py
python tools/check_architecture.py
python tools/check_comments.py
python tools/check_spdx.py
python tools/check_api_freeze.py --layout-probe build/dev/wenyi_layout_probe.exe
```

The public API lock is stored in `abi/wenyi.api.lock.json`. Do not update it
from CI or as an incidental refactor. Any public API change needs an intentional
versioned change, updated tests and documentation.

## Build profiles

The framework source targets C++23. The `cpp20` preset is a compatibility
profile for toolchains that provide C++20 only; it keeps the public C ABI and
behavior unchanged.

For a clean rebuild, remove only your build directory or use a separate build
directory. Generated binaries and local development documents are not part of
the public source tree.
