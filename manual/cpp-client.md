# C++ client

Release version: **0.1.0**.

The C++ client is header-only C++17 and lives under
`clients/cpp/include/`. It is a convenience layer over the public C ABI and
does not introduce a second runtime, scene model or C++ ABI.

## Headers

```text
wenyi/client/client.hpp          convenience aggregate for wenyi::client
wenyi/client/context.hpp         Context, errors, owner-thread checks, post queue
wenyi/client/component.hpp       Component handles, properties, actions, queries,
                                 typed subscriptions
wenyi/client/window.hpp          Window, lifecycle, commit/present, captures
wenyi/client/scene.hpp           Scene/root component access
wenyi/client/style.hpp           Style and TextStyle builders over wy_style
wenyi/client/types.hpp           Value types, enums, length helpers
wenyi/client/events.hpp          Typed event payload wrappers
wenyi/client/canvas.hpp          Immediate-mode Canvas public wrapper
wenyi/client/app_runtime.hpp     App, Store, Value, slices, transactions,
                                 selectors, subscriptions, bindings
wenyi/client/app_component.hpp   Application component definitions/instances
wenyi/client/app_page.hpp        Pages, routes, loaders, router, restore
wenyi/client/app_window.hpp      Runtime windows, message bus, tasks, timers
wenyi/client/diagnostics.hpp     Optional diagnostics wrapper

wenyi/ui/ui.hpp                  aggregate for the composable UI layer
wenyi/ui/app.hpp                 Application and Window ownership/frame loop
wenyi/ui/element.hpp             Element base view over a component handle
wenyi/ui/controls.hpp            Text, Button, Input, TextArea, ScrollView ...
wenyi/ui/form.hpp                Checkbox, Radio, Toggle, Range
wenyi/ui/display.hpp             Badge, ProgressBar, Spinner, IconButton
wenyi/ui/scroll.hpp              ScrollArea and ScrollBar wrappers
wenyi/ui/term.hpp                Term wrapper over native terminal type 27
wenyi/ui/data.hpp                List and ListModel adapter
wenyi/ui/overlays.hpp            Popup, Tooltip, Modal, Notification, ContextMenu
wenyi/ui/reactive.hpp            State<T> and bind_* helpers
```

## `wenyi::client`

`wenyi::client` is the thin RAII layer over public C ABI handles.

- `client::Context` owns or wraps a `wy_context`. `Context::post` is
  cooperative: a cross-thread post wakes an owner blocked in an idle native
  wait, `has_pending_posts()` reports queued work, and tasks still execute only
  on the owner thread from `pump_posted()`. `Config::renderer = WY_RENDERER_AUTO`
  prefers the GPU with software fallback for windowed contexts and stays on
  deterministic software when `headless` is true.
- `client::Component` owns a component handle and exposes typed get/set,
  invoke/query and subscription helpers.
- `client::Window` wraps a native window and commit/present/capture operations.
- Callbacks are caught inside the wrapper; C++ exceptions never cross the C
  boundary.
- Returned values are checked with `Result<T>`/`Status`; failures include the
  structured context error.
- Handles are owner-thread objects; do not move them across threads.
- `diagnostics.hpp` is an optional include for tools and tests.

## `wenyi::ui`

The composable layer is ordinary C++ object construction over retained
components. There is no virtual DOM, stylesheet parser, template language,
hidden scene model or global theme.

Common wrappers:

```text
Element / Fragment / FunctionFragment
Slot / Container / Row / Column / Divider / Spacer / FocusScope
Text / Button / IconButton / Input / TextArea
Checkbox / Radio / Toggle / Range
Badge / ProgressBar / Spinner
ScrollArea / ScrollBar / ScrollView
Term
List / ListModel
Tooltip / Modal / Notification / ContextMenu / Popup
State<T> / Subscription / bind_*, bind_text, bind_value, ...
```

`ScrollArea` and `ScrollBar` expose vertical/horizontal orientation through
their public wrappers. `ScrollView` accepts an optional `horizontal` constructor
flag for a horizontal viewport; both orientations share the same plain
scrollbar defaults. `Popup` is a thin wrapper over `WY_TYPE_POPUP` exposing the
overlay placement, layer, dismissal/reason, focus-restore, trigger attachment
and query surface; content is ordinary child elements. `Popup`, `Modal` and
`Notification` expose `trigger(element)`, `detach_trigger()` and
`on_trigger_changed(...)`; the generic `Component` surface also offers
`attach_trigger`, `detach_trigger` and `trigger()` over the same C ABI.

`FocusScope` exposes the composite/roving-focus/selection contract through
`composite_orientation(...)`, `composite_loop(...)`,
`composite_selection_mode(...)`, `composite_follow_focus(...)`,
`composite_follow_selection(...)`, `composite_rtl(...)`,
`composite_typeahead(...)`, `composite_page_stride(...)`,
`composite_active_index(...)`, action wrappers (`composite_set_active`,
`composite_home`, `composite_end`, `composite_page_up`, `composite_page_down`,
`composite_typeahead`, `composite_select`, `composite_select_all`,
`composite_clear_selection`) and record queries `composite_state()` /
`composite_item(index)`. The generic `Component` surface offers the same
helpers plus `set_u64`/`get_u64` for item keys and subscriptions
`on_composite_active_changed(...)` / `on_composite_selection_changed(...)`.
Item keys are set on child components with `WY_PROP_COMPOSITE_ITEM_KEY`.

