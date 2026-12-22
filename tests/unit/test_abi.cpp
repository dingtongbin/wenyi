// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi.hpp"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_backend.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_platform.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

static_assert(sizeof(wy_node) == sizeof(uint64_t));
static_assert(sizeof(wy_texture) == sizeof(uint64_t));
static_assert(sizeof(wy_mesh) == sizeof(uint64_t));
static_assert(sizeof(wy_material) == sizeof(uint64_t));
static_assert(sizeof(wy_instance) == sizeof(uint64_t));
static_assert(sizeof(wy_font) == sizeof(uint64_t));
static_assert(sizeof(wy_frame_id) == sizeof(uint64_t));

static_assert(std::is_standard_layout_v<wy_color>);
static_assert(std::is_trivially_copyable_v<wy_color>);
static_assert(std::is_standard_layout_v<wy_style>);
static_assert(std::is_trivially_copyable_v<wy_style>);
static_assert(std::is_standard_layout_v<wy_text_style>);
static_assert(std::is_trivially_copyable_v<wy_text_style>);
static_assert(std::is_standard_layout_v<wy_text_caret>);
static_assert(std::is_trivially_copyable_v<wy_text_caret>);
static_assert(offsetof(wy_text_caret, struct_size) == 0);
static_assert(std::is_standard_layout_v<wy_config>);
static_assert(std::is_trivially_copyable_v<wy_config>);
static_assert(std::is_standard_layout_v<wy_info>);
static_assert(std::is_trivially_copyable_v<wy_info>);
static_assert(std::is_standard_layout_v<wy_platform_config>);
static_assert(std::is_trivially_copyable_v<wy_platform_config>);
static_assert(std::is_standard_layout_v<wy_platform_window_desc>);
static_assert(std::is_trivially_copyable_v<wy_platform_window_desc>);
static_assert(std::is_standard_layout_v<wy_window_desc>);
static_assert(std::is_trivially_copyable_v<wy_window_desc>);
static_assert(std::is_standard_layout_v<wy_window_chrome_metrics>);
static_assert(std::is_trivially_copyable_v<wy_window_chrome_metrics>);
static_assert(std::is_standard_layout_v<wy_native_surface>);
static_assert(std::is_trivially_copyable_v<wy_native_surface>);
static_assert(std::is_standard_layout_v<wy_platform_dpi>);
static_assert(std::is_trivially_copyable_v<wy_platform_dpi>);
static_assert(std::is_standard_layout_v<wy_platform_display_info>);
static_assert(std::is_trivially_copyable_v<wy_platform_display_info>);
static_assert(std::is_standard_layout_v<wy_platform_event>);
static_assert(std::is_trivially_copyable_v<wy_platform_event>);
static_assert(std::is_standard_layout_v<wy_backend_config>);
static_assert(std::is_trivially_copyable_v<wy_backend_config>);
static_assert(std::is_standard_layout_v<wy_backend_paint_state>);
static_assert(std::is_trivially_copyable_v<wy_backend_paint_state>);
static_assert(std::is_standard_layout_v<wy_backend_gradient>);
static_assert(std::is_trivially_copyable_v<wy_backend_gradient>);
static_assert(std::is_standard_layout_v<wy_backend_path_verb>);
static_assert(std::is_trivially_copyable_v<wy_backend_path_verb>);
static_assert(std::is_standard_layout_v<wy_backend_rect>);
static_assert(std::is_trivially_copyable_v<wy_backend_rect>);
static_assert(std::is_standard_layout_v<wy_backend_path>);
static_assert(std::is_trivially_copyable_v<wy_backend_path>);
static_assert(std::is_standard_layout_v<wy_backend_image>);
static_assert(std::is_trivially_copyable_v<wy_backend_image>);
static_assert(std::is_standard_layout_v<wy_backend_text>);
static_assert(std::is_trivially_copyable_v<wy_backend_text>);
static_assert(std::is_standard_layout_v<wy_backend_clip>);
static_assert(std::is_trivially_copyable_v<wy_backend_clip>);
static_assert(std::is_standard_layout_v<wy_backend_layer>);
static_assert(std::is_trivially_copyable_v<wy_backend_layer>);
static_assert(std::is_standard_layout_v<wy_backend_instance>);
static_assert(std::is_trivially_copyable_v<wy_backend_instance>);
static_assert(std::is_standard_layout_v<wy_backend_view3d>);
static_assert(std::is_trivially_copyable_v<wy_backend_view3d>);
static_assert(std::is_standard_layout_v<wy_backend_command>);
static_assert(std::is_trivially_copyable_v<wy_backend_command>);
static_assert(std::is_standard_layout_v<wy_backend_texture_info>);
static_assert(std::is_trivially_copyable_v<wy_backend_texture_info>);
static_assert(std::is_standard_layout_v<wy_backend_font_info>);
static_assert(std::is_trivially_copyable_v<wy_backend_font_info>);
static_assert(std::is_standard_layout_v<wy_backend_mesh_info>);
static_assert(std::is_trivially_copyable_v<wy_backend_mesh_info>);
static_assert(std::is_standard_layout_v<wy_backend_material_info>);
static_assert(std::is_trivially_copyable_v<wy_backend_material_info>);
static_assert(std::is_standard_layout_v<wy_backend_resources>);
static_assert(std::is_trivially_copyable_v<wy_backend_resources>);
static_assert(std::is_standard_layout_v<wy_backend_frame>);
static_assert(std::is_trivially_copyable_v<wy_backend_frame>);
static_assert(std::is_standard_layout_v<wy_backend_surface>);
static_assert(std::is_trivially_copyable_v<wy_backend_surface>);
static_assert(std::is_standard_layout_v<wy_platform_adapter>);
static_assert(std::is_trivially_copyable_v<wy_platform_adapter>);
static_assert(std::is_standard_layout_v<wy_render_backend_adapter>);
static_assert(std::is_trivially_copyable_v<wy_render_backend_adapter>);
static_assert(std::is_standard_layout_v<wy_frame_stats>);
static_assert(std::is_trivially_copyable_v<wy_frame_stats>);
static_assert(std::is_standard_layout_v<wy_present_stats>);
static_assert(std::is_trivially_copyable_v<wy_present_stats>);
static_assert(std::is_standard_layout_v<wy_camera>);
static_assert(std::is_trivially_copyable_v<wy_camera>);
static_assert(std::is_standard_layout_v<wy_vertex>);
static_assert(std::is_trivially_copyable_v<wy_vertex>);
static_assert(std::is_standard_layout_v<wy_mesh_desc>);
static_assert(std::is_trivially_copyable_v<wy_mesh_desc>);
static_assert(std::is_standard_layout_v<wy_texture_desc>);
static_assert(std::is_trivially_copyable_v<wy_texture_desc>);
static_assert(std::is_standard_layout_v<wy_material_desc>);
static_assert(std::is_trivially_copyable_v<wy_material_desc>);
static_assert(std::is_standard_layout_v<wy_instance_desc>);
static_assert(std::is_trivially_copyable_v<wy_instance_desc>);
static_assert(std::is_standard_layout_v<wy_view3d_desc>);
static_assert(std::is_trivially_copyable_v<wy_view3d_desc>);
static_assert(std::is_standard_layout_v<wy_canvas_desc>);
static_assert(std::is_trivially_copyable_v<wy_canvas_desc>);
static_assert(std::is_standard_layout_v<wy_stroke>);
static_assert(std::is_trivially_copyable_v<wy_stroke>);
static_assert(std::is_standard_layout_v<wy_gradient_stop>);
static_assert(std::is_trivially_copyable_v<wy_gradient_stop>);
static_assert(std::is_standard_layout_v<wy_gradient>);
static_assert(std::is_trivially_copyable_v<wy_gradient>);
static_assert(std::is_standard_layout_v<wy_insets>);
static_assert(std::is_trivially_copyable_v<wy_insets>);

