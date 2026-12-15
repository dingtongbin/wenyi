// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#if defined(_WIN32)

// The bridge is built into the Windows platform target and linked with
// uiautomationcore, comctl32, ole32, oleaut32 and user32. Framework windows
// attach it through wy_window_set_a11y_enabled(); the public app ABI never
// exposes HWND or any other OS type.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <objbase.h>
#include <windows.h>

#ifndef interface
#define interface struct
#endif

#include <uiautomationclient.h>
#include <uiautomationcore.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

#include "wenyi/wenyi.h"

namespace wenyi {

// Accessibility projection produced by src/core/a11y.cpp. These declarations
// are intentionally duplicated from src/core/internal.h: platform code must not
// include core internals (tools/check_architecture.py), and the definitions are
// private to the core translation unit.
struct A11ySnapshot;
struct A11ySnapshotNode;

std::shared_ptr<const A11ySnapshot> BuildA11ySnapshot(const wy_context* ctx, float origin_x,
                                                      float origin_y);
float A11yContextContentOffsetX(const wy_context* ctx);
float A11yContextContentOffsetY(const wy_context* ctx);
wy_node A11yContextFocused(const wy_context* ctx);

wy_node A11ySnapshotRoot(const A11ySnapshot& snapshot);
size_t A11ySnapshotSize(const A11ySnapshot& snapshot);
const A11ySnapshotNode* A11ySnapshotAt(const A11ySnapshot& snapshot, size_t index);
const A11ySnapshotNode* FindA11ySnapshotNode(const A11ySnapshot& snapshot, wy_node node);

wy_node A11yNodeHandle(const A11ySnapshotNode& node);
wy_node A11yNodeParent(const A11ySnapshotNode& node);
wy_node_kind A11yNodeKind(const A11ySnapshotNode& node);
int32_t A11yNodeRole(const A11ySnapshotNode& node);
uint32_t A11yNodeFlags(const A11ySnapshotNode& node);
std::string_view A11yNodeName(const A11ySnapshotNode& node);
std::string_view A11yNodeDescription(const A11ySnapshotNode& node);
wy_rect A11yNodeBounds(const A11ySnapshotNode& node);
float A11yNodeValue(const A11ySnapshotNode& node);
float A11yNodeMinimum(const A11ySnapshotNode& node);
float A11yNodeMaximum(const A11ySnapshotNode& node);
bool A11yNodeEnabled(const A11ySnapshotNode& node);
bool A11yNodeFocused(const A11ySnapshotNode& node);
bool A11yNodeFocusable(const A11ySnapshotNode& node);
bool A11yNodeVisible(const A11ySnapshotNode& node);
size_t A11yNodeChildCount(const A11ySnapshotNode& node);
const A11ySnapshotNode* A11yNodeChild(const A11ySnapshot& snapshot, const A11ySnapshotNode& node,
                                      size_t index);

}  // namespace wenyi

namespace wenyi::win32 {

// Opaque bridge handle. One bridge is attached to one HWND and one wy_context.
struct A11yBridge;

// Custom messages used to marshal work to the UI thread. The bridge installs a
// window subclass, so the host only needs to keep pumping messages. Shells that
// cannot be subclassed may forward these messages to A11yBridgeHandleMessage.
inline constexpr UINT kA11yActionMessage = WM_APP + 0x51;
inline constexpr UINT kA11ySyncMessage = WM_APP + 0x52;

// Attaches a UIA provider to `hwnd`. Must be called on the UI thread; `ctx`
// must stay alive until A11yBridgeDestroy and is only ever touched from that
// thread. Returns nullptr when the window cannot be subclassed or the context
// has no root node.
A11yBridge* A11yBridgeCreate(HWND hwnd, wy_context* ctx);

// Detaches the subclass and releases the caller reference. Must be called on
// the UI thread. Providers still held by a UIA client keep the bridge state
// alive until they are released, but no further context access happens.
void A11yBridgeDestroy(A11yBridge* bridge);

// Rebuilds the immutable accessibility snapshot from the retained tree and
// raises a focus-changed event when the focused node changed. UI thread only.
bool A11yBridgeSync(A11yBridge* bridge);

// Applies actions queued by COM/provider threads through the public C API
// (wy_context_a11y_action). UI thread only.
void A11yBridgeDrainActions(A11yBridge* bridge);

// Handles the bridge-owned window messages. Returns true when the message was
// consumed and `result` holds the value for the window procedure.
bool A11yBridgeHandleMessage(A11yBridge* bridge, HWND hwnd, UINT message, WPARAM wparam,
                             LPARAM lparam, LRESULT* result);

// Explicit event notifications for UI-thread callers. They are no-ops when no
// UIA client is listening or the node is not part of the current snapshot.
void A11yBridgeNotifyFocus(A11yBridge* bridge, wy_node node);
void A11yBridgeNotifyStructure(A11yBridge* bridge, wy_node node, int structure_change_type);
void A11yBridgeNotifyProperty(A11yBridge* bridge, wy_node node, PROPERTYID property_id,
                              const VARIANT& old_value, const VARIANT& new_value);

// True when the bridge is still attached to a live window.
bool A11yBridgeIsAttached(const A11yBridge* bridge);

// Deterministic role mapping shared by the provider and the headless test.
int32_t UiaControlTypeForRole(int32_t role, wy_node_kind kind);
bool UiaRoleSupportsInvoke(int32_t role);
bool UiaRoleSupportsToggle(int32_t role);
bool UiaRoleSupportsRangeValue(int32_t role);
// 0 = off, 1 = on, 2 = indeterminate (ToggleState enum values).
int32_t UiaToggleStateForFlags(uint32_t flags);

}  // namespace wenyi::win32

#endif  // defined(_WIN32)
