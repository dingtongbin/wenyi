# wenyi C++ client

The modern composable C++17 client is the only shipped high-level wenyi client.
Python, Go, Rust, Java and other client bindings were removed. It builds against
the final 200-export application surface (152 core +
48 component exports) plus the separate public diagnostics tier for tools/tests.

- `include/wenyi/client/` — thin RAII C++17 wrapper over `wenyi.h`,
  `wenyi_components.h`, and the complete 123-function `wenyi_app.h` application
  runtime tier (`app_runtime.hpp`, `app_component.hpp`, `app_page.hpp`,
  `app_window.hpp`: App, Value, Store/slices/transactions/selectors/
  subscriptions/bindings, tasks/timers/clock, window registry, message bus,
  request/reply, components, pages, routes, loaders, boundaries and router).
  Typed pointer/key/wheel/text/IME/focus/drag/gesture subscriptions use
  `wy_component_subscribe`. `diagnostics.hpp` is an optional thin wrapper over
  the separate 51-function diagnostics tier for tools/tests.
- `include/wenyi/ui/` — App/Window/Element/Fragment composition, native wrappers
  for all 25 current 2D types (layout, form, display, scroll, data and overlays),
  client-owned Overlay/ScrollView, and a reactive `State<T>`/`bind_*` API backed
  by core AppStore slices, store subscriptions and `wy_store_bind`.
  `Application::runtime()` and `UiContext::runtime()` expose the shared runtime.
- `tests/` — RAII, error, typed component event, wrapper coverage, data
  provider, Post, runtime wrapper (store/tasks/windows/messages/components/
  pages/routes/diagnostics), core blocker fixes, composition and runtime-backed
  reactive-state tests.
- [`manual/cpp-client.md`](../../manual/cpp-client.md) — architecture, wrapper
  matrix and integration guidance.

## No theme

Base components are plain and browser-like. There is no `Theme` type, theme
token table, theme scope, theme switching, ambient window theme or theme package.
Each base component owns its neutral default in the client's private `detail`
style helpers; an application may set explicit style primitives on a component
or subtree.
Fancy design systems are separate component kits, not a global theme. See
[`manual/components.md`](../../manual/components.md).

## Reactive state

`wenyi/ui/reactive.hpp` provides a small observable value and binding helpers:

```cpp
wenyi::ui::State<int> count{0};
wenyi::ui::Text label(parent, "0");
auto binding = wenyi::ui::bind(count, [&label](int value) {
  label.text(std::to_string(value));
});
count.set(1);  // updates the retained Text component
```

For `bool`, integral, floating-point and `std::string` values, `State<T>` is a
typed wrapper over a core AppStore slice (`wy_store_get/set/subscribe`) and the
`bind_*` helpers use `wy_store_bind` on the target component. `State<T>::create`
creates app/window/page/component-scoped store slices in a shared application
runtime (including `UiContext`/`Application`). Arbitrary user-defined C++ types
keep a documented observer compatibility bridge because they cannot be
represented by `wy_value`. There is no VDOM, stylesheet parser, template
language, hidden scene model or second state tree.

## Standalone build

```sh
cmake -S clients/cpp -B build/cpp-client -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DWY_CORE_INCLUDE_DIR=/path/to/wenyi/include \
  -DWY_CORE_LIBRARY=/path/to/libwenyi.dll.a \
  -DWY_CORE_RUNTIME_DIR=/path/to/runtime/dlls
cmake --build build/cpp-client
ctest --test-dir build/cpp-client --output-on-failure
```

The project is header-only and does not edit the core build.
