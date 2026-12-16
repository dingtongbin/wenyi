// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * wenyi application runtime C ABI.
 *
 * This is an additive tier over the GUI core and uses the unified wenyi version
 * from wenyi.h. It owns application state, scoped state slices, transactions,
 * selectors and reactive component property bindings. It does not own native
 * windows, scenes, renderers, application libraries or product services.
 *
 * The tier is owner-thread confined. A store may be created without a
 * wy_context for state-only use; component bindings require a context. The
 * context is borrowed and must outlive the app runtime.
 *
 * Values are the existing wy_value C ABI values. Retained strings are copied;
 * values returned by wy_store_get/wy_selector_get must be released with
 * wy_value_release.
 */
#pragma once

#include <stdint.h>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Runtime capability metadata, not an independent version. */
#define WY_APP_ABI_FEATURE_LEVEL 1u

typedef struct wy_app wy_app;
typedef struct wy_store wy_store;

/* Stable runtime handles. 0 is invalid. A destroyed handle is rejected and is
 * never dereferenced; handles are not reused within one app lifetime. */
typedef uint64_t wy_store_slice;
typedef uint64_t wy_selector;
typedef uint64_t wy_binding;
typedef uint64_t wy_store_subscription;
typedef uint64_t wy_selector_subscription;
typedef uint64_t wy_store_transaction;
typedef uint64_t wy_app_task;
typedef uint64_t wy_app_component_def;
typedef uint64_t wy_app_component_instance;
typedef uint64_t wy_app_effect;
typedef uint64_t wy_app_window;
typedef uint64_t wy_app_message;
typedef uint64_t wy_app_message_subscription;
typedef uint64_t wy_app_request;
typedef uint64_t wy_app_page_load;

typedef void(WY_CALL* wy_app_task_fn)(void* user);

/* Feature bits are stable ABI. Unknown bits are not claims of support. */
#define WY_APP_FEATURE_STORE (UINT64_C(1) << 0)
#define WY_APP_FEATURE_TRANSACTIONS (UINT64_C(1) << 1)
#define WY_APP_FEATURE_SELECTORS (UINT64_C(1) << 2)
#define WY_APP_FEATURE_BINDINGS (UINT64_C(1) << 3)
#define WY_APP_FEATURE_SUBSCRIPTIONS (UINT64_C(1) << 4)
#define WY_APP_FEATURE_TASKS (UINT64_C(1) << 5)
#define WY_APP_FEATURE_COMPONENTS (UINT64_C(1) << 6)
#define WY_APP_FEATURE_PAGES (UINT64_C(1) << 7)
#define WY_APP_FEATURE_ROUTER (UINT64_C(1) << 8)
#define WY_APP_FEATURE_WINDOWS (UINT64_C(1) << 9)
#define WY_APP_FEATURE_MESSAGES (UINT64_C(1) << 10)
#define WY_APP_FEATURE_WINDOW_ROUTER (UINT64_C(1) << 11)
#define WY_APP_FEATURE_CONTEXT (UINT64_C(1) << 12)
#define WY_APP_FEATURE_KEYED_CHILDREN (UINT64_C(1) << 13)
#define WY_APP_FEATURE_ROUTER_RESTORE (UINT64_C(1) << 14)
#define WY_APP_FEATURE_MESSAGE_REQUESTS (UINT64_C(1) << 15)
#define WY_APP_FEATURE_WINDOW_TASKS (UINT64_C(1) << 16)
#define WY_APP_FEATURE_PAGE_LOADERS (UINT64_C(1) << 17)
#define WY_APP_FEATURE_TIMERS (UINT64_C(1) << 18)
#define WY_APP_FEATURE_PAGE_SCOPES (UINT64_C(1) << 19)
#define WY_APP_FEATURE_PAGE_VIEW_STATE (UINT64_C(1) << 20)
#define WY_APP_FEATURE_ERROR_BOUNDARIES (UINT64_C(1) << 21)
#define WY_APP_FEATURE_SCENE_CONTEXT_BUILDERS (UINT64_C(1) << 22)
#define WY_APP_FEATURE_NATIVE_FORWARDING (UINT64_C(1) << 23)
#define WY_APP_FEATURE_RUNTIME_HISTORY (UINT64_C(1) << 24)

typedef enum wy_store_scope {
  WY_STORE_SCOPE_APP = 0,
  WY_STORE_SCOPE_WINDOW = 1,
  WY_STORE_SCOPE_PAGE = 2,
  WY_STORE_SCOPE_COMPONENT = 3
} wy_store_scope;

enum { WY_STORE_FIELD_READ_ONLY = 1u << 0, WY_STORE_FIELD_REQUIRED = 1u << 1 };

enum { WY_STORE_SLICE_READ_ONLY = 1u << 0 };

enum { WY_BINDING_RESET_ON_MISSING = 1u << 0 };

typedef enum wy_binding_source {
  WY_BINDING_SOURCE_SLICE = 0,
  WY_BINDING_SOURCE_SELECTOR = 1
} wy_binding_source;

/* A subscription wildcard for all keys in a slice. No valid field key may use
 * this value. */
#define WY_STORE_KEY_ANY UINT64_MAX

typedef struct wy_app_config {
  uint32_t struct_size;
  uint32_t flags;
  /* Borrowed. May be NULL for state-only apps. */
  wy_context* context;
  uint64_t reserved[2];
} wy_app_config;

#define WY_APP_CONFIG_MIN_SIZE ((uint32_t)sizeof(wy_app_config))

typedef struct wy_app_info {
  uint32_t struct_size;
  uint32_t abi_major;
  uint32_t abi_minor;
  uint32_t abi_revision;
  uint32_t feature_level;
  uint32_t reserved;
  uint64_t feature_bits;
  uint32_t slice_count;
  uint32_t selector_count;
  uint32_t binding_count;
  uint32_t subscription_count;
  uint32_t component_def_count;
  uint32_t component_instance_count;
  uint32_t window_count;
  uint32_t message_subscription_count;
  uint32_t queued_message_count;
  uint32_t reserved2;
  uint32_t pending_request_count;
  uint32_t reserved3;
} wy_app_info;

#define WY_APP_INFO_MIN_SIZE ((uint32_t)sizeof(wy_app_info))

typedef struct wy_store_field_desc {
  uint32_t struct_size;
  uint32_t value_kind; /* WY_VALUE_*; WY_VALUE_UNKNOWN accepts any value. */
  uint32_t flags;      /* WY_STORE_FIELD_* */
  uint32_t reserved;
  uint64_t key;
  wy_str name; /* borrowed diagnostic UTF-8 name */
} wy_store_field_desc;

#define WY_STORE_FIELD_DESC_MIN_SIZE ((uint32_t)sizeof(wy_store_field_desc))

