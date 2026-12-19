// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

#include "adapters/platform_adapter.h"
#include "wenyi/wenyi.h"

struct wy_context;

namespace wenyi {

// Records and dispatches one normalized platform event to the focused/hit node.
// Returns the matching wy_event_type, or -1 when the adapter event has no app
// event counterpart. Input events and window lifecycle events share this path
// so wy_context_poll_events() and wy_window_poll_event() have identical
// dispatch semantics.
int32_t DispatchPlatformEvent(wy_context* ctx, const PlatformEvent& event);

// Converts an IME caret/text rectangle and a caret X offset from scene layout
// coordinates into logical window coordinates. The forward transform is the
// inverse of the pointer mapping: physical = layout * combined render scale +
// letterbox offset, then logical window = physical * logical/pixel. Both helpers
// are used by ApplyPlatformImeArea and by deterministic tests.
PlatformImeRect MapImeRectToWindow(const wy_context& ctx, wy_rect rect);
int32_t MapImeCaretToWindow(const wy_context& ctx, float caret_x);

// True when the focused text role is secure and must not expose composition or
// candidate payloads through the app event surface, dump or replay.
bool FocusedTextInputSecure(const wy_context* ctx);

// Applies the last IME caret area using the current window transform. Called
// after focus gain/restore, resize and DPI changes so the native candidate
// window follows the text caret on every monitor.
void ApplyPlatformImeArea(wy_context* ctx);
// Starts or stops platform text input for the focused text node. Stopping also
// records empty composition/candidate events so transient state is cleared.
void SetPlatformTextInputFocus(wy_context* ctx, bool focused);
// Re-requests platform text input for the already-focused text editor. Used
// when a tap lands on the same field after the OS hid the on-screen keyboard.
void EnsurePlatformTextInputFocus(wy_context* ctx);
// Scrolls the focused text editor's nearest ancestor ScrollArea/List just
// enough to keep it inside the visible content viewport. Returns true when an
// offset changed.
bool RevealFocusedEditorInScroll(wy_context* ctx);
// Emits a pointer-leave for the hovered node and clears hover state. Called on
// window focus loss, minimize, close and pointer-leave events.
void ClearPointerHover(wy_context* ctx);
// Applies the cursor shape of the current hover chain through the platform
// adapter. Used by explicit hover injectors that bypass the transition helper.
void RefreshHoverCursor(wy_context* ctx);

}  // namespace wenyi
