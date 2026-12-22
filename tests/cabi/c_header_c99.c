/* SPDX-FileCopyrightText: 2026 dingtongbin */
/* SPDX-License-Identifier: Apache-2.0 */
/* Compile-only C99 consumer of the component ABI and its inline wrappers. */
#include <stdint.h>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_3d.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"
#include "wenyi/wenyi_media_core.h"

static wy_status use_component_api(wy_context* ctx, wy_component parent) {
  wy_component_desc desc = wy_component_desc_zero();
  wy_component view3d = 0;
  wy_component media = 0;
  wy_component button = 0;
  wy_component input = 0;
  wy_component text = 0;
  wy_component list = 0;
  wy_component scope = 0;
  wy_str label = {0, 0, NULL};
  wy_value value = wy_value_f64(0.5);
  wy_value color = wy_value_color(((wy_color){1, 2, 3, 4}));
  wy_insets padding = {1.0f, 2.0f, 3.0f, 4.0f};
  wy_subscription subscription = 0;
  wy_data_provider provider = {0, 0, NULL, NULL, NULL, NULL, {0, 0}, NULL};
  wy_animation animation = 0;
  wy_animation_key key = wy_animation_key_zero();
  wy_animation_desc animation_desc = wy_animation_desc_zero();
  wy_animation_key keys[2];
  wy_animation_info animation_info = {0, 0, 0, 0, 0, 0, {0, 0}};

  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = parent;
  if (wy_component_create(ctx, &desc, &button) != WY_OK) {
    return WY_ERR_INVALID_STATE;
  }
  if (wy_button_set_label(ctx, button, "OK", 2) != WY_OK) {
    return WY_ERR_INVALID_STATE;
  }
  (void)wy_button_get_label(ctx, button, &label);
  (void)wy_component_set(ctx, button, WY_PROP_OPACITY, &value);
  (void)wy_button_on_activated(ctx, button, NULL, NULL, &subscription);
  (void)wy_input_create(ctx, parent, "hint", &input);
  (void)wy_text_component_create(ctx, parent, "text", &text);
  (void)wy_component_invoke_activate(ctx, button);
  (void)wy_component_view3d_create(ctx, parent, &view3d);
  (void)wy_component_view3d_clear_instances(ctx, view3d);
  (void)wy_component_view3d_repaint(ctx, view3d);
  (void)wy_component_view3d_get_caps(ctx, view3d, NULL);
  (void)wy_component_media_create(ctx, parent, &media);
  (void)wy_component_media_set_source(ctx, media, "test:video", 10);
  (void)wy_component_media_play(ctx, media);
  (void)wy_component_media_pause(ctx, media);
  (void)wy_component_media_stop(ctx, media);
  (void)wy_component_media_toggle(ctx, media);
  (void)wy_component_media_reload(ctx, media);
  (void)wy_component_media_seek(ctx, media, 1000);
  (void)wy_component_media_seek_relative(ctx, media, -500);
  (void)wy_component_media_set_volume(ctx, media, 0.5);
  (void)wy_component_media_mute(ctx, media, 1);
  (void)wy_component_media_toggle_mute(ctx, media);
  (void)wy_component_media_get_backend(ctx, media, NULL);

  (void)wy_component_create_type(ctx, parent, WY_TYPE_ROW, &scope);
  (void)wy_component_set_insets(ctx, scope, WY_PROP_PADDING, padding);
  (void)wy_component_set_color(ctx, text, WY_PROP_TEXT_COLOR, ((wy_color){9, 9, 9, 255}));
  (void)wy_component_set_handle(ctx, text, WY_PROP_STYLE_SCOPE, scope);
  (void)wy_component_create_type(ctx, parent, WY_TYPE_LIST, &list);
  (void)wy_component_set_data_provider(ctx, list, &provider);
  (void)wy_component_notify_data(ctx, list, 0, UINT32_MAX);

  keys[0] = wy_animation_key_zero();
  keys[0].prop = WY_PROP_OPACITY;
  keys[0].time = 0.0;
  keys[0].value = wy_value_f64(1.0);
  keys[1] = key;
  keys[1].prop = WY_PROP_OPACITY;
  keys[1].time = 1.0;
  keys[1].value = wy_value_f64(0.25);
  animation_desc.target = button;
  animation_desc.keys = keys;
  animation_desc.key_count = 2;
  animation_desc.duration_ms = 100;
  (void)wy_animation_create(ctx, &animation_desc, &animation);
  (void)wy_animation_play(ctx, animation);
  (void)wy_animation_get_info(ctx, animation, &animation_info);
  (void)wy_animation_destroy(ctx, animation);

  (void)wy_component_destroy(ctx, button);
  (void)wy_component_destroy(ctx, input);
  (void)wy_component_destroy(ctx, text);
  (void)wy_component_destroy(ctx, scope);
  (void)wy_component_destroy(ctx, list);
  (void)wy_component_destroy(ctx, view3d);
  (void)wy_component_destroy(ctx, media);
  (void)color;
  return WY_OK;
}