static_assert(offsetof(wy_style, struct_size) == 0);
static_assert(offsetof(wy_text_style, struct_size) == 0);
static_assert(offsetof(wy_config, struct_size) == 0);
static_assert(offsetof(wy_info, struct_size) == 0);
static_assert(offsetof(wy_frame_stats, struct_size) == 0);
static_assert(offsetof(wy_present_stats, struct_size) == 0);
static_assert(offsetof(wy_camera, struct_size) == 0);
static_assert(offsetof(wy_mesh_desc, struct_size) == 0);
static_assert(offsetof(wy_texture_desc, struct_size) == 0);
static_assert(offsetof(wy_material_desc, struct_size) == 0);
static_assert(offsetof(wy_instance_desc, struct_size) == 0);
static_assert(offsetof(wy_view3d_desc, struct_size) == 0);
static_assert(offsetof(wy_canvas_desc, struct_size) == 0);
static_assert(offsetof(wy_stroke, struct_size) == 0);

static_assert(offsetof(wy_style, width) < offsetof(wy_style, height));
static_assert(offsetof(wy_style, margin) < offsetof(wy_style, padding));
static_assert(offsetof(wy_style, cursor) < offsetof(wy_style, blend_mode));
static_assert(offsetof(wy_style, blend_mode) < offsetof(wy_style, blur_radius));
static_assert(offsetof(wy_style, shadow_color) < offsetof(wy_style, shadow_blur));
static_assert(offsetof(wy_style, shadow_blur) < offsetof(wy_style, border_colors));
static_assert(offsetof(wy_text_style, letter_spacing) < offsetof(wy_text_style, font_family));
static_assert(offsetof(wy_text_style, font_family) < offsetof(wy_text_style, font_weight));
static_assert(offsetof(wy_text_style, font_weight) < offsetof(wy_text_style, font_style));
static_assert(offsetof(wy_style, border_colors) < offsetof(wy_style, shadow_ambient_color));
static_assert(offsetof(wy_style, shadow_ambient_color) <
              offsetof(wy_style, shadow_ambient_offset_x));