typedef struct wy_store_slice_desc {
  uint32_t struct_size;
  uint32_t scope; /* wy_store_scope */
  uint32_t flags; /* WY_STORE_SLICE_* */
  uint32_t reserved;
  uint64_t id;    /* stable nonzero application slice ID */
  uint64_t owner; /* window/page/component ID for non-app scopes; a WINDOW
                   * owner must be a registered runtime window and is torn
                   * down with that window */
  wy_str name;    /* borrowed diagnostic UTF-8 name */
  const wy_store_field_desc* fields;
  uint32_t field_count;
  uint32_t reserved2;
} wy_store_slice_desc;

#define WY_STORE_SLICE_DESC_MIN_SIZE ((uint32_t)sizeof(wy_store_slice_desc))

typedef struct wy_selector_dep {
  uint32_t struct_size;
  uint32_t reserved;
  wy_store_slice slice;
  uint64_t key;
} wy_selector_dep;

#define WY_SELECTOR_DEP_MIN_SIZE ((uint32_t)sizeof(wy_selector_dep))

/* The callback fills `out` with a value. The runtime copies the value before
 * returning; the callback must not retain a pointer into the store. It runs on
 * the owner thread and must not block. */
typedef wy_status(WY_CALL* wy_selector_compute_fn)(void* user, wy_value* out);

typedef struct wy_selector_desc {
  uint32_t struct_size;
  uint32_t flags;
  uint64_t id; /* stable nonzero application selector ID */
  wy_str name;
  const wy_selector_dep* dependencies;
  uint32_t dependency_count;
  uint32_t reserved;
  wy_selector_compute_fn compute;
  void* user;
} wy_selector_desc;

#define WY_SELECTOR_DESC_MIN_SIZE ((uint32_t)sizeof(wy_selector_desc))

/* Slice callbacks receive borrowed old/new values. A NULL value means the key
 * was absent. Callbacks run on the owner thread after all changes in the
 * commit are durable; mutating the store from a callback is rejected with
 * WY_ERR_REENTRANT. */
typedef void(WY_CALL* wy_store_change_fn)(void* user, wy_store_slice slice, uint64_t key,
                                          const wy_value* old_value, const wy_value* new_value);

typedef void(WY_CALL* wy_selector_change_fn)(void* user, wy_selector selector,
                                             const wy_value* value);

typedef struct wy_store_binding_desc {
  uint32_t struct_size;
  uint32_t source_kind; /* wy_binding_source */
  uint32_t flags;       /* WY_BINDING_* */
  uint32_t property;    /* WY_PROP_* on the target component */
  wy_store_slice slice;
  uint64_t key;
  wy_selector selector;
  wy_context* context; /* borrowed; NULL uses the app context */
  wy_component component;
} wy_store_binding_desc;

#define WY_STORE_BINDING_DESC_MIN_SIZE ((uint32_t)sizeof(wy_store_binding_desc))

typedef enum wy_app_component_update_policy {
  WY_APP_COMPONENT_UPDATE_BIND_ONLY = 0,
  WY_APP_COMPONENT_UPDATE_REBUILD = 1,
  WY_APP_COMPONENT_UPDATE_MANUAL = 2
} wy_app_component_update_policy;

typedef enum wy_app_effect_phase {
  WY_APP_EFFECT_RUN = 0,
  WY_APP_EFFECT_CLEANUP = 1
} wy_app_effect_phase;

/* A key/value pair used for props and local state. The value is copied by the
 * runtime on input and returned owned by the runtime on output. */
typedef struct wy_app_value {
  uint64_t key;
  wy_value value;
} wy_app_value;

typedef struct wy_app_slot_def {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  uint64_t key;   /* stable nonzero slot key */
  wy_str name;    /* borrowed diagnostic UTF-8 name */
  uint32_t required;
  uint32_t reserved;
} wy_app_slot_def;

#define WY_APP_SLOT_DEF_MIN_SIZE ((uint32_t)sizeof(wy_app_slot_def))

typedef struct wy_app_component_build_context {
  uint32_t struct_size;
  uint32_t flags;
  wy_app* app;
  wy_app_component_instance instance;
  wy_component parent;
  /* Borrowed scene context for the component root: the associated page or
   * window scene context, otherwise the app context. Builders should create
   * components with this context. */
  wy_context* scene_context;
  uint32_t reserved2;
  uint32_t reserved3;
} wy_app_component_build_context;

#define WY_APP_COMPONENT_BUILD_CONTEXT_MIN_SIZE ((uint32_t)sizeof(wy_app_component_build_context))

/* The builder creates a native subtree through the normal component API. The
 * returned root is owned by the application component instance and is destroyed
 * with it. A zero root is allowed for state-only components. The callback runs
 * on the owner thread, must not block, and must not retain borrowed strings. */
typedef wy_status(WY_CALL* wy_app_component_build_fn)(void* user,
                                                      const wy_app_component_build_context* context,
                                                      wy_component* out_root);

typedef struct wy_app_component_def_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  uint64_t id;    /* stable nonzero definition ID */
  wy_str name;    /* borrowed diagnostic UTF-8 name */
  const wy_store_field_desc* props;
  uint32_t prop_count;
  uint32_t reserved;
  const wy_store_field_desc* state;
  uint32_t state_count;
  uint32_t reserved2;
  const wy_app_slot_def* slots;
  uint32_t slot_count;
  uint32_t reserved3;
  wy_app_component_build_fn build;
  void* user;
  uint32_t update_policy; /* wy_app_component_update_policy */
  uint32_t reserved4;
} wy_app_component_def_desc;

#define WY_APP_COMPONENT_DEF_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_component_def_desc))

typedef struct wy_app_component_instance_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  wy_app_component_def definition;
  wy_component parent; /* optional native parent; root is used when zero */
  uint64_t key;        /* stable nonzero sibling key; zero is unkeyed */
  uint64_t owner;      /* page/window/component owner; zero means app scope */
  const wy_app_value* props;
  uint32_t prop_count;
  uint32_t reserved;
  wy_app_component_instance parent_instance;
  uint32_t reserved2;
  uint32_t reserved3;
  /* Optional borrowed scene-context override. NULL resolves from the parent
   * instance, parent native component, page owner or runtime window scene
   * context, falling back to the app context. */
  wy_context* scene_context;
  uint64_t reserved4;
} wy_app_component_instance_desc;

#define WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_component_instance_desc))

/* Effects are bound to local-state dependency keys. They run after mount and
 * after a dependent state key changes. Cleanup runs before a re-run and on
 * destroy. CALLBACKS RUN ON THE OWNER THREAD. */
