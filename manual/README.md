# wenyi Integration Manual

This manual describes how to build wenyi, use the public C ABI, use the C++17
client, and bind the framework from another language.

Release version: **0.1.0**. The current implemented platform is **Windows x64**.

## Guide

1. [Quick start](quick-start.md) — build the project and run a first app.
2. [Building](building.md) — prerequisites, CMake presets, installation and
   standalone C++ client builds.
3. [C ABI and language bindings](c-abi.md) — ABI tiers, ownership, threading,
   callbacks, values, component access and binding rules.
4. [C++ client](cpp-client.md) — `wenyi::client`, `wenyi::ui`, reactive state
   and runtime wrappers.
5. [Components](components.md) — the 29 built-in component types, View3D/3D
   resources, MediaView/external media-core plugin and the generic component
   contract.
6. [Application runtime](runtime.md) — store, selectors, bindings, components,
   pages, router, windows, messages and tasks.
7. [Diagnostics and tools](diagnostics.md) — optional diagnostics tier,
   snapshots, replay, debug tools and the external MCP bridge.
8. [Platforms](platforms.md) — current platform scope and support policy.
9. [Issues and pull requests](issues-and-prs.md) — reporting bugs, requesting
   features and submitting changes.

Community documents are at the repository root:

- [README](../README.md)
- [CONTRIBUTING](../CONTRIBUTING.md)
- [GOVERNANCE](../GOVERNANCE.md)
- [SECURITY](../SECURITY.md)
- [CODE_OF_CONDUCT](../CODE_OF_CONDUCT.md)
- [RELEASES](../RELEASES.md)

## Public surface

```text
include/wenyi/wenyi.h               core application ABI
include/wenyi/wenyi_3d.h            separate 3D resource tier (wy3d_)
include/wenyi/wenyi_media_core.h    optional external media-core plugin ABI
include/wenyi/wenyi_components.h    component runtime ABI
include/wenyi/wenyi_app.h           application runtime ABI
include/wenyi/wenyi_diagnostics.h   optional diagnostics ABI
include/wenyi/wenyi_platform.h      platform adapter tier (embedders only)
include/wenyi/wenyi_backend.h       render backend tier (backend authors only)
clients/cpp/include/                header-only C++17 client
schemas/                            machine-readable component and diagnostics schemas
```

The public C headers are the authoritative application contract. Internal
headers, source files and C++ ABI are not public interfaces.

## License and attribution

wenyi is licensed under Apache-2.0. See [LICENSE](../LICENSE),
[NOTICE](../NOTICE) and [LICENSES](../LICENSES).