static_assert(offsetof(wy_style, shadow_ambient_offset_x) <
              offsetof(wy_style, shadow_ambient_offset_y));
static_assert(offsetof(wy_style, shadow_ambient_offset_y) <
              offsetof(wy_style, shadow_ambient_blur));
static_assert(offsetof(wy_style, shadow_ambient_blur) < offsetof(wy_style, transition_duration_ms));
static_assert(offsetof(wy_style, transition_duration_ms) < offsetof(wy_style, transition_delay_ms));
static_assert(offsetof(wy_style, transition_delay_ms) < offsetof(wy_style, transition_easing));
static_assert(offsetof(wy_style, transition_easing) < offsetof(wy_style, transition_properties));
static_assert(offsetof(wy_style, transition_properties) < offsetof(wy_style, transition_flags));
static_assert(offsetof(wy_gradient, struct_size) == 0);
static_assert(offsetof(wy_gradient, stops) < offsetof(wy_gradient, stop_count));
static_assert(offsetof(wy_config, width) < offsetof(wy_config, height));
static_assert(offsetof(wy_config, renderer) < offsetof(wy_config, present_mode));
static_assert(offsetof(wy_config, max_frames_in_flight) < offsetof(wy_config, font_dir));
static_assert(offsetof(wy_config, font_dir) < offsetof(wy_config, platform_id));
static_assert(offsetof(wy_config, platform_id) < offsetof(wy_config, backend_id));
static_assert(offsetof(wy_config, backend_id) < offsetof(wy_config, output_color_space));
static_assert(offsetof(wy_info, software_fallback) < offsetof(wy_info, platform_id));
static_assert(offsetof(wy_info, platform_id) < offsetof(wy_info, backend_id));
static_assert(offsetof(wy_info, backend_id) < offsetof(wy_info, capabilities));
static_assert(offsetof(wy_info, capabilities) < offsetof(wy_info, output_color_space));
static_assert(offsetof(wy_event, a11y_value) < offsetof(wy_event, candidate_count));
static_assert(offsetof(wy_event, candidate_count) < offsetof(wy_event, selected_candidate));
static_assert(offsetof(wy_event, selected_candidate) < offsetof(wy_event, candidates));
static_assert(offsetof(wy_a11y_info, value_now) < offsetof(wy_a11y_info, input_scope));
static_assert(std::is_standard_layout_v<wy_composite_state>);
static_assert(std::is_trivially_copyable_v<wy_composite_state>);
static_assert(std::is_standard_layout_v<wy_composite_item>);
static_assert(std::is_trivially_copyable_v<wy_composite_item>);
static_assert(offsetof(wy_composite_state, struct_size) == 0);
static_assert(offsetof(wy_composite_state, active_component) <
              offsetof(wy_composite_state, active_key));