typedef wy_status(WY_CALL* wy_app_effect_fn)(void* user, wy_app_component_instance instance,
                                             uint32_t phase, wy_app_effect effect);

typedef struct wy_app_effect_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  const uint64_t* dependencies;
  uint32_t dependency_count;
  uint32_t reserved;
  wy_app_effect_fn callback;
  void* user;
} wy_app_effect_desc;

#define WY_APP_EFFECT_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_effect_desc))

/* One desired member of a keyed child collection. `key` must be nonzero and
 * unique within the reconcile call; an existing child with the same key keeps
 * its instance ID, local state and effects, while a new key creates a new child
 * instance. The definition for an existing key cannot change. */
typedef struct wy_app_component_child_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  wy_app_component_def definition;
  uint64_t key;
  const wy_app_value* props;
  uint32_t prop_count;
  uint32_t reserved;
} wy_app_component_child_desc;

#define WY_APP_COMPONENT_CHILD_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_component_child_desc))

typedef void(WY_CALL* wy_app_component_error_fn)(void* user, wy_app_component_instance instance,
                                                 wy_status status, wy_str message);

typedef wy_status(WY_CALL* wy_app_component_fallback_fn)(
    void* user, const wy_app_component_build_context* context, wy_status status, wy_str message,
    wy_component* out_root);

typedef struct wy_app_component_error_boundary_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  wy_app_component_fallback_fn fallback;
  void* user;
  /* 0 allows explicit retries without a cap; a nonzero value caps the number
   * of wy_app_component_retry attempts. Fallback is never retried recursively. */
  uint32_t max_retries;
  uint32_t reserved;
} wy_app_component_error_boundary_desc;

#define WY_APP_COMPONENT_ERROR_BOUNDARY_DESC_MIN_SIZE \
  ((uint32_t)sizeof(wy_app_component_error_boundary_desc))

typedef struct wy_app_boundary_info {
  uint32_t struct_size;
  uint32_t configured;
  uint32_t fallback_active;
  uint32_t retry_count;
  wy_status error_status;
  uint32_t reserved;
  uint64_t error_origin;
  uint64_t fallback_builds;
} wy_app_boundary_info;

#define WY_APP_BOUNDARY_INFO_MIN_SIZE ((uint32_t)sizeof(wy_app_boundary_info))

typedef uint64_t wy_app_page;
typedef uint64_t wy_app_route;

typedef enum wy_app_page_cache_policy {
  WY_APP_PAGE_CACHE_NONE = 0,
  WY_APP_PAGE_CACHE_RETAIN = 1
} wy_app_page_cache_policy;

typedef enum wy_app_route_presentation {
  WY_APP_ROUTE_PAGE = 0,
  WY_APP_ROUTE_MODAL = 1
} wy_app_route_presentation;

typedef struct wy_app_page_context {
  uint32_t struct_size;
  uint32_t flags;
  wy_app* app;
  wy_app_page page;
  wy_app_route route;
  wy_component parent;
  const wy_app_value* params; /* borrowed for the duration of the callback */
  uint32_t param_count;
  uint32_t reserved;
  /* Runtime window target that owns this page. 0 is the legacy app-level
   * navigation stack. */
  wy_app_window window;
  /* Borrowed scene context for the page root: the window scene context when a
   * native window is associated, otherwise the app context. Builders should
   * create components with this context rather than assuming the app context. */
  wy_context* scene_context;
  uint32_t reserved2;
  uint32_t reserved3;
} wy_app_page_context;

#define WY_APP_PAGE_CONTEXT_MIN_SIZE ((uint32_t)sizeof(wy_app_page_context))

typedef wy_status(WY_CALL* wy_app_page_build_fn)(void* user, const wy_app_page_context* context,
                                                 wy_component* out_root);
typedef wy_status(WY_CALL* wy_app_page_lifecycle_fn)(void* user,
                                                     const wy_app_page_context* context);
/* Return WY_ERR_DENIED to cancel the transition. Any other non-OK status is
 * reported as a failed transition. */
typedef wy_status(WY_CALL* wy_app_page_can_leave_fn)(void* user,
                                                     const wy_app_page_context* context);

typedef struct wy_app_page_ops {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  wy_app_page_build_fn build;
  wy_app_page_lifecycle_fn enter;
  wy_app_page_lifecycle_fn leave;
  wy_app_page_can_leave_fn can_leave;
  wy_app_page_lifecycle_fn dispose;
  void* user;
} wy_app_page_ops;

#define WY_APP_PAGE_OPS_MIN_SIZE ((uint32_t)sizeof(wy_app_page_ops))

typedef struct wy_app_route_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  uint64_t id;    /* stable nonzero route ID */
  wy_str path;    /* literal path or a pattern with :name segments */
  wy_str name;    /* borrowed diagnostic UTF-8 name */
  const wy_store_field_desc* params;
  uint32_t param_count;
  uint32_t reserved;
  const wy_app_page_ops* ops;
  uint32_t cache_policy; /* wy_app_page_cache_policy */
  uint32_t presentation; /* wy_app_route_presentation */
} wy_app_route_desc;

#define WY_APP_ROUTE_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_route_desc))

typedef enum wy_app_page_load_state {
  WY_APP_PAGE_LOAD_IDLE = 0,
  WY_APP_PAGE_LOAD_LOADING = 1,
  WY_APP_PAGE_LOAD_READY = 2,
  WY_APP_PAGE_LOAD_ERROR = 3,
  WY_APP_PAGE_LOAD_CANCELED = 4
} wy_app_page_load_state;

/* Loader callbacks run on the owner thread. The start callback returns WY_OK
 * to accept an asynchronous load identified by `load`; completion is posted
 * with wy_app_page_load_complete on the owner thread. Returning an error fails
 * the load immediately without invoking complete again. Cancel runs when the
 * page leaves, is replaced/disposed, a retry supersedes the load, or the
 * window/app is torn down; stale completion handles are rejected and ignored. */
typedef wy_status(WY_CALL* wy_app_page_loader_start_fn)(void* user,
                                                        const wy_app_page_context* context,
                                                        wy_app_page_load load);
typedef void(WY_CALL* wy_app_page_loader_cancel_fn)(void* user, const wy_app_page_context* context,
                                                    wy_app_page_load load);
typedef void(WY_CALL* wy_app_page_loader_result_fn)(void* user, const wy_app_page_context* context,
                                                    wy_app_page_load load, wy_status status,
                                                    const wy_value* value);

typedef struct wy_app_page_loader_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  wy_app_page_loader_start_fn start;
  wy_app_page_loader_cancel_fn cancel;
  wy_app_page_loader_result_fn complete;
  void* user;
  uint64_t reserved;
} wy_app_page_loader_desc;

