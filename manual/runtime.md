# Application runtime

Release version: **0.1.0**.

The application runtime lives in `wenyi/wenyi_app.h`. It is an additive tier over
the core GUI C ABI and is owner-thread confined. It provides application
mechanisms, not business-domain libraries or product features.

## 1. App lifecycle

```c
wy_app_supports(feature_bit);
wy_app_config_init(&config);
wy_app_create(&config, &app);
wy_app_destroy(app);
wy_app_context(app);
wy_app_store(app);
wy_app_get_info(app, &info);
wy_app_get_error(app, &error);
wy_app_clear_error(app);
wy_app_request_frame(app);
```

The app can borrow a `wy_context` or create a state-only store without a
context. Component bindings and UI composition require a context that outlives
the app. Runtime code shares the unified wenyi version queried through
`wy_version()`; there is no separate runtime version.

Use capability feature bits to detect optional runtime features. Do not assume
a feature solely from the release version.

## 2. AppStore

```c
wy_store_slice_create(store, &desc, &slice);
wy_store_slice_destroy(store, slice);
wy_store_set / wy_store_get / wy_store_remove / wy_store_contains(...);
wy_store_transaction_begin / commit / rollback(...);
wy_store_subscribe / unsubscribe(...);
wy_selector_create / destroy / get(...);
wy_selector_subscribe / unsubscribe(...);
wy_store_bind / unbind(...);
```

Slices have a stable ID, schema, scope and owner. Available scopes include
app, window, page and component. Fields can be read-only and typed through
`wy_value`.

Transactions provide read-your-writes and rollback semantics. A commit
publishes changes to dependent selectors, subscriptions and bindings.

Selectors declare dependencies, cache their result and invalidate when
dependencies change. Bindings apply a slice value or selector result to a
component property. Both store and selector subscriptions are owner-thread
handles.

Retained `wy_value` results returned to the caller must be released with
`wy_value_release`.

## 3. Application components

Runtime application components are definitions and instances over the normal
built-in component model. They do not add native component types.

```text
definition registration / unregistration
instance create / destroy
props / local state / stable keys
slots attach / get / detach
effects add / remove / run
error handler / error query
fallback boundary / retry / boundary info
context providers and required context
keyed children reconcile
scene context resolution
```

Components can expose a builder context containing the associated window scene
context where applicable. Keyed child reconciliation preserves instance
identity and local state when the logical order changes.

Error boundaries provide fallback trees and explicit retry. Retry is bounded
and nested retries are rejected to avoid recursive rebuild loops.

## 4. Pages and router

Routes are registered with path patterns, optional parameter schemas, page
operations and cache/presentation policy. The router supports:

```text
app-level navigation stack
per-window navigation stacks
navigate / navigate_path / replace
push_modal / pop_modal
back / forward
current page/route and stack iteration
restore from an explicit navigation stack
```

Pages expose build/enter/leave/can-leave/dispose callbacks, route parameters,
window association and their root component.

Optional page loader support includes start on activation, owner-thread
completion, completion error state, retry, stale-completion rejection and
cancellation on leave / replace / close / destroy. Page view state can capture
and restore focus target and list/scroll offsets for retained or rebuilt pages.

Page-owned store slices and tasks are bound to the page lifetime: leaving or
disposing a page cancels queued work and destroys the page-scoped slices. A
running page task can report busy against immediate teardown with the normal
status error.

## 5. Window registry

The runtime window registry manages stable runtime window IDs and metadata:

```c
wy_app_window_register / unregister
wy_app_window_get_info / count / at
wy_app_window_set_native
wy_app_window_set_parent
wy_app_window_request_focus / request_close / cancel_close
wy_app_window_sync_native
```

Native `wy_window*` objects are still created and owned by the application/core
GUI API. The runtime can associate an existing native window, validate
parent/modal relationships and synchronize native parent/modal state where the
platform supports it.