static_assert(offsetof(wy_composite_item, struct_size) == 0);
static_assert(offsetof(wy_composite_item, component) < offsetof(wy_composite_item, key));
static_assert(WY_COMPOSITE_STATE_MIN_SIZE == sizeof(wy_composite_state));
static_assert(WY_COMPOSITE_ITEM_MIN_SIZE == sizeof(wy_composite_item));
static_assert(offsetof(wy_frame_stats, tile_cache_misses) <
              offsetof(wy_frame_stats, tile_draw_calls));
static_assert(offsetof(wy_frame_stats, tile_draw_calls) < offsetof(wy_frame_stats, encode_us));
static_assert(offsetof(wy_frame_stats, encode_us) < offsetof(wy_frame_stats, submit_us));
static_assert(offsetof(wy_frame_stats, submit_us) < offsetof(wy_frame_stats, present_wait_us));
static_assert(offsetof(wy_frame_stats, present_wait_us) < offsetof(wy_frame_stats, gpu_wait_us));
static_assert(offsetof(wy_frame_stats, gpu_wait_us) < offsetof(wy_frame_stats, gpu_us));
static_assert(offsetof(wy_frame_stats, gpu_us) < offsetof(wy_frame_stats, timing_capabilities));
static_assert(offsetof(wy_present_stats, gpu_idle_waits) <
              offsetof(wy_present_stats, tile_presents));
static_assert(offsetof(wy_present_stats, pacing_sleep_us) <
              offsetof(wy_present_stats, present_encode_us));
static_assert(offsetof(wy_present_stats, present_encode_us) <
              offsetof(wy_present_stats, present_submit_us));
static_assert(offsetof(wy_present_stats, present_submit_us) <
              offsetof(wy_present_stats, present_wait_us));
static_assert(offsetof(wy_present_stats, present_wait_us) <
              offsetof(wy_present_stats, present_gpu_wait_us));
static_assert(offsetof(wy_frame_stats, frame_target_reused) <
              offsetof(wy_frame_stats, gpu_draw_calls));
static_assert(offsetof(wy_frame_stats, gpu_draw_calls) <
              offsetof(wy_frame_stats, glyph_atlas_draws));
static_assert(offsetof(wy_frame_stats, glyph_atlas_draws) <
              offsetof(wy_frame_stats, glyph_atlas_glyphs));
static_assert(offsetof(wy_frame_stats, glyph_atlas_glyphs) <
              offsetof(wy_frame_stats, glyph_path_draws));
static_assert(offsetof(wy_present_stats, path_geometry_cache_misses) <
              offsetof(wy_present_stats, glyph_atlas_uploads));
static_assert(offsetof(wy_present_stats, glyph_atlas_uploads) <
              offsetof(wy_present_stats, glyph_atlas_fallbacks));
static_assert(offsetof(wy_present_stats, glyph_atlas_fallbacks) <
              offsetof(wy_present_stats, glyph_atlas_bytes));
static_assert(offsetof(wy_present_stats, glyph_atlas_bytes) <
              offsetof(wy_present_stats, glyph_atlas_pages));
static_assert(offsetof(wy_present_stats, glyph_atlas_pages) <
              offsetof(wy_present_stats, glyph_atlas_entries));
static_assert(offsetof(wy_platform_adapter, struct_size) == 0);
static_assert(offsetof(wy_platform_adapter, abi_version) >
              offsetof(wy_platform_adapter, struct_size));