#define WY_APP_PAGE_LOADER_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_page_loader_desc))

/* `value` is owned when present and must be released with wy_value_release. */
typedef struct wy_app_page_load_info {
  uint32_t struct_size;
  uint32_t state; /* wy_app_page_load_state */
  wy_app_page_load load;
  uint32_t attempts;
  uint32_t reserved;
  wy_status status;
  uint32_t reserved2;
  wy_value value;
} wy_app_page_load_info;

#define WY_APP_PAGE_LOAD_INFO_MIN_SIZE ((uint32_t)sizeof(wy_app_page_load_info))

typedef wy_status(WY_CALL* wy_app_page_fallback_fn)(void* user, const wy_app_page_context* context,
                                                    wy_status status, wy_str message,
                                                    wy_component* out_root);

typedef struct wy_app_page_error_boundary_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  wy_app_page_fallback_fn fallback;
  void* user;
  /* 0 allows explicit retries without a cap; a nonzero value caps the number
   * of wy_app_page_retry attempts. Fallback is never retried recursively. */
  uint32_t max_retries;
  uint32_t reserved;
} wy_app_page_error_boundary_desc;

#define WY_APP_PAGE_ERROR_BOUNDARY_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_page_error_boundary_desc))

typedef struct wy_app_page_scroll_state {
  uint32_t struct_size;
  uint32_t resolved;
  wy_component component;
  double offset;
  double max_offset;
  uint64_t key;
  wy_str name; /* borrowed for the page lifetime */
  uint32_t reserved;
  uint32_t reserved2;
} wy_app_page_scroll_state;

#define WY_APP_PAGE_SCROLL_STATE_MIN_SIZE ((uint32_t)sizeof(wy_app_page_scroll_state))

typedef struct wy_app_page_view_state {
  uint32_t struct_size;
  uint32_t captured;
  uint32_t has_focus;
  uint32_t scroll_count;
  wy_component focus_component;
  uint64_t focus_key;
} wy_app_page_view_state;

#define WY_APP_PAGE_VIEW_STATE_MIN_SIZE ((uint32_t)sizeof(wy_app_page_view_state))

/* One restored navigation-stack entry. Params are copied. The route must still
 * be registered. Restored entries keep their order and parameters; only the
 * active entry is built eagerly. */
typedef struct wy_app_route_entry {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  wy_app_route route;
  const wy_app_value* params;
  uint32_t param_count;
  uint32_t reserved;
} wy_app_route_entry;

#define WY_APP_ROUTE_ENTRY_MIN_SIZE ((uint32_t)sizeof(wy_app_route_entry))

typedef enum wy_app_window_state {
  WY_APP_WINDOW_STATE_OPEN = 0,
  WY_APP_WINDOW_STATE_CLOSE_REQUESTED = 1
} wy_app_window_state;

typedef struct wy_app_window_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  /* Stable nonzero runtime window ID. Zero asks the runtime to allocate one;
   * the actual ID is returned through the out parameter. */
  uint64_t id;
  /* Zero for a top-level runtime window. */
  wy_app_window parent;
  /* 1 marks the window as modal; a modal window requires a parent. */
  uint32_t modal;
  uint32_t reserved;
  /* Optional framework window owned by the application. The runtime never
   * creates, destroys or reparents it. It must outlive the runtime window
   * record and is used only for best-effort focus/close forwarding and for
   * resolving the page scene context. May be NULL. */
  wy_window* native_window;
  wy_str name; /* borrowed diagnostic UTF-8 name */
  uint64_t reserved2[2];
} wy_app_window_desc;

#define WY_APP_WINDOW_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_window_desc))

typedef struct wy_app_window_info {
  uint32_t struct_size;
  uint32_t state; /* wy_app_window_state */
  wy_app_window window;
  wy_app_window parent;
  uint32_t modal;
  uint32_t focused;
  uint32_t native_attached;
  uint32_t reserved;
  uint32_t page_stack_size;
  uint32_t page_stack_index; /* active index; 0 when the stack is empty */
  uint64_t focus_requests;
  uint64_t close_requests;
  uint64_t native_parent_forwards;
  uint64_t native_modal_forwards;
} wy_app_window_info;

#define WY_APP_WINDOW_INFO_MIN_SIZE ((uint32_t)sizeof(wy_app_window_info))

/* Stable application message ID. WY_APP_MESSAGE_ANY is a subscription
 * wildcard only and is never a valid send ID. */
#define WY_APP_MESSAGE_ANY UINT64_MAX

/* A message callback receives a borrowed payload valid only for the duration of
 * the call. The callback runs on the owner thread; retains nothing. `target` is
 * the subscription window for broadcasts. */
typedef void(WY_CALL* wy_app_message_fn)(void* user, wy_app_window sender, wy_app_window target,
                                         wy_app_message message, const wy_value* payload);

typedef struct wy_app_message_subscription_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  /* 0 subscribes at application level; nonzero must be a registered runtime
   * window. A window subscription is removed when the window is unregistered. */
  wy_app_window window;
  wy_app_message message; /* exact ID or WY_APP_MESSAGE_ANY */
  wy_app_message_fn callback;
  void* user;
} wy_app_message_subscription_desc;

#define WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE \
  ((uint32_t)sizeof(wy_app_message_subscription_desc))

/* Request handlers are separate from ordinary message subscriptions: a normal
 * subscription never observes a request and a request handler never observes a
 * normal send/broadcast. Handlers run on the owner thread while the message
 * queue is pumped. The handler receives a correlation handle and may reply
 * later on the owner thread with wy_app_message_reply. */
typedef void(WY_CALL* wy_app_message_request_fn)(void* user, wy_app_window sender,
                                                 wy_app_window target, wy_app_message message,
                                                 wy_app_request request, const wy_value* payload);

/* Reply delivery is always queued on the owner thread. `status` is WY_OK for an
 * application reply, or a runtime failure such as WY_ERR_NOT_FOUND (no handler)
 * or WY_ERR_CANCELED (the target window closed before delivery). The payload is
 * borrowed for the call. Requester-window/app close and explicit cancellation
 * do not invoke the reply callback. */
typedef void(WY_CALL* wy_app_message_reply_fn)(void* user, wy_app_request request, wy_status status,
                                               const wy_value* payload);

/* Asynchronous request descriptor. `sender` is the requester window (0 for the
 * application) and `target` is the handler window (0 for the application). The
 * call never blocks; delivery and reply both happen through
 * wy_app_pump_messages. A request is canceled without a callback if the
 * requester window or app closes. */
typedef struct wy_app_message_request_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  wy_app_window sender;
  wy_app_window target;
  wy_app_message message;
  const wy_value* payload;
  wy_app_message_reply_fn reply;
  void* user;
  uint64_t reserved;
} wy_app_message_request_desc;