Unregistering a window validates active pages/children, cancels window-owned
queued work, removes its subscriptions and window-scoped slices. It does not
destroy the native window behind the application's back.

## 6. Typed message bus

```c
wy_app_message_send
wy_app_message_broadcast
wy_app_message_subscribe / unsubscribe
wy_app_pump_messages
wy_app_message_request / reply / cancel_request
wy_app_message_subscribe_requests
```

The bus carries typed `wy_value` payloads on the owner thread. Messages can be
targeted to a window or broadcast. Request/reply uses stable correlation IDs
and ordered pump delivery. Closing a requester or target cancels pending
requests. Payload values are copied according to the ABI ownership rules;
handle-like payloads are not used as an implicit transport.

The default bus is in-process. Do not assume cross-process transport.

## 7. Tasks and timers

```c
wy_app_post_task
wy_app_post_task_for_window
wy_app_post_task_for_page
wy_app_post_task_after
wy_app_cancel_task
wy_app_pump_tasks
wy_app_now_ns
wy_app_set_clock
```

Tasks execute on the owner thread when pumped. Any permitted foreign-thread
posting path issues a wake-only hint so an owner blocked in
`wy_context_wait_idle` wakes; callbacks still run only from the owner-thread
pump. Window- and page-owned tasks are cancelled when the owner is
unregistered/disposed. Delayed tasks use the runtime monotonic clock;
applications and deterministic tests can install a clock callback to control
time without sleeps.

An owner blocked in `wy_context_wait_idle` sleeps only until native events, a
wake hint, or the earliest runnable timed-task deadline; queued immediate tasks
and queued messages/requests return immediately (including when an injected
test clock is active). With an injected clock, timed deadlines are not mapped
to wall-clock sleeps and run only through an explicit pump. A configured
inspector pipe bounds idle polls to 50 ms while attached. While a debug control
session is paused, queued task/message work is not reported as immediately due
and the wait blocks on native events or the inspector poll bound until resume,
avoiding a busy loop. Outside diagnostics polling there is no periodic frame
timer: use `wy_context_request_frame`/`wy_window_request_frame` from event or
worker paths when a new frame is needed, and call `wy_context_frame` or
`wy_window_frame` to advance active motion and commit.

Cancellation is best effort for queued work. A currently running callback is
not forcibly interrupted; teardown can report a busy status and the callback
must not use destroyed handles after returning.

## 8. Runtime state and diagnostics

Runtime snapshots and history are exposed through the separate diagnostics
tier (`wenyi_diagnostics.h`), not by adding debug state to the business UI
contract. This includes scoped stores, selectors, bindings, component
instances, pages/router, windows, messages and tasks, with redaction controls
for values explicitly marked sensitive.

## 9. Ownership and threading rules

- All runtime calls and callbacks are owner-thread confined unless explicitly
  documented.
- An owner-thread `wy_context_request_frame` call sets the pending frame
  request; a foreign-thread call only wakes an owner blocked in
  `wy_context_wait_idle` and never mutates scene state or requests a commit.
- A borrowed `wy_context` must outlive the app runtime.
- Handles are never reused within one app lifetime and invalid handles are
  rejected without dereference.
- Destroy callbacks/subscriptions before destroying the owner when possible.
- Callback payloads are borrowed for the callback duration.
- Do not mutate the runtime from a language GC finalizer.
- Errors are status codes plus the app/context error snapshot; do not throw
  across the C boundary.

## 10. C++ wrappers

The C++ client wraps the full runtime tier in header-only C++17 headers:

```text
wenyi/client/app_runtime.hpp
wenyi/client/app_component.hpp
wenyi/client/app_page.hpp
wenyi/client/app_window.hpp
```

The UI layer's `State<T>` and `bind_*` helpers use the same store/binding path
for `bool`, integral, floating-point and string values. See
[cpp-client.md](cpp-client.md).