static_assert(offsetof(wy_platform_adapter, id) > offsetof(wy_platform_adapter, abi_version));
static_assert(offsetof(wy_platform_adapter, capabilities) > offsetof(wy_platform_adapter, id));
static_assert(offsetof(wy_platform_adapter, create) > offsetof(wy_platform_adapter, capabilities));
static_assert(offsetof(wy_platform_adapter, destroy) > offsetof(wy_platform_adapter, create));
static_assert(offsetof(wy_platform_adapter, create_window) >
              offsetof(wy_platform_adapter, destroy));
static_assert(offsetof(wy_platform_adapter, destroy_window) >
              offsetof(wy_platform_adapter, create_window));
static_assert(offsetof(wy_platform_adapter, set_window_title) >
              offsetof(wy_platform_adapter, destroy_window));
static_assert(offsetof(wy_platform_adapter, show_window) >
              offsetof(wy_platform_adapter, set_window_title));
static_assert(offsetof(wy_platform_adapter, minimize_window) >
              offsetof(wy_platform_adapter, show_window));
static_assert(offsetof(wy_platform_adapter, restore_window) >
              offsetof(wy_platform_adapter, minimize_window));
static_assert(offsetof(wy_platform_adapter, maximize_window) >
              offsetof(wy_platform_adapter, restore_window));
static_assert(offsetof(wy_platform_adapter, window_minimized) >
              offsetof(wy_platform_adapter, maximize_window));
static_assert(offsetof(wy_platform_adapter, set_fullscreen) >
              offsetof(wy_platform_adapter, window_minimized));
static_assert(offsetof(wy_platform_adapter, create_surface) >
              offsetof(wy_platform_adapter, set_fullscreen));
static_assert(offsetof(wy_platform_adapter, destroy_surface) >
              offsetof(wy_platform_adapter, create_surface));
static_assert(offsetof(wy_platform_adapter, window_count) >
              offsetof(wy_platform_adapter, destroy_surface));
static_assert(offsetof(wy_platform_adapter, window_at) >
              offsetof(wy_platform_adapter, window_count));
static_assert(offsetof(wy_platform_adapter, display_count) >
              offsetof(wy_platform_adapter, window_at));
static_assert(offsetof(wy_platform_adapter, display_info) >
              offsetof(wy_platform_adapter, display_count));
static_assert(offsetof(wy_platform_adapter, window_display) >
              offsetof(wy_platform_adapter, display_info));
static_assert(offsetof(wy_platform_adapter, window_dpi) >
              offsetof(wy_platform_adapter, window_display));
static_assert(offsetof(wy_platform_adapter, poll_event) >
              offsetof(wy_platform_adapter, window_dpi));
static_assert(offsetof(wy_platform_adapter, start_text_input) >
              offsetof(wy_platform_adapter, poll_event));
static_assert(offsetof(wy_platform_adapter, stop_text_input) >
              offsetof(wy_platform_adapter, start_text_input));
static_assert(offsetof(wy_platform_adapter, text_input_active) >
              offsetof(wy_platform_adapter, stop_text_input));
static_assert(offsetof(wy_platform_adapter, set_text_input_area) >
              offsetof(wy_platform_adapter, text_input_active));
static_assert(offsetof(wy_platform_window_desc, struct_size) == 0);
static_assert(offsetof(wy_platform_window_desc, title) >
              offsetof(wy_platform_window_desc, struct_size));
static_assert(offsetof(wy_platform_window_desc, fullscreen) >
              offsetof(wy_platform_window_desc, hidden));
static_assert(offsetof(wy_native_surface, scale) > offsetof(wy_native_surface, height));
static_assert(offsetof(wy_native_surface, present_mode) > offsetof(wy_native_surface, scale));
static_assert(offsetof(wy_platform_dpi, scale) > offsetof(wy_platform_dpi, struct_size));
static_assert(offsetof(wy_platform_display_info, bounds) >
              offsetof(wy_platform_display_info, display));
static_assert(offsetof(wy_platform_display_info, work_area) >
              offsetof(wy_platform_display_info, bounds));
static_assert(offsetof(wy_platform_display_info, scale) >
              offsetof(wy_platform_display_info, work_area));
static_assert(offsetof(wy_platform_display_info, primary) >
              offsetof(wy_platform_display_info, scale));