The generic `Component` surface offers `slot_attach(slot_id, child, name)`,
`slot_detach(slot_id)`, `slot_clear()` and `on_slot_changed(...)`; `slots()`
continues to query ordered records. Relation/validation helpers are
`set_a11y_labelled_by`, `set_a11y_described_by`, `set_a11y_controls`,
`set_a11y_owns`, `set_a11y_active_descendant`, `a11y_relations()`,
`set_description`, `set_invalid`, `set_required` and `on_invalid_changed(...)`.
`generate_component_registry`/schema/registry/lock updates keep these typed
wrappers aligned with the C header.

Every generic `Component` exposes presence lifecycle helpers
`presence_state()` (returns `wy_presence_state`), `presence_show()`,
`presence_hide()` and event subscriptions `on_presence_phase_changed(...)`,
`on_presence_enter_completed(...)` and `on_presence_exit_completed(...)`.
Presence durations and `hide_on_exit` are configured with the generic
`set_i64`/`set_bool` property helpers (`WY_PROP_PRESENCE_*`); components are
advanced by the context/window frame path (`frame(dt)`).

Style primitives are set locally on an element or subtree. Use explicit style
values instead of a global theme. A design system should be a separate
component kit, not code in wenyi core.

Typical composition:

```cpp
auto window = app->create_window(window_options);
if (!window.ok()) {
  return 1;
}

auto root = window->root();
wenyi::ui::Column page(root);
page.width_percent(100.0f).height_percent(100.0f).padding(24.0f).gap(12.0f);

wenyi::ui::Text title(page, "Hello");
wenyi::ui::Text details(page, "log line");
details.selectable(true);
wenyi::ui::Input name(page, "Your name");
wenyi::ui::ContextMenu menu(page);
menu.item("Open").item("Copy path").attach_to(title);
wenyi::ui::Button button(page, "Say hello");

button.on_activate([&](const wenyi::client::ComponentEvent&) {
  (void)name.value();
});

window->commit(WY_COMMIT_FORCE);
```

The official capability browser in `examples/cpp_client_demo` shows live
wrappers for 28 component types (25 original 2D types plus Term type 27,
ContextMenu type 28 and MediaView type 29). View3D type 26 is available
through the generic C component ABI and the separate `wenyi_3d.h` resource
tier rather than a dedicated `wenyi::ui` wrapper. It is a plain API browser,
not a theme or product UI.

`wenyi::ui::Application::run` advances motion through `wy_context_frame` or
`wy_window_frame`, presents produced frames, and blocks in
`wy_context_wait_idle` only when a turn produced no frame and no queued work
remains. Owner-thread client posts from `on_frame` or frame callbacks are
re-sampled before the wait gate; queued runtime tasks and messages are reported
as immediately runnable by the core idle wait, so they run on the next turn
without waiting for an external event. The wait has no fixed
60 Hz timer: input events, foreign-thread wake hints, inspector polling bounds
and timed tasks wake it, while active frames pace through the negotiated
present mode and `max_fps` deadline path. While debug control pauses the
session, queued runtime work does not spin the loop; resume processing remains
reachable through the inspector/wake paths.

## Reactive state and runtime backing

`wenyi/ui/reactive.hpp` provides `State<T>` and binding helpers. For `bool`,
integral, floating-point and `std::string` values, `State<T>` is backed by a
core AppStore slice and `bind_*` helpers use `wy_store_bind` on the target
component. `Application::runtime()` and `UiContext::runtime()` expose the shared
application runtime.

```cpp
wenyi::ui::State<int> count{0};
wenyi::ui::Text label(parent, "0");
auto binding = wenyi::ui::bind(count, [&label](int value) {
  label.text(std::to_string(value));
});
count.set(1);
```

Arbitrary user-defined C++ types are runtime-backed when `StateCodec<T>`
is specialized before `State<T>` is instantiated:

```cpp
struct Point { int x; int y; };

template <>
struct wenyi::ui::StateCodec<Point> {
  static constexpr uint64_t type_id = 0x504F494E54535431ULL;  // stable, nonzero
  static bool encode(const Point& value, std::string& bytes);
  static bool decode(std::string_view bytes, Point* out);
};

wenyi::ui::State<Point> point{Point{1, 2}};
```

The codec must emit one canonical byte representation per value because core
store equality, change suppression, transactions and checkpoints operate on the
type id and opaque bytes directly. Unspecialized C++ types keep a documented
observer compatibility bridge. There is no hidden second state tree.

## Runtime wrappers

`wenyi/client/app_runtime.hpp`, `app_component.hpp`, `app_page.hpp` and
`app_window.hpp` wrap the public `wenyi_app.h` tier:

```text
client::App, Store, Value, slices, transactions, selectors, subscriptions,
bindings
client::AppComponent definitions/instances, props/state/keys/slots, effects,
context, error boundaries, keyed reconcile
client::AppRouter / AppPage / route loaders / restore / view state
client::AppWindow registry, messages/request-reply, tasks, timers
```

All wrapper calls map to public C ABI calls. Feature availability is determined
by capability feature bits; version queries report the unified wenyi version.

## Standalone C++ client build

The client is header-only and can be consumed from an installed wenyi package
or a source build. With the repository build/export, link `wenyi::client` and
the public wenyi library. A standalone CMake build in `clients/cpp` is also
available:

```sh
cmake -S clients/cpp -B build/cpp-client -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DWY_CORE_INCLUDE_DIR=/path/to/wenyi/include \
  -DWY_CORE_LIBRARY=/path/to/libwenyi.dll.a \
  -DWY_CORE_RUNTIME_DIR=/path/to/runtime/dlls
cmake --build build/cpp-client
ctest --test-dir build/cpp-client --output-on-failure
```

## Boundaries

- Client headers must not include private framework headers.
- The client must not implement a second store, router, page stack or renderer.
- The client does not define a C++ public ABI; the C ABI remains authoritative.
- The C++17 headers are not a substitute for a stable C++ ABI across compiler
  versions. Rebuild the client with your application.