#define WY_APP_MESSAGE_REQUEST_DESC_MIN_SIZE ((uint32_t)sizeof(wy_app_message_request_desc))

typedef struct wy_app_message_request_subscription_desc {
  uint32_t struct_size;
  uint32_t flags; /* reserved, must be zero */
  /* 0 subscribes at application level; nonzero must be a registered runtime
   * window. The subscription is removed when the window is unregistered. */
  wy_app_window window;
  wy_app_message message; /* exact ID or WY_APP_MESSAGE_ANY */
  wy_app_message_request_fn callback;
  void* user;
} wy_app_message_request_subscription_desc;

#define WY_APP_MESSAGE_REQUEST_SUBSCRIPTION_DESC_MIN_SIZE \
  ((uint32_t)sizeof(wy_app_message_request_subscription_desc))

WY_API int32_t WY_CALL wy_app_supports(uint64_t feature_bit);
WY_API void WY_CALL wy_app_config_init(wy_app_config* config);

WY_API wy_status WY_CALL wy_app_create(const wy_app_config* config, wy_app** out_app);
WY_API void WY_CALL wy_app_destroy(wy_app* app);
WY_API wy_context* WY_CALL wy_app_context(wy_app* app);
WY_API wy_store* WY_CALL wy_app_store(wy_app* app);
WY_API wy_status WY_CALL wy_app_get_info(wy_app* app, wy_app_info* out);
WY_API wy_status WY_CALL wy_app_get_error(wy_app* app, wy_error* out);
WY_API wy_status WY_CALL wy_app_clear_error(wy_app* app);
WY_API void WY_CALL wy_app_request_frame(wy_app* app);

/* Task posting is thread-safe. Pumping and cancellation of a running task are
 * owner-thread operations. Cancellation of a queued task is immediate and
 * idempotent; a task that is already running returns WY_ERR_BUSY. An immediate
 * task posted from another thread also wakes an owner blocked in
 * wy_context_wait_idle; callbacks still run only on the owner-thread pump.
 * wy_app_post_task_for_window is also thread-safe, but the window must still be
 * registered; the runtime cancels every queued task owned by a window when the
 * window is unregistered. Window unregister returns WY_ERR_BUSY while one of
 * its tasks is running. */
WY_API wy_status WY_CALL wy_app_post_task(wy_app* app, wy_app_task_fn callback, void* user,
                                          wy_app_task* out_task);
WY_API wy_status WY_CALL wy_app_post_task_for_window(wy_app* app, wy_app_window window,
                                                     wy_app_task_fn callback, void* user,
                                                     wy_app_task* out_task);
WY_API wy_status WY_CALL wy_app_cancel_task(wy_app* app, wy_app_task task);
WY_API wy_status WY_CALL wy_app_pump_tasks(wy_app* app, uint32_t max_tasks, uint32_t* out_ran);

/* Owner-thread monotonic clock and delayed tasks. Delays are relative to the
 * clock at post time and never sleep the owner thread; wy_app_pump_tasks runs a
 * delayed task only once the clock reaches its deadline. The default clock is
 * steady_clock. wy_app_set_clock installs a deterministic clock for tests and
 * is rejected with WY_ERR_BUSY while timed tasks are queued. Returning NULL
 * restores the default clock. */
typedef uint64_t(WY_CALL* wy_app_clock_fn)(void* user);
WY_API uint64_t WY_CALL wy_app_now_ns(wy_app* app);
WY_API wy_status WY_CALL wy_app_set_clock(wy_app* app, wy_app_clock_fn now, void* user);
/* `window`/`page` own the delayed task for teardown; pass 0 for app scope.
 * wy_app_post_task_after is owner-thread confined like the clock; the
 * callback still runs only from wy_app_pump_tasks on the owner thread. */
WY_API wy_status WY_CALL wy_app_post_task_after(wy_app* app, wy_app_window window,
                                                uint64_t delay_ns, wy_app_task_fn callback,
                                                void* user, wy_app_task* out_task);
/* Posts an owner-thread page-scoped task (delay_ns == 0 queues immediately).
 * Page deactivation/disposal cancels queued page tasks; disposal returns
 * WY_ERR_BUSY while a page-owned task is running. Page-scoped AppStore slices
 * owned by the page are destroyed with the page. */
WY_API wy_status WY_CALL wy_app_post_task_for_page(wy_app* app, wy_app_page page, uint64_t delay_ns,
                                                   wy_app_task_fn callback, void* user,
                                                   wy_app_task* out_task);

/* Runtime window registry. These calls are owner-thread confined. The runtime
 * records application-native window association but never creates or destroys
 * a wy_window; the existing GUI window API remains authoritative. */
WY_API wy_status WY_CALL wy_app_window_register(wy_app* app, const wy_app_window_desc* desc,
                                                wy_app_window* out_window);
/* Disposes the window's pages, cancels its queued window-owned tasks, destroys
 * window-scoped AppStore slices owned by it, removes its message/request
 * subscriptions and cancels requests it owns. The associated native window is
 * not destroyed. Returns WY_ERR_BUSY while registered child windows exist, a
 * window-owned task is running, or a store transaction/notification is active.
 * Returns WY_ERR_DENIED when the active page guard rejects the close. */
WY_API wy_status WY_CALL wy_app_window_unregister(wy_app* app, wy_app_window window);
WY_API wy_status WY_CALL wy_app_window_get_info(wy_app* app, wy_app_window window,
                                                wy_app_window_info* out);
WY_API wy_status WY_CALL wy_app_window_count(wy_app* app, uint32_t* out_count);
WY_API wy_status WY_CALL wy_app_window_at(wy_app* app, uint32_t index, wy_app_window* out_window);
/* Attaches or detaches the application-owned framework window. Changing the
 * association while the window has pages returns WY_ERR_BUSY. */
WY_API wy_status WY_CALL wy_app_window_set_native(wy_app* app, wy_app_window window,
                                                  wy_window* native_window);
/* Reparents and optionally changes the modal flag. Cycle and parent existence
 * are validated. Pass parent 0 with modal 0 to make the window top-level. */
WY_API wy_status WY_CALL wy_app_window_set_parent(wy_app* app, wy_app_window window,
                                                  wy_app_window parent, uint32_t modal);
/* Runtime focus/close requests. With an associated native window the request is
 * forwarded to wy_window_focus/wy_window_request_close; without one the
 * runtime updates its own lifecycle metadata and returns WY_OK. */