static_assert(offsetof(wy_platform_event, type) > offsetof(wy_platform_event, struct_size));
static_assert(offsetof(wy_platform_event, text) > offsetof(wy_platform_event, selected_candidate));
static_assert(offsetof(wy_platform_event, text_len) > offsetof(wy_platform_event, text));
static_assert(offsetof(wy_platform_event, candidates) > offsetof(wy_platform_event, text_len));
static_assert(offsetof(wy_render_backend_adapter, struct_size) == 0);
static_assert(offsetof(wy_render_backend_adapter, render_software) >
              offsetof(wy_render_backend_adapter, create));
static_assert(offsetof(wy_render_backend_adapter, attach_surface) >
              offsetof(wy_render_backend_adapter, render_software));
static_assert(offsetof(wy_render_backend_adapter, detach_surface) >
              offsetof(wy_render_backend_adapter, attach_surface));
static_assert(offsetof(wy_render_backend_adapter, present) >
              offsetof(wy_render_backend_adapter, detach_surface));
static_assert(offsetof(wy_backend_frame, kind) > offsetof(wy_backend_frame, abi_version));
static_assert(offsetof(wy_backend_frame, pixels) > offsetof(wy_backend_frame, stride));
static_assert(offsetof(wy_backend_frame, commands) > offsetof(wy_backend_frame, pixels));
static_assert(offsetof(wy_backend_frame, resources) > offsetof(wy_backend_frame, commands));
static_assert(offsetof(wy_backend_command, path) > offsetof(wy_backend_command, rect));
static_assert(offsetof(wy_backend_command, view3d) > offsetof(wy_backend_command, layer));
static_assert(offsetof(wy_backend_surface, native_window) >
              offsetof(wy_backend_surface, struct_size));
static_assert(offsetof(wy_backend_surface, present_mode) > offsetof(wy_backend_surface, scale));
static_assert(offsetof(wy_backend_surface, max_frames_in_flight) >
              offsetof(wy_backend_surface, present_mode));
static_assert(WY_VERSION_MAJOR == 0 && WY_VERSION_MINOR == 1 && WY_VERSION_PATCH == 0);
static_assert(WY_VERSION_PACKED == (1u << 8u));
static_assert(offsetof(wy_render_backend_adapter, present_mode_supported) >
              offsetof(wy_render_backend_adapter, present));
static_assert(offsetof(wy_platform_adapter, query_present_mode) >
              offsetof(wy_platform_adapter, get_fallback_fonts));
static_assert(std::is_standard_layout_v<wy_app_config>);
static_assert(std::is_standard_layout_v<wy_app_info>);
static_assert(std::is_standard_layout_v<wy_store_field_desc>);
static_assert(std::is_standard_layout_v<wy_store_slice_desc>);
static_assert(std::is_standard_layout_v<wy_selector_dep>);
static_assert(std::is_standard_layout_v<wy_selector_desc>);
static_assert(std::is_standard_layout_v<wy_store_binding_desc>);
static_assert(std::is_standard_layout_v<wy_app_value>);
static_assert(std::is_standard_layout_v<wy_app_slot_def>);
static_assert(std::is_standard_layout_v<wy_app_component_build_context>);
static_assert(std::is_standard_layout_v<wy_app_component_def_desc>);
static_assert(std::is_standard_layout_v<wy_app_component_instance_desc>);
static_assert(std::is_standard_layout_v<wy_app_effect_desc>);
static_assert(std::is_standard_layout_v<wy_app_page_context>);
static_assert(std::is_standard_layout_v<wy_app_page_ops>);
static_assert(std::is_standard_layout_v<wy_app_route_desc>);
static_assert(std::is_standard_layout_v<wy_app_window_desc>);
static_assert(std::is_standard_layout_v<wy_app_window_info>);
static_assert(std::is_standard_layout_v<wy_app_message_subscription_desc>);
static_assert(std::is_standard_layout_v<wy_app_component_child_desc>);
static_assert(std::is_standard_layout_v<wy_app_route_entry>);
static_assert(std::is_standard_layout_v<wy_app_message_request_desc>);
static_assert(std::is_standard_layout_v<wy_app_message_request_subscription_desc>);
static_assert(std::is_standard_layout_v<wy_app_component_error_boundary_desc>);
static_assert(std::is_standard_layout_v<wy_app_boundary_info>);
static_assert(std::is_standard_layout_v<wy_app_page_loader_desc>);
static_assert(std::is_standard_layout_v<wy_app_page_load_info>);
static_assert(std::is_standard_layout_v<wy_app_page_error_boundary_desc>);
static_assert(std::is_standard_layout_v<wy_app_page_scroll_state>);
static_assert(std::is_standard_layout_v<wy_app_page_view_state>);
static_assert(offsetof(wy_app_component_build_context, scene_context) >
              offsetof(wy_app_component_build_context, parent));
