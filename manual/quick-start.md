# Quick start

## 1. Build the project

From the repository root:

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

The build creates binaries under `build/dev/`. See [building.md](building.md)
for dependencies and other presets.

Run the minimal example:

```sh
./build/dev/wenyi_hello
```

Run the C++ API browser demo:

```sh
./build/dev/wenyi_cpp_client_demo
```

## 2. A small C++ UI application

The modern client is header-only and lives under `clients/cpp/include/`.
Include `wenyi/ui/ui.hpp` for the composable client and public C ABI headers
for direct C calls.

```cpp
#include "wenyi/ui/ui.hpp"

#include <iostream>

int main() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 800;
  app_options.height = 600;
  app_options.headless = false;

  auto app = wenyi::ui::Application::create(app_options);
  if (!app.ok()) {
    std::cerr << "application create failed\n";
    return 1;
  }

  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "Hello wenyi";
  window_options.native.width = 800;
  window_options.native.height = 600;

  auto window = app->create_window(window_options);
  if (!window.ok()) {
    std::cerr << "window create failed\n";
    return 1;
  }

  auto root = window->root();
  wenyi::ui::Column page(root);
  page.width_percent(100.0f).height_percent(100.0f).padding(24.0f).gap(12.0f);

  wenyi::ui::Text title(page, "Hello, wenyi");
  wenyi::ui::Button button(page, "Click me");
  button.on_activate([](const wenyi::client::ComponentEvent&) {});

  if (!window->commit(WY_COMMIT_FORCE).ok()) {
    return 1;
  }
  return window->run();
}
```

Use the public headers and the client headers from the repository or an
installed package. Do not include private headers under `src/`.

## 3. Direct C ABI

Applications that cannot use C++ can call the public C ABI directly. A minimal
program includes:

```c
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
```

Create a context with `wy_context_create` or `wy_context_create_ex`, create
windows with `wy_window_create`, create components with
`wy_component_create`, and commit with `wy_context_commit` or
`wy_window_commit`. Check every `wy_status`; read details with
`wy_context_last_error`.

The complete rules are in [c-abi.md](c-abi.md).

## 4. Headless output and diagnostics

Tools and tests can run without a visible window. Use the optional
diagnostics header and tools for snapshots, captures, replay and automation:

```sh
./build/dev/wenyi_debug --help
./build/dev/wenyi_debug --selftest --out build/debug/selftest
```

See [diagnostics.md](diagnostics.md).