int main(void) {
  wy_app_config config = {0};
  wy_app_info info = {0};
  wy_app_value app_value = {0};
  wy_app_slot_def slot = {0};
  wy_app_component_build_context build_context = {0};
  wy_app_component_def_desc component_def = {0};
  wy_app_component_instance_desc component_instance = {0};
  wy_app_effect_desc effect = {0};
  wy_app_window_desc window_desc = {0};
  wy_app_window_info window_info = {0};
  wy_app_message_subscription_desc message_subscription = {0};
  wy_app_page_loader_desc loader_desc = {0};
  wy_app_page_load_info load_info = {0};
  wy_app_page_error_boundary_desc page_boundary = {0};
  wy_app_component_error_boundary_desc component_boundary = {0};
  wy_app_boundary_info boundary_info = {0};
  wy_app_page_view_state view_state = {0};
  wy_app_page_scroll_state scroll_state = {0};
  wy_app_component_def definition = 0;
  wy_app_component_instance instance = 0;
  wy_app_window window = 0;
  wy_app_message_subscription subscription = 0;
  wy_app_page_load load = 0;
  wy_app_task task = 0;
  wy_automation_query_desc automation_query = {0};
  struct wy_app* diagnostics_app = NULL;
  (void)app_value;
  (void)build_context;
  (void)component_instance;
  (void)effect;
  (void)instance;
  (void)use_component_api;
  automation_query.struct_size = WY_AUTOMATION_QUERY_DESC_MIN_SIZE;
  if (WY_AUTOMATION_QUERY_DESC_MIN_SIZE != sizeof(wy_automation_query_desc)) {
    return 1;
  }
  if (wy_version() != WY_VERSION_PACKED) {
    return 1;
  }
  if (wy3d_version() != WY3D_VERSION_PACKED) {
    return 1;
  }
  if (WY_MEDIA_CORE_ABI_VERSION != 1u) {
    return 1;
  }
  {
    wy_camera camera = {0};
    wy_mesh_desc mesh = {0};
    wy_material_desc material = {0};
    wy_instance_desc instance = {0};
    wy_view3d_desc view3d = {0};
    wy3d_camera_init(&camera);
    wy3d_mesh_desc_init(&mesh);
    wy3d_material_desc_init(&material);
    wy3d_instance_desc_init(&instance);
    wy3d_view3d_desc_init(&view3d, sizeof(view3d));
    if (camera.struct_size != sizeof(camera) || mesh.struct_size != sizeof(mesh) ||
        material.struct_size != sizeof(material) ||
        instance.struct_size != sizeof(instance) ||
        view3d.struct_size != sizeof(view3d)) {
      return 1;
    }
  }
  if (wy_diagnostics_schema_version() != WY_DIAGNOSTICS_SCHEMA_VERSION) {
    return 1;
  }
  if (wy_context_snapshot_json(NULL, WY_DIAG_CORE_SCENE, 0, NULL) !=
      WY_ERR_INVALID_ARGUMENT) {
    return 1;
  }
  if (wy_context_automation_query_json(NULL, &automation_query, NULL) !=
      WY_ERR_INVALID_ARGUMENT) {
    return 1;
  }
  if (wy_app_snapshot_json(diagnostics_app, WY_DIAG_RUNTIME_STORES, NULL) !=
      WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  wy_diag_crash_info crash_info = {0};
  crash_info.struct_size = WY_DIAG_CRASH_INFO_MIN_SIZE;
  if (WY_DIAG_CRASH_INFO_MIN_SIZE != sizeof(wy_diag_crash_info)) {
    return 1;
  }
  if (wy_app_snapshot_json_ex(diagnostics_app, WY_DIAG_RUNTIME_STORES, 0, NULL) !=
      WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_diagnostics_set_redaction_mode(NULL, WY_DIAG_REDACTION_DEFAULT) !=
      WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_diagnostics_get_redaction_mode(NULL, NULL) != WY_ERR_INVALID_ARGUMENT) {
    return 1;
  }
  if (wy_diagnostics_set_value_sensitivity(NULL, WY_DIAG_SENSITIVE_STORE_FIELD,
                                           1, 1, 1) != WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_diagnostics_install_crash_handler(NULL, 0) != WY_ERR_INVALID_ARGUMENT) {
    return 1;
  }
  if (wy_diagnostics_crash_context_json(NULL, NULL) != WY_ERR_INVALID_ARGUMENT) {
    return 1;
  }
#if defined(_WIN32)
  if (wy_diagnostics_uninstall_crash_handler() != WY_OK) {
    return 1;
  }
#else
  if (wy_diagnostics_uninstall_crash_handler() != WY_ERR_UNSUPPORTED) {
    return 1;
  }
#endif
  (void)crash_info;
  if (wy_context_wait_for(NULL, WY_DIAG_WAIT_LAYOUT, 0) != WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_wait_for(diagnostics_app, WY_DIAG_WAIT_SETTLED, NULL, NULL, 0) !=
      WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  wy_app_config_init(&config);
  if (config.struct_size != WY_APP_CONFIG_MIN_SIZE) {
    return 1;
  }
  if (wy_app_supports(WY_APP_FEATURE_STORE) != 1) {
    return 1;
  }
  if (wy_app_supports(WY_APP_FEATURE_COMPONENTS) != 1) {
    return 1;
  }
  if (wy_app_supports(WY_APP_FEATURE_WINDOWS) != 1 ||
      wy_app_supports(WY_APP_FEATURE_MESSAGES) != 1 ||
      wy_app_supports(WY_APP_FEATURE_WINDOW_ROUTER) != 1) {
    return 1;
  }
  slot.struct_size = WY_APP_SLOT_DEF_MIN_SIZE;
  (void)slot;
  component_def.struct_size = WY_APP_COMPONENT_DEF_DESC_MIN_SIZE;
  component_instance.struct_size = WY_APP_COMPONENT_INSTANCE_DESC_MIN_SIZE;
  effect.struct_size = WY_APP_EFFECT_DESC_MIN_SIZE;
  window_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  window_info.struct_size = WY_APP_WINDOW_INFO_MIN_SIZE;
  message_subscription.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  message_subscription.message = 1;
  loader_desc.struct_size = WY_APP_PAGE_LOADER_DESC_MIN_SIZE;
  load_info.struct_size = WY_APP_PAGE_LOAD_INFO_MIN_SIZE;
  page_boundary.struct_size = WY_APP_PAGE_ERROR_BOUNDARY_DESC_MIN_SIZE;
  component_boundary.struct_size =
      WY_APP_COMPONENT_ERROR_BOUNDARY_DESC_MIN_SIZE;
  boundary_info.struct_size = WY_APP_BOUNDARY_INFO_MIN_SIZE;
  view_state.struct_size = WY_APP_PAGE_VIEW_STATE_MIN_SIZE;
  scroll_state.struct_size = WY_APP_PAGE_SCROLL_STATE_MIN_SIZE;
  if (wy_app_window_register(NULL, &window_desc, &window) != WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_window_sync_native(NULL, 1) != WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_message_subscribe(NULL, &message_subscription, &subscription) !=
      WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_component_def_register(NULL, &component_def, &definition) !=
      WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_set_clock(NULL, NULL, NULL) != WY_ERR_INVALID_HANDLE ||
      wy_app_post_task_after(NULL, 0, 1, NULL, NULL, &task) !=
          WY_ERR_INVALID_HANDLE ||
      wy_app_post_task_for_page(NULL, 1, 0, NULL, NULL, &task) !=
          WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_route_set_loader(NULL, 1, &loader_desc) != WY_ERR_INVALID_HANDLE ||
      wy_app_page_load_complete(NULL, load, WY_OK, NULL) !=
          WY_ERR_INVALID_HANDLE ||
      wy_app_page_load_retry(NULL, 1, &load) != WY_ERR_INVALID_HANDLE ||
      wy_app_page_get_load_state(NULL, 1, &load_info) != WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_component_set_error_boundary(NULL, 1, &component_boundary) !=
          WY_ERR_INVALID_HANDLE ||
      wy_app_component_retry(NULL, 1) != WY_ERR_INVALID_HANDLE ||
      wy_app_component_get_boundary_info(NULL, 1, &boundary_info) !=
          WY_ERR_INVALID_HANDLE ||
      wy_app_route_set_error_boundary(NULL, 1, &page_boundary) !=
          WY_ERR_INVALID_HANDLE ||
      wy_app_page_retry(NULL, 1) != WY_ERR_INVALID_HANDLE ||
      wy_app_page_get_boundary_info(NULL, 1, &boundary_info) !=
          WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_page_capture_view_state(NULL, 1) != WY_ERR_INVALID_HANDLE ||
      wy_app_page_restore_view_state(NULL, 1) != WY_ERR_INVALID_HANDLE ||
      wy_app_page_get_view_state(NULL, 1, &view_state) != WY_ERR_INVALID_HANDLE ||
      wy_app_page_get_scroll_state(NULL, 1, 0, &scroll_state) !=
          WY_ERR_INVALID_HANDLE) {
    return 1;
  }
  if (wy_app_supports(WY_APP_FEATURE_PAGE_LOADERS) != 1 ||
      wy_app_supports(WY_APP_FEATURE_TIMERS) != 1 ||
      wy_app_supports(WY_APP_FEATURE_PAGE_SCOPES) != 1 ||
      wy_app_supports(WY_APP_FEATURE_PAGE_VIEW_STATE) != 1 ||
      wy_app_supports(WY_APP_FEATURE_ERROR_BOUNDARIES) != 1 ||
      wy_app_supports(WY_APP_FEATURE_SCENE_CONTEXT_BUILDERS) != 1 ||
      wy_app_supports(WY_APP_FEATURE_NATIVE_FORWARDING) != 1 ||
      wy_app_supports(WY_APP_FEATURE_RUNTIME_HISTORY) != 1) {
    return 1;
  }
  if (wy_app_now_ns(NULL) != 0) {
    return 1;
  }
  (void)info;
  (void)window_info;
  (void)loader_desc;
  (void)load_info;
  (void)page_boundary;
  (void)component_boundary;
  (void)boundary_info;
  (void)view_state;
  (void)scroll_state;
  return 0;
}
