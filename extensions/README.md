# First-party extensions

wenyi ships a small core plus optional components built only against the public
C/C++ API. Extensions are ordinary CMake targets; there is no dynamic plugin ABI
and no runtime component registry.

> **HARD RULE: NO THEME.** An extension is a component kit, never a theme. It
> must not expose or consume a `Theme`, theme tokens, a theme scope, a theme
> switch, an ambient/global theme or a theme package. Its components carry their
> own local style. The browser base kit is plain and browser-like; higher-level
> kits ship their own Button/Input/Card components. See
> [`manual/components.md`](../manual/components.md).

The terminal is no longer an in-tree extension. It lives in the standalone
`wenyi-term` project outside this repository and consumes only the public C++
client headers and the public core C ABI library. wenyi does not build, install,
export or test it. See [`manual/cpp-client.md`](../manual/cpp-client.md) for the
integration contract.

## Convention

A future in-tree extension lives under `extensions/<name>/`:

```
extensions/<name>/
  CMakeLists.txt
  README.md
  include/wenyi/<name>.hpp
  src/<name>.cpp
  tests/<name>_test.cpp
```

`extensions/CMakeLists.txt` provides `wenyi_configure_extension(target)`. It:

- links `wenyi::widgets` publicly (the composition layer and public C ABI);
- applies the project C++ language profile and warning policy;
- enables position-independent code;
- never adds private framework include paths.

An extension should:

- expose components and local styles only; it must not expose a Theme, theme
  tokens, a theme switch, a global/ambient theme or a theme target;
- use a target named `wenyi_<name>`, export name `<name>` (so consumers use
  `wenyi::<name>`) and install into the shared `wenyiTargets` export set;
- keep its public header free of third-party backend types;
- keep optional backend dependencies (`PRIVATE` in CMake) out of the public
  surface;
- install its headers under `${CMAKE_INSTALL_INCLUDEDIR}`;
- add a targeted behavior test when `WY_BUILD_TESTS` is enabled.

Build with `-DWY_BUILD_EXTENSIONS=ON` (the default). There are currently no
in-tree extension targets.

## Boundary checks

`tools/check_architecture.py` enforces that extensions cannot include
framework `src/`, `core/`, `render/`, `paint/`, `text/`, `adapters/` or platform
backend headers. The external `wenyi-term` project has its own equivalent
boundary test and does not appear in any wenyi target or install rule.