static_assert(offsetof(wy_app_component_instance_desc, scene_context) >
              offsetof(wy_app_component_instance_desc, reserved3));
static_assert(offsetof(wy_app_window_info, native_parent_forwards) >
              offsetof(wy_app_window_info, close_requests));
static_assert(offsetof(wy_app_config, struct_size) == 0);
static_assert(offsetof(wy_app_info, struct_size) == 0);
static_assert(offsetof(wy_app_component_def_desc, struct_size) == 0);
static_assert(offsetof(wy_app_component_instance_desc, struct_size) == 0);
static_assert(offsetof(wy_app_page_context, struct_size) == 0);
static_assert(offsetof(wy_app_route_desc, struct_size) == 0);
static_assert(offsetof(wy_app_window_desc, struct_size) == 0);
static_assert(offsetof(wy_app_window_info, struct_size) == 0);
static_assert(offsetof(wy_app_message_subscription_desc, struct_size) == 0);
static_assert(offsetof(wy_app_component_child_desc, struct_size) == 0);
static_assert(offsetof(wy_app_route_entry, struct_size) == 0);
static_assert(offsetof(wy_app_message_request_desc, struct_size) == 0);
static_assert(offsetof(wy_app_message_request_subscription_desc, struct_size) == 0);
static_assert(WY_APP_ABI_FEATURE_LEVEL == 1);
static_assert(WY_ABI_FEATURE_LEVEL == 1);
#ifdef WY_ABI_MAJOR
#error "component ABI version macros were removed; use WY_VERSION_*"
#endif
#ifdef WY_APP_ABI_MAJOR
#error "runtime ABI version macros were removed; use WY_VERSION_*"
#endif
#ifdef WY_DIAGNOSTICS_ABI_MAJOR
#error "diagnostics ABI version macros were removed; use WY_VERSION_*"
#endif
#ifdef WY_PLATFORM_ABI_MAJOR
#error "platform ABI version macros were removed; use WY_VERSION_*"
#endif
#ifdef WY_BACKEND_ABI_MAJOR
#error "backend ABI version macros were removed; use WY_VERSION_*"
#endif