WY_API wy_status WY_CALL wy_app_window_request_focus(wy_app* app, wy_app_window window);
WY_API wy_status WY_CALL wy_app_window_request_close(wy_app* app, wy_app_window window);
WY_API wy_status WY_CALL wy_app_window_cancel_close(wy_app* app, wy_app_window window);
/* Re-applies the runtime parent/modal metadata to an associated native window
 * through the documented application-owned forwarding boundary
 * (wy_window_set_parent / wy_window_set_modal). The runtime never creates,
 * destroys or reparents native windows on its own. Register/set_parent/
 * set_native also forward best-effort when both endpoints have associated
 * native windows; this explicit call returns the core status and reports a
 * missing native parent or native association as WY_ERR_INVALID_STATE.
 * Repeating a call for the already-applied runtime metadata is an idempotent
 * no-op. */
WY_API wy_status WY_CALL wy_app_window_sync_native(wy_app* app, wy_app_window window);

/* Typed in-process message bus. Message IDs are application-stable nonzero
 * values. Payloads are copied into an ordered queue and delivered only by
 * wy_app_pump_messages on the owner thread. WY_VALUE_HANDLE and
 * WY_VALUE_POINTER payloads are rejected: component/native handles are not an
 * implicit transport. Broadcast delivery is evaluated against the live
 * subscription set at pump time; a window's subscriptions are removed when the
 * window is unregistered.
 *
 * Requests use a correlation handle and the same ordered queue. A request is
 * never delivered to ordinary subscriptions and a reply is never delivered to
 * the bus. Requests complete with WY_ERR_NOT_FOUND when no request handler is
 * live at delivery time, and with WY_ERR_CANCELED when the target window
 * closes first. Closing the requester window or destroying the app cancels
 * pending requests without a reply callback. */
WY_API wy_status WY_CALL wy_app_message_send(wy_app* app, wy_app_window sender,
                                             wy_app_window target, wy_app_message message,
                                             const wy_value* payload);
WY_API wy_status WY_CALL wy_app_message_broadcast(wy_app* app, wy_app_window sender,
                                                  wy_app_message message, const wy_value* payload);
WY_API wy_status WY_CALL wy_app_message_subscribe(wy_app* app,
                                                  const wy_app_message_subscription_desc* desc,
                                                  wy_app_message_subscription* out_subscription);
WY_API wy_status WY_CALL wy_app_message_unsubscribe(wy_app* app,
                                                    wy_app_message_subscription subscription);
/* Processes at most max_messages queued messages; 0 processes none. Requests
 * and replies occupy queue slots too; out_delivered counts every processed
 * record. */
WY_API wy_status WY_CALL wy_app_pump_messages(wy_app* app, uint32_t max_messages,
                                              uint32_t* out_delivered);

WY_API wy_status WY_CALL wy_app_message_request(wy_app* app,
                                                const wy_app_message_request_desc* desc,
                                                wy_app_request* out_request);
/* Sends exactly one reply for a pending request. Duplicate replies return
 * WY_ERR_INVALID_STATE; an unknown/canceled request returns
 * WY_ERR_INVALID_HANDLE. */
WY_API wy_status WY_CALL wy_app_message_reply(wy_app* app, wy_app_request request, wy_status status,
                                              const wy_value* payload);
/* Cancels a pending request without a reply callback. Repeated cancellation
 * while pending returns WY_ERR_INVALID_HANDLE (the request is already gone); a
 * request with a queued reply returns WY_ERR_INVALID_STATE. */
WY_API wy_status WY_CALL wy_app_message_cancel_request(wy_app* app, wy_app_request request);
WY_API wy_status WY_CALL
wy_app_message_subscribe_requests(wy_app* app, const wy_app_message_request_subscription_desc* desc,
                                  wy_app_message_subscription* out_subscription);

WY_API wy_status WY_CALL wy_store_slice_create(wy_store* store, const wy_store_slice_desc* desc,
                                               wy_store_slice* out_slice);
WY_API wy_status WY_CALL wy_store_slice_destroy(wy_store* store, wy_store_slice slice);
WY_API wy_status WY_CALL wy_store_set(wy_store* store, wy_store_slice slice, uint64_t key,
                                      const wy_value* value);
WY_API wy_status WY_CALL wy_store_remove(wy_store* store, wy_store_slice slice, uint64_t key);
WY_API wy_status WY_CALL wy_store_get(wy_store* store, wy_store_slice slice, uint64_t key,
                                      wy_value* out);
WY_API wy_status WY_CALL wy_store_contains(wy_store* store, wy_store_slice slice, uint64_t key,
                                           uint8_t* out_contains);
WY_API wy_status WY_CALL wy_store_transaction_begin(wy_store* store,
                                                    wy_store_transaction* out_transaction);
WY_API wy_status WY_CALL wy_store_transaction_commit(wy_store* store,
                                                     wy_store_transaction transaction);
WY_API wy_status WY_CALL wy_store_transaction_rollback(wy_store* store,
                                                       wy_store_transaction transaction);
WY_API wy_status WY_CALL wy_store_subscribe(wy_store* store, wy_store_slice slice, uint64_t key,
                                            wy_store_change_fn callback, void* user,
                                            wy_store_subscription* out_subscription);
WY_API wy_status WY_CALL wy_store_unsubscribe(wy_store* store, wy_store_subscription subscription);

WY_API wy_status WY_CALL wy_selector_create(wy_store* store, const wy_selector_desc* desc,
                                            wy_selector* out_selector);
WY_API wy_status WY_CALL wy_selector_destroy(wy_store* store, wy_selector selector);
WY_API wy_status WY_CALL wy_selector_get(wy_store* store, wy_selector selector, wy_value* out);
WY_API wy_status WY_CALL wy_selector_subscribe(wy_store* store, wy_selector selector,
                                               wy_selector_change_fn callback, void* user,
                                               wy_selector_subscription* out_subscription);
WY_API wy_status WY_CALL wy_selector_unsubscribe(wy_store* store,
                                                 wy_selector_subscription subscription);

WY_API wy_status WY_CALL wy_store_bind(wy_store* store, const wy_store_binding_desc* desc,
                                       wy_binding* out_binding);
WY_API wy_status WY_CALL wy_store_unbind(wy_store* store, wy_binding binding);

/* Application component definitions and instances. Definitions are immutable
 * while instances exist. Instances own their builder root, slots, local state,
 * effects and keyed child instances. Component instance create/build and all
 * mutation APIs are owner-thread confined. */
WY_API wy_status WY_CALL wy_app_component_def_register(wy_app* app,
                                                       const wy_app_component_def_desc* desc,
                                                       wy_app_component_def* out_definition);
WY_API wy_status WY_CALL wy_app_component_def_unregister(wy_app* app,
                                                         wy_app_component_def definition);
WY_API wy_status WY_CALL wy_app_component_create(wy_app* app,
                                                 const wy_app_component_instance_desc* desc,
                                                 wy_app_component_instance* out_instance);
