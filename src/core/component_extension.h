// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <string_view>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace wenyi {

struct ComponentData;
struct DebugEvent;

// Private extension hook table for built-in component types whose
// implementation lives outside src/core (View3D type 26, Term type 27 and
// MediaView type 29). Core calls these hooks only for components whose
// ComponentData carries the matching table, so existing component paths are
// unchanged.
struct ComponentExtensionOps {
  wy_status (*create)(wy_context* ctx, wy_node host, ComponentData& data,
                      std::string_view operation);
  void (*destroy)(void* state);
  bool (*set_property)(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                       const wy_value& value, std::string_view operation, wy_status* out_status);
  bool (*get_property)(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                       wy_value* out, std::string_view operation, wy_status* out_status);
  bool (*reset_property)(wy_context* ctx, wy_node host, ComponentData& data, uint32_t prop,
                         std::string_view operation, wy_status* out_status);
  bool (*invoke)(wy_context* ctx, wy_node host, ComponentData& data, uint32_t action,
                 const wy_value* args, uint32_t argc, wy_value* result, wy_status* out_status);
  bool (*query)(wy_context* ctx, wy_node host, ComponentData& data, uint32_t query,
                const wy_value* args, uint32_t argc, wy_query_fn fn, void* user,
                wy_status* out_status);
  void (*sync_layout)(wy_context* ctx, wy_node host, ComponentData& data);
  bool (*pointer_event)(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event,
                        bool* out_capture);
  bool (*wheel_event)(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event);
  bool (*key_event)(wy_context* ctx, wy_node host, ComponentData& data, const DebugEvent& event);
  bool (*text_input)(wy_context* ctx, wy_node host, ComponentData& data, std::string_view text);
  bool (*text_editing)(wy_context* ctx, wy_node host, ComponentData& data, std::string_view text);
  bool (*text_candidates)(wy_context* ctx, wy_node host, ComponentData& data,
                          int32_t candidate_count, int32_t selected_candidate);
  void (*focus_event)(wy_context* ctx, wy_node host, ComponentData& data, bool focused);
  void (*a11y_action)(wy_context* ctx, wy_node host, ComponentData& data, int32_t action,
                      float value);
  bool (*has_motion)(wy_context* ctx, wy_node host, ComponentData& data);
  void (*advance)(wy_context* ctx, wy_node host, ComponentData& data, double dt);
  void (*measure_ime)(wy_context* ctx, wy_node host, ComponentData& data);
  /* Additive pre-destroy resource release while the owning context and its
   * resource stores are still alive. MediaView releases its frame texture
   * here; component destruction without this hook continues to use destroy. */
  void (*release_resources)(wy_context* ctx, ComponentData& data);
};

// Defined in term/src/term_component.cpp. Core references this symbol so the
// term object files are retained by static archives and initialized on first
// use without static-initialization ordering.
const ComponentExtensionOps* TermComponentExtensionOps();

// Defined in view3d/src/view3d_component.cpp. Core references this symbol so
// the View3D object files are retained by static archives.
const ComponentExtensionOps* View3DComponentExtensionOps();

// Defined in media/src/media_component.cpp. Core references this symbol so
// the MediaView object files are retained by static archives.
const ComponentExtensionOps* MediaViewComponentExtensionOps();

inline const ComponentExtensionOps* ComponentExtensionFor(uint32_t type_id) {
  if (type_id == WY_TYPE_VIEW3D) {
    return View3DComponentExtensionOps();
  }
  if (type_id == WY_TYPE_TERM) {
    return TermComponentExtensionOps();
  }
  return type_id == WY_TYPE_MEDIA_VIEW ? MediaViewComponentExtensionOps() : nullptr;
}

}  // namespace wenyi