int main() {
  WY_TEST_CHECK_EQ(wy_version(), WY_VERSION_PACKED);
  WY_TEST_CHECK_EQ(WY_VERSION_MAJOR, 0);
  WY_TEST_CHECK_EQ(WY_VERSION_MINOR, 1);
  WY_TEST_CHECK_EQ(WY_VERSION_PATCH, 0);

  wy_config config = {};
  wy_config_init(&config);
  WY_TEST_CHECK_EQ(config.struct_size, sizeof(config));
  WY_TEST_CHECK(config.platform_id == nullptr);
  WY_TEST_CHECK(config.backend_id == nullptr);
  WY_TEST_CHECK_EQ(config.output_color_space, WY_OUTPUT_COLOR_SPACE_AUTO);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  WY_TEST_CHECK_EQ(style.struct_size, sizeof(style));
  WY_TEST_CHECK_EQ(style.shadow_ambient_color.a, 0);
  WY_TEST_CHECK_EQ(style.shadow_ambient_offset_x, 0.0f);
  WY_TEST_CHECK_EQ(style.shadow_ambient_offset_y, 0.0f);
  WY_TEST_CHECK_EQ(style.shadow_ambient_blur, 0.0f);
  WY_TEST_CHECK_EQ(style.transition_duration_ms, 0u);
  WY_TEST_CHECK_EQ(style.transition_delay_ms, 0u);
  WY_TEST_CHECK_EQ(style.transition_easing, static_cast<int32_t>(WY_EASING_LINEAR));
  WY_TEST_CHECK_EQ(style.transition_properties, 0u);
  WY_TEST_CHECK_EQ(style.transition_flags, 0u);
  wy::Style cpp_transition;
  cpp_transition
      .transition(WY_STYLE_TRANSITION_BACKGROUND | WY_STYLE_TRANSITION_OPACITY, 180,
                  WY_EASING_EASE_OUT)
      .transition_delay(20)
      .transition_ignore_reduced_motion(true);
  WY_TEST_CHECK_EQ(
      cpp_transition.raw().transition_properties,
      static_cast<uint32_t>(WY_STYLE_TRANSITION_BACKGROUND | WY_STYLE_TRANSITION_OPACITY));
  WY_TEST_CHECK_EQ(cpp_transition.raw().transition_duration_ms, 180u);
  WY_TEST_CHECK_EQ(cpp_transition.raw().transition_delay_ms, 20u);
  WY_TEST_CHECK_EQ(cpp_transition.raw().transition_easing,
                   static_cast<int32_t>(WY_EASING_EASE_OUT));
  WY_TEST_CHECK_EQ(cpp_transition.raw().transition_flags,
                   static_cast<uint32_t>(WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION));
  cpp_transition.transition_ignore_reduced_motion(false);
  WY_TEST_CHECK_EQ(cpp_transition.raw().transition_flags, 0u);
  wy::Style cpp_ambient;
  cpp_ambient.ambient_shadow(1.0f, 2.0f, 3.0f, 0x00FF0080u);
  WY_TEST_CHECK_EQ(cpp_ambient.raw().shadow_ambient_offset_x, 1.0f);
  WY_TEST_CHECK_EQ(cpp_ambient.raw().shadow_ambient_offset_y, 2.0f);
  WY_TEST_CHECK_EQ(cpp_ambient.raw().shadow_ambient_blur, 3.0f);
  WY_TEST_CHECK_EQ(cpp_ambient.raw().shadow_ambient_color.g, 255);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  WY_TEST_CHECK_EQ(text_style.struct_size, sizeof(text_style));
  WY_TEST_CHECK_EQ(text_style.font_weight, 400);
  WY_TEST_CHECK_EQ(text_style.font_style, static_cast<int32_t>(WY_FONT_STYLE_NORMAL));
  WY_TEST_CHECK_EQ(text_style.font_family[0], '\0');

  wy_present_stats present_stats = {};
  wy_present_stats_init(&present_stats);
  WY_TEST_CHECK_EQ(present_stats.struct_size, sizeof(present_stats));
  WY_TEST_CHECK_EQ(present_stats.present_readbacks, 0);
  WY_TEST_CHECK_EQ(present_stats.present_downloads, 0);

  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  WY_TEST_CHECK_EQ(canvas_desc.struct_size, sizeof(canvas_desc));
  WY_TEST_CHECK_EQ(canvas_desc.style.struct_size, sizeof(canvas_desc.style));

  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  WY_TEST_CHECK_EQ(texture_desc.struct_size, sizeof(texture_desc));

  wy::Config cpp_config;
  WY_TEST_CHECK(cpp_config.width > 0 && cpp_config.height > 0);
  wy::Style cpp_style;
  WY_TEST_CHECK(cpp_style.raw().struct_size == sizeof(wy_style));
  wy::TextStyle cpp_text_style;
  cpp_text_style.family("Inter").weight(600).style(WY_FONT_STYLE_ITALIC);
  WY_TEST_CHECK(std::strcmp(cpp_text_style.raw().font_family, "Inter") == 0);
  WY_TEST_CHECK_EQ(cpp_text_style.raw().font_weight, 600);
  WY_TEST_CHECK_EQ(cpp_text_style.raw().font_style, static_cast<int32_t>(WY_FONT_STYLE_ITALIC));

  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  return 0;
}