WY_API wy_status WY_CALL wy_app_component_destroy(wy_app* app, wy_app_component_instance instance);
WY_API wy_status WY_CALL wy_app_component_set_props(wy_app* app, wy_app_component_instance instance,
                                                    const wy_app_value* props, uint32_t prop_count);
WY_API wy_status WY_CALL wy_app_component_get_prop(wy_app* app, wy_app_component_instance instance,
                                                   uint64_t key, wy_value* out);
WY_API wy_status WY_CALL wy_app_component_get_props(wy_app* app, wy_app_component_instance instance,
                                                    wy_app_value* out, uint32_t capacity,
                                                    uint32_t* out_count);
WY_API wy_status WY_CALL wy_app_component_set_key(wy_app* app, wy_app_component_instance instance,
                                                  uint64_t key);
WY_API wy_status WY_CALL wy_app_component_find(wy_app* app, wy_app_component_instance parent,
                                               uint64_t key,
                                               wy_app_component_instance* out_instance);
WY_API wy_status WY_CALL wy_app_component_get_state(wy_app* app, wy_app_component_instance instance,
                                                    uint64_t key, wy_value* out);
WY_API wy_status WY_CALL wy_app_component_set_state(wy_app* app, wy_app_component_instance instance,
                                                    uint64_t key, const wy_value* value);
WY_API wy_status WY_CALL wy_app_component_request_rebuild(wy_app* app,
                                                          wy_app_component_instance instance);
WY_API wy_status WY_CALL wy_app_component_get_root(wy_app* app, wy_app_component_instance instance,
                                                   wy_component* out_root);
WY_API wy_status WY_CALL wy_app_component_slot_attach(wy_app* app,
                                                      wy_app_component_instance instance,
                                                      uint64_t slot_key,
                                                      wy_component native_component);
WY_API wy_status WY_CALL wy_app_component_slot_get(wy_app* app, wy_app_component_instance instance,
                                                   uint64_t slot_key,
                                                   wy_component* out_native_component);
WY_API wy_status WY_CALL wy_app_component_slot_detach(wy_app* app,
                                                      wy_app_component_instance instance,
                                                      uint64_t slot_key);
WY_API wy_status WY_CALL wy_app_component_effect_add(wy_app* app,
                                                     wy_app_component_instance instance,
                                                     const wy_app_effect_desc* desc,
                                                     wy_app_effect* out_effect);
WY_API wy_status WY_CALL wy_app_component_effect_remove(wy_app* app,
                                                        wy_app_component_instance instance,
                                                        wy_app_effect effect);
WY_API wy_status WY_CALL wy_app_component_run_effects(wy_app* app,
                                                      wy_app_component_instance instance,
                                                      uint32_t* out_ran);
WY_API wy_status WY_CALL wy_app_component_set_error_handler(wy_app* app,
                                                            wy_app_component_instance instance,
                                                            wy_app_component_error_fn callback,
                                                            void* user);
WY_API wy_status WY_CALL wy_app_component_get_error(wy_app* app, wy_app_component_instance instance,
                                                    wy_error* out);

/* Component error boundary. A build failure in the instance or its subtree is
 * caught by the nearest configured ancestor boundary, which renders its
 * fallback tree through the fallback callback and records the original error.
 * Retry re-attempts the original build explicitly; a failing fallback is never
 * retried recursively, nested retries are rejected with WY_ERR_REENTRANT, and
 * max_retries caps attempts when nonzero. */
WY_API wy_status WY_CALL
wy_app_component_set_error_boundary(wy_app* app, wy_app_component_instance instance,
                                    const wy_app_component_error_boundary_desc* desc);
WY_API wy_status WY_CALL wy_app_component_retry(wy_app* app, wy_app_component_instance instance);
WY_API wy_status WY_CALL wy_app_component_get_boundary_info(wy_app* app,
                                                            wy_app_component_instance instance,
                                                            wy_app_boundary_info* out);

/* Component context is explicit ancestor-scoped dependency injection. A
 * definition may declare required context keys before any instance exists; the
 * declaration acts as a typed schema and is immutable while instances exist.
 * Creation fails with WY_ERR_NOT_FOUND when a required key is not provided by
 * the instance or an ancestor instance.
 *
 * Context values are provider-local and inherited by descendant instances.
 * Changing a value rebuilds only descendant consumers that declare that key and
 * whose definition update policy is WY_APP_COMPONENT_UPDATE_REBUILD; other
 * consumers read the new value on their next manual rebuild. There is no
 * ambient/global context. */
WY_API wy_status WY_CALL wy_app_component_def_require_context(wy_app* app,
                                                              wy_app_component_def definition,
                                                              const wy_store_field_desc* context,
                                                              uint32_t context_count);
WY_API wy_status WY_CALL wy_app_component_set_context(wy_app* app,
                                                      wy_app_component_instance instance,
                                                      uint64_t key, const wy_value* value);
WY_API wy_status WY_CALL wy_app_component_get_context(wy_app* app,
                                                      wy_app_component_instance instance,
                                                      uint64_t key, wy_value* out);

/* Reconciles the parent's keyed child collection in one deterministic call.
 * Retained keys keep their instance ID, local state and effects; new keys
 * create children in request order; keys absent from the request are destroyed
 * after cleanup. Unkeyed children are not touched. Duplicate keys, a definition
 * change for a retained key, or invalid props reject the call before mutation.
 * A build failure destroys only the newly created children and leaves removals
 * pending. Context requirements are validated like wy_app_component_create. */
WY_API wy_status WY_CALL wy_app_component_reconcile_children(
    wy_app* app, wy_app_component_instance parent, const wy_app_component_child_desc* children,
    uint32_t child_count);

WY_API wy_status WY_CALL wy_app_route_register(wy_app* app, const wy_app_route_desc* desc,
                                               wy_app_route* out_route);
WY_API wy_status WY_CALL wy_app_route_unregister(wy_app* app, wy_app_route route);
WY_API wy_status WY_CALL wy_app_router_navigate(wy_app* app, wy_app_route route,
                                                const wy_app_value* params, uint32_t param_count);
WY_API wy_status WY_CALL wy_app_router_navigate_path(wy_app* app, wy_str path,
                                                     const wy_app_value* params,
                                                     uint32_t param_count);
WY_API wy_status WY_CALL wy_app_router_replace(wy_app* app, wy_app_route route,
                                               const wy_app_value* params, uint32_t param_count);
WY_API wy_status WY_CALL wy_app_router_push_modal(wy_app* app, wy_app_route route,
                                                  const wy_app_value* params, uint32_t param_count);
