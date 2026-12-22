# wenyi

wenyi is a retained-mode, self-drawn 2D GUI framework for C and C++. It exposes
one public C ABI and a thin header-only C++17 client.

Current version: **0.1.0**. The implemented platform is **Windows x64**.
Other platforms are planned but are not supported yet.

## Features

- Retained scene tree, box layout, styling, paint and typed display list.
- 29 built-in component types (25 original types plus View3D type 26, Term type 27,
  ContextMenu type 28 and MediaView type 29), with generic Property / Event /
  Action / Query access through the C ABI. MediaView playback is delegated to an
  optional dynamically loaded external media core via `wenyi_media_core.h`
  (no media codec or device dependency is linked into libwenyi).
- C++17 convenience client: `wenyi::client` for RAII C ABI wrappers and
  `wenyi::ui` for composable UI and runtime-backed `State<T>` bindings.
- Application runtime in `wenyi_app.h`: state store, transactions, selectors,
  reactive bindings, components, pages, router, window registry, typed message
  bus, tasks and timers.
- Software and GPU 2D rendering on Windows (Vulkan and D3D12 through SDL3 GPU).
- Windows input, IME, high-DPI, multi-window, custom chrome and UIA
  accessibility support.
- Optional diagnostics tier: snapshots, deterministic replay, semantic
  automation, debug control, inspector tools, bundles and an external stdio
  MCP bridge.

## Requirements

- Windows x64 for the current release line.
- CMake 3.16 or newer and Ninja.
- A C++23-capable compiler. The Windows build is developed with MSYS2 UCRT64.
- FreeType and HarfBuzz.
- SDL3 for the Windows window/GPU backend.
- Python 3 for helper scripts and tests.

## Build

From the repository root:

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

Run the example:

```sh
./build/dev/wenyi_hello
```

The C++ client API browser demo:

```sh
./build/dev/wenyi_cpp_client_demo
```

For a faster edit/build loop, see `manual/building.md`.

## Public API

The public C headers are:

```text
include/wenyi/wenyi.h               core application ABI
include/wenyi/wenyi_components.h    component runtime ABI (29 live types)
include/wenyi/wenyi_3d.h            separate 3D resource tier (wy3d_)
include/wenyi/wenyi_media_core.h    optional external media-core plugin ABI
include/wenyi/wenyi_app.h           application runtime ABI
include/wenyi/wenyi_diagnostics.h   optional diagnostics ABI
```

`wenyi_platform.h` and `wenyi_backend.h` are separate adapter tiers for
platform and render-backend embedders. They are not part of the application
contract.

Language bindings should target the public C headers only. Do not depend on
internal headers, C++ ABI, exceptions or private runtime state.

## Documentation

- [Integration overview](manual/README.md)
- [Quick start](manual/quick-start.md)
- [Building and testing](manual/building.md)
- [C ABI and language bindings](manual/c-abi.md)
- [C++ client](manual/cpp-client.md)
- [Components](manual/components.md)
- [Application runtime](manual/runtime.md)
- [Diagnostics and tools](manual/diagnostics.md)
- [Platform status](manual/platforms.md)
- [Contributing](CONTRIBUTING.md)
- [Issues and pull requests](manual/issues-and-prs.md)
- [Architecture decisions](docs/adr/README.md)
- [Capability audit](docs/SHADCN_CAPABILITY_AUDIT.md)

## Contributing

Bug reports, feature requests and pull requests are welcome. Read
[CONTRIBUTING.md](CONTRIBUTING.md) and
[manual/issues-and-prs.md](manual/issues-and-prs.md) before opening an issue or
pull request. Security reports must follow [SECURITY.md](SECURITY.md).

## License

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
Third-party components and fonts are described in their respective license
files and [LICENSES](LICENSES).