WY_API wy_status WY_CALL wy_app_router_pop_modal(wy_app* app);
WY_API wy_status WY_CALL wy_app_router_back(wy_app* app);
WY_API wy_status WY_CALL wy_app_router_forward(wy_app* app);
WY_API wy_status WY_CALL wy_app_router_current(wy_app* app, wy_app_page* out_page,
                                               wy_app_route* out_route);
WY_API wy_status WY_CALL wy_app_router_stack_size(wy_app* app, uint32_t* out_size);
WY_API wy_status WY_CALL wy_app_router_stack_at(wy_app* app, uint32_t index, wy_app_page* out_page,
                                                wy_app_route* out_route);

/* Per-window navigation variants. A `window` argument of 0 addresses the
 * legacy app-level stack used by the calls above, so existing behavior remains
 * backward compatible. A nonzero target must be a registered runtime window.
 * Each target has an independent history and modal stack; guards, lifecycle
 * callbacks and page disposal keep their existing semantics. */
WY_API wy_status WY_CALL wy_app_window_router_navigate(wy_app* app, wy_app_window window,
                                                       wy_app_route route,
                                                       const wy_app_value* params,
                                                       uint32_t param_count);
WY_API wy_status WY_CALL wy_app_window_router_navigate_path(wy_app* app, wy_app_window window,
                                                            wy_str path, const wy_app_value* params,
                                                            uint32_t param_count);
WY_API wy_status WY_CALL wy_app_window_router_replace(wy_app* app, wy_app_window window,
                                                      wy_app_route route,
                                                      const wy_app_value* params,
                                                      uint32_t param_count);
WY_API wy_status WY_CALL wy_app_window_router_push_modal(wy_app* app, wy_app_window window,
                                                         wy_app_route route,
                                                         const wy_app_value* params,
                                                         uint32_t param_count);
WY_API wy_status WY_CALL wy_app_window_router_pop_modal(wy_app* app, wy_app_window window);
WY_API wy_status WY_CALL wy_app_window_router_back(wy_app* app, wy_app_window window);
WY_API wy_status WY_CALL wy_app_window_router_forward(wy_app* app, wy_app_window window);
WY_API wy_status WY_CALL wy_app_window_router_current(wy_app* app, wy_app_window window,
                                                      wy_app_page* out_page,
                                                      wy_app_route* out_route);
WY_API wy_status WY_CALL wy_app_window_router_stack_size(wy_app* app, wy_app_window window,
                                                         uint32_t* out_size);
WY_API wy_status WY_CALL wy_app_window_router_stack_at(wy_app* app, wy_app_window window,
                                                       uint32_t index, wy_app_page* out_page,
                                                       wy_app_route* out_route);

/* Replaces an app-level (window 0) or window navigation stack from explicit
 * entries. All entries are validated before the current stack is touched: the
 * route must be registered, params must satisfy the route schema, and
 * active_index must address an entry unless count is zero. The current active
 * page's can_leave guard runs before replacement.
 *
 * Only the active entry is built eagerly. Inactive entries keep their route and
 * parameters with no native root; back/forward builds them on demand. RETAIN
 * cache pages reuse the root after their first activation; NONE pages rebuild
 * on every activation. A build failure clears the restored stack instead of
 * leaving a partially applied history. */
WY_API wy_status WY_CALL wy_app_router_restore(wy_app* app, const wy_app_route_entry* entries,
                                               uint32_t count, uint32_t active_index);
WY_API wy_status WY_CALL wy_app_window_router_restore(wy_app* app, wy_app_window window,
                                                      const wy_app_route_entry* entries,
                                                      uint32_t count, uint32_t active_index);

WY_API wy_status WY_CALL wy_app_page_get_root(wy_app* app, wy_app_page page,
                                              wy_component* out_root);
WY_API wy_status WY_CALL wy_app_page_get_route(wy_app* app, wy_app_page page,
                                               wy_app_route* out_route);
WY_API wy_status WY_CALL wy_app_page_get_param(wy_app* app, wy_app_page page, uint64_t key,
                                               wy_value* out);
WY_API wy_status WY_CALL wy_app_page_get_window(wy_app* app, wy_app_page page,
                                                wy_app_window* out_window);

/* Page loader registration/control. Registration is immutable while a live
 * page references the route. Each activation starts a fresh attempt; leave,
 * replace, disposal, window close and app destroy cancel the active load. The
 * completion call is the deterministic owner-thread completion hook; stale or
 * canceled load handles return WY_ERR_INVALID_HANDLE and change nothing. */
WY_API wy_status WY_CALL wy_app_route_set_loader(wy_app* app, wy_app_route route,
                                                 const wy_app_page_loader_desc* desc);
WY_API wy_status WY_CALL wy_app_page_load_complete(wy_app* app, wy_app_page_load load,
                                                   wy_status status, const wy_value* value);
WY_API wy_status WY_CALL wy_app_page_load_retry(wy_app* app, wy_app_page page,
                                                wy_app_page_load* out_load);
WY_API wy_status WY_CALL wy_app_page_get_load_state(wy_app* app, wy_app_page page,
                                                    wy_app_page_load_info* out);

/* Page error boundary. A route build failure renders the configured fallback
 * tree and keeps the page routable; wy_app_page_retry attempts the original
 * route build again. Fallback is never retried recursively and retry calls are
 * capped by max_retries when nonzero. */
WY_API wy_status WY_CALL wy_app_route_set_error_boundary(
    wy_app* app, wy_app_route route, const wy_app_page_error_boundary_desc* desc);
WY_API wy_status WY_CALL wy_app_page_retry(wy_app* app, wy_app_page page);
WY_API wy_status WY_CALL wy_app_page_get_boundary_info(wy_app* app, wy_app_page page,
                                                       wy_app_boundary_info* out);

/* Page focus and scroll-position capture/restore. Capture reads the live page
 * subtree (focused component, scrollable List/ScrollArea offsets and max
 * offsets) keyed by the component debug name or structural path; no pixel
 * values are synthesized. Leave captures automatically and activation restores
 * for active, retained and cached/rebuildable pages. The explicit calls expose
 * the same operation to the application. */
WY_API wy_status WY_CALL wy_app_page_capture_view_state(wy_app* app, wy_app_page page);
WY_API wy_status WY_CALL wy_app_page_restore_view_state(wy_app* app, wy_app_page page);
WY_API wy_status WY_CALL wy_app_page_get_view_state(wy_app* app, wy_app_page page,
                                                    wy_app_page_view_state* out);
WY_API wy_status WY_CALL wy_app_page_get_scroll_state(wy_app* app, wy_app_page page, uint32_t index,
                                                      wy_app_page_scroll_state* out);

#ifdef __cplusplus
} /* extern "C" */
#endif
