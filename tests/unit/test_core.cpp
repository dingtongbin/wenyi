// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi.hpp"
#include "wenyi/wenyi_diagnostics.h"

#include "../../src/adapters/sdl3/sdl3_dialog_filter.h"
#include "../../src/core/component_runtime.h"
#include "../../src/core/internal.h"
#include "../../src/core/window_internal.h"
#include "../../src/paint/frame_analysis.h"
#include "../../src/paint/frame_snapshot.h"
#include "../../src/text/font.h"
#include "../../src/text/font_data.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

void TestConfigAndStyleDefaults() {
  wy_config config = {};
  wy_config_init(&config);
  WY_TEST_CHECK_EQ(config.struct_size, sizeof(config));
  WY_TEST_CHECK_EQ(config.width, 800);
  WY_TEST_CHECK_EQ(config.height, 600);
  WY_TEST_CHECK_EQ(config.renderer, WY_RENDERER_AUTO);
  WY_TEST_CHECK_EQ(config.present_mode, static_cast<int32_t>(WY_PRESENT_MODE_DEFAULT));
  WY_TEST_CHECK_EQ(config.allow_software_fallback, 1);
  WY_TEST_CHECK_EQ(config.max_frames_in_flight, 2);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  WY_TEST_CHECK_EQ(style.struct_size, sizeof(style));
  WY_TEST_CHECK_EQ(style.display, WY_DISPLAY_BLOCK);
  WY_TEST_CHECK_EQ(style.box_sizing, WY_BOX_BORDER_BOX);
  WY_TEST_CHECK(style.opacity == 1.0f);
  WY_TEST_CHECK(style.transform[0] == 1.0f);
}

void TestCanvasShapeDamageBounds() {
  // Canvas shape geometry is recorded in node-local offset space and rendered
  // through shape_transform. Damage bounds must use the same transform; using
  // path.state.transform alone inflates the damaged region by the node offset.
  auto make_frame = [](const wenyi::Affine2D& shape_transform) {
    wenyi::FrameSnapshot frame;
    frame.width = 200;
    frame.height = 200;
    frame.clear_color = wy_color{0, 0, 0, 255};
    wenyi::PaintCommand command;
    command.kind = wenyi::PaintCommandKind::kPath;
    command.path.color = wy_color{255, 0, 0, 255};
    command.path.shape = wenyi::PaintShapeKind::kCircle;
    command.path.shape_rect = wy_rect{10.0f, 10.0f, 8.0f, 8.0f};
    command.path.shape_transform = shape_transform;
    wenyi::PathVerb move;
    move.kind = wenyi::PathVerbKind::kMoveTo;
    move.values[0] = 10.0f + shape_transform.m[4];
    move.values[1] = 10.0f + shape_transform.m[5];
    command.path.verbs.push_back(move);
    frame.commands.push_back(std::move(command));
    return frame;
  };
  const wenyi::FrameSnapshot previous = make_frame(wenyi::AffineTranslate(100.0f, 100.0f));
  const wenyi::FrameSnapshot current = make_frame(wenyi::AffineTranslate(150.0f, 100.0f));
  const wenyi::FrameDamage damage =
      wenyi::ComputeFrameDamage(wenyi::AnalyzeFrame(previous), wenyi::AnalyzeFrame(current), true,
                                200, 200, previous.clear_color, current, 2);
  WY_TEST_CHECK(damage.has_damage);
  WY_TEST_CHECK(!damage.full);
  WY_TEST_CHECK(!damage.rects.empty());
  for (const wy_rect& rect : damage.rects) {
    WY_TEST_CHECK(rect.x >= 100.0f);
    WY_TEST_CHECK(rect.w <= 64.0f);
  }
}

void TestTreeAndCommit() {
  wy_config config = {};
  wy_config_init(&config);
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  const wy_node root = wy_context_root(ctx);
  WY_TEST_CHECK(root != 0);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.padding[0] = 12.0f;
  style.background = wy_color{255, 0, 0, 255};
  const wy_node panel = wy_box_create(ctx, root, &style);
  WY_TEST_CHECK(panel != 0);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  const wy_node text = wy_text_create(ctx, panel, "hello", 5, &text_style);
  WY_TEST_CHECK(text != 0);
  WY_TEST_CHECK(wy_node_set_text(ctx, text, "updated", 7) == WY_OK);
  WY_TEST_CHECK(wy_node_set_debug_name(ctx, panel, "main-panel") == WY_OK);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == 2);
  // A repeated retained text assignment is a no-op, not an invalidation.
  WY_TEST_CHECK(wy_node_set_text(ctx, text, "updated", 7) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 0);
  // wy_context_request_frame is honored by the commit that follows it, without
  // requiring a caller-side WY_COMMIT_FORCE.
  wy_context_request_frame(ctx);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 3);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 0);

  wy_frame_stats stats = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK_EQ(stats.frame_index, 3);
  WY_TEST_CHECK((stats.timing_capabilities & WY_TIMING_CAP_LAYOUT) != 0);
  WY_TEST_CHECK((stats.timing_capabilities & WY_TIMING_CAP_PAINT) != 0);
  WY_TEST_CHECK((stats.timing_capabilities & WY_TIMING_CAP_GPU_TIMESTAMP) == 0);

  wy_present_stats present_stats = {};
  wy_present_stats_init(&present_stats);
  WY_TEST_CHECK(wy_context_get_present_stats(ctx, &present_stats) == WY_OK);
  WY_TEST_CHECK_EQ(present_stats.present_attempts, 0);
  WY_TEST_CHECK_EQ(present_stats.present_readbacks, 0);
  WY_TEST_CHECK_EQ(wy_context_get_present_stats(ctx, nullptr), WY_ERR_INVALID_ARGUMENT);

  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_SOFTWARE);
  WY_TEST_CHECK(info.driver != nullptr && std::string_view(info.driver) == "software");
  WY_TEST_CHECK(info.adapter != nullptr && std::string_view(info.adapter) == "cpu");

  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK(wy_context_dump_tree(ctx, &buffer) == WY_OK);
  WY_TEST_CHECK(buffer != nullptr);
  if (buffer != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer, &size);
    WY_TEST_CHECK(data != nullptr);
    WY_TEST_CHECK(size > 0);
    const std::string json(data, size);
    WY_TEST_CHECK(json.find("main-panel") != std::string::npos);
    WY_TEST_CHECK(json.find("updated") != std::string::npos);
    wy_buffer_release(buffer);
  }

  WY_TEST_CHECK_EQ(wy_node_get_layout(ctx, root).w, 800.0f);
  WY_TEST_CHECK_EQ(wy_node_is_visible(ctx, panel), 1);
  WY_TEST_CHECK(wy_node_set_enabled(ctx, panel, 0) == WY_OK);
  WY_TEST_CHECK_EQ(wy_node_is_visible(ctx, panel), 1);
  WY_TEST_CHECK(wy_node_set_enabled(ctx, panel, 1) == WY_OK);
  WY_TEST_CHECK(wy_node_set_visible(ctx, panel, 0) == WY_OK);
  WY_TEST_CHECK_EQ(wy_node_is_visible(ctx, panel), 0);

  wy_node_destroy(ctx, text);
  WY_TEST_CHECK(wy_node_set_text(ctx, text, "stale", 5) == WY_ERR_INVALID_HANDLE);

  const wy_node reusable = wy_box_create(ctx, root, nullptr);
  WY_TEST_CHECK(reusable != 0);
  WY_TEST_CHECK(reusable != text);
  WY_TEST_CHECK(wy_node_set_visible(ctx, text, 0) == WY_ERR_INVALID_HANDLE);
  wy_node_destroy(ctx, reusable);

  wy_context_destroy(ctx);
}

void TestBoxModelLayout() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 400;
  config.height = 300;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 200.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 100.0f;
  style.padding[0] = 10.0f;
  style.padding[1] = 10.0f;
  style.padding[2] = 10.0f;
  style.padding[3] = 10.0f;
  style.border_width[0] = 2.0f;
  style.border_width[1] = 2.0f;
  style.border_width[2] = 2.0f;
  style.border_width[3] = 2.0f;
  style.margin[0] = 5.0f;
  style.margin[1] = 5.0f;
  style.margin[2] = 5.0f;
  style.margin[3] = 5.0f;
  const wy_node box = wy_box_create(ctx, root, &style);
  const wy_node inner = wy_box_create(ctx, box, nullptr);
  WY_TEST_CHECK(inner != 0);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  const wy_rect box_rect = wy_node_get_layout(ctx, box);
  WY_TEST_CHECK(box_rect.x == 5.0f);
  WY_TEST_CHECK(box_rect.y == 5.0f);
  WY_TEST_CHECK(box_rect.w == 200.0f);
  WY_TEST_CHECK(box_rect.h == 100.0f);

  const wy_rect inner_rect = wy_node_get_layout(ctx, inner);
  WY_TEST_CHECK(inner_rect.x == 17.0f);
  WY_TEST_CHECK(inner_rect.y == 17.0f);
  WY_TEST_CHECK(inner_rect.w == 176.0f);
  WY_TEST_CHECK(inner_rect.h == 0.0f);

  wy_context_destroy(ctx);
}

void TestRowLayout() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 300;
  config.height = 100;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_ROW;
  root_style.gap = 10.0f;
  root_style.align_items = WY_ALIGN_CENTER;
  WY_TEST_CHECK(wy_node_set_style(ctx, root, &root_style) == WY_OK);

  wy_style first_style = {};
  wy_style_init(&first_style, sizeof(first_style));
  first_style.width.kind = WY_LENGTH_PX;
  first_style.width.value = 50.0f;
  first_style.height.kind = WY_LENGTH_PX;
  first_style.height.value = 20.0f;
  const wy_node first = wy_box_create(ctx, root, &first_style);

  wy_style second_style = {};
  wy_style_init(&second_style, sizeof(second_style));
  second_style.width.kind = WY_LENGTH_PX;
  second_style.width.value = 60.0f;
  second_style.height.kind = WY_LENGTH_PX;
  second_style.height.value = 30.0f;
  const wy_node second = wy_box_create(ctx, root, &second_style);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  const wy_rect first_rect = wy_node_get_layout(ctx, first);
  const wy_rect second_rect = wy_node_get_layout(ctx, second);
  WY_TEST_CHECK(first_rect.x == 0.0f);
  WY_TEST_CHECK(first_rect.y == 40.0f);
  WY_TEST_CHECK(first_rect.w == 50.0f);
  WY_TEST_CHECK(first_rect.h == 20.0f);
  WY_TEST_CHECK(second_rect.x == 60.0f);
  WY_TEST_CHECK(second_rect.y == 35.0f);
  WY_TEST_CHECK(second_rect.w == 60.0f);
  WY_TEST_CHECK(second_rect.h == 30.0f);

  wy_context_destroy(ctx);
}

void TestPercentAndContentBox() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 400;
  config.height = 300;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);

  wy_style percent_style = {};
  wy_style_init(&percent_style, sizeof(percent_style));
  percent_style.width.kind = WY_LENGTH_PERCENT;
  percent_style.width.value = 50.0f;
  percent_style.height.kind = WY_LENGTH_PX;
  percent_style.height.value = 20.0f;
  const wy_node percent = wy_box_create(ctx, root, &percent_style);

  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.box_sizing = WY_BOX_CONTENT_BOX;
  content_style.width.kind = WY_LENGTH_PX;
  content_style.width.value = 100.0f;
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = 50.0f;
  content_style.padding[0] = 10.0f;
  content_style.padding[1] = 10.0f;
  content_style.padding[2] = 10.0f;
  content_style.padding[3] = 10.0f;
  content_style.border_width[0] = 2.0f;
  content_style.border_width[1] = 2.0f;
  content_style.border_width[2] = 2.0f;
  content_style.border_width[3] = 2.0f;
  const wy_node content = wy_box_create(ctx, root, &content_style);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  const wy_rect percent_rect = wy_node_get_layout(ctx, percent);
  WY_TEST_CHECK(percent_rect.w == 200.0f);
  const wy_rect content_rect = wy_node_get_layout(ctx, content);
  WY_TEST_CHECK(content_rect.w == 124.0f);
  WY_TEST_CHECK(content_rect.h == 74.0f);

  wy_context_destroy(ctx);
}

void TestFlexGrow() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 300;
  config.height = 100;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_ROW;
  wy_node_set_style(ctx, root, &root_style);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 50.0f;
  style.flex_grow = 1.0f;
  const wy_node first = wy_box_create(ctx, root, &style);
  const wy_node second = wy_box_create(ctx, root, &style);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  WY_TEST_CHECK(wy_node_get_layout(ctx, first).w == 150.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, second).w == 150.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, second).x == 150.0f);

  wy_context_destroy(ctx);
}

void TestAbsoluteLayout() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 300;
  config.height = 200;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 10.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 20.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 50.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 60.0f;
  const wy_node absolute = wy_box_create(ctx, root, &style);
  const wy_node flow = wy_box_create(ctx, root, nullptr);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  const wy_rect absolute_rect = wy_node_get_layout(ctx, absolute);
  WY_TEST_CHECK(absolute_rect.x == 10.0f);
  WY_TEST_CHECK(absolute_rect.y == 20.0f);
  WY_TEST_CHECK(absolute_rect.w == 50.0f);
  WY_TEST_CHECK(absolute_rect.h == 60.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, flow).y == 0.0f);

  wy_context_destroy(ctx);
}

void TestJustifyAndStretch() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 300;
  config.height = 100;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_ROW;
  root_style.gap = 10.0f;
  root_style.justify_content = WY_JUSTIFY_CENTER;
  root_style.align_items = WY_ALIGN_STRETCH;
  WY_TEST_CHECK(wy_node_set_style(ctx, root, &root_style) == WY_OK);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 50.0f;
  const wy_node first = wy_box_create(ctx, root, &style);
  const wy_node second = wy_box_create(ctx, root, &style);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  WY_TEST_CHECK(wy_node_get_layout(ctx, first).x == 95.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, second).x == 155.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, first).h == 100.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, second).h == 100.0f);

  wy_context_destroy(ctx);
}

void TestShrinkAndLimits() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 100;
  config.height = 100;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_ROW;
  wy_node_set_style(ctx, root, &root_style);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 100.0f;
  const wy_node first = wy_box_create(ctx, root, &style);
  const wy_node second = wy_box_create(ctx, root, &style);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  WY_TEST_CHECK(wy_node_get_layout(ctx, first).w == 50.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, second).w == 50.0f);

  wy_context_destroy(ctx);
}

// A non-shrinking item keeps its flex basis while its sibling absorbs the
// negative free space. This is the responsive-header contract: the title keeps
// its text width and the command group narrows instead of painting over it.
void TestFlexNoShrinkSibling() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 100;
  config.height = 100;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_ROW;
  wy_node_set_style(ctx, root, &root_style);

  wy_style title_style = {};
  wy_style_init(&title_style, sizeof(title_style));
  title_style.width.kind = WY_LENGTH_PX;
  title_style.width.value = 40.0f;
  title_style.flex_shrink = 0.0f;
  const wy_node title = wy_box_create(ctx, root, &title_style);
  wy_style controls_style = {};
  wy_style_init(&controls_style, sizeof(controls_style));
  controls_style.width.kind = WY_LENGTH_PX;
  controls_style.width.value = 100.0f;
  controls_style.flex_shrink = 1.0f;
  const wy_node controls = wy_box_create(ctx, root, &controls_style);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  WY_TEST_CHECK(wy_node_get_layout(ctx, title).w == 40.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, controls).w == 60.0f);

  wy_context_destroy(ctx);
}

// A column child whose align-self is not STRETCH keeps its intrinsic width.
// Only the inherited/default stretch may fill the parent's cross axis.
void TestAlignSelfIntrinsicWidth() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 200;
  config.height = 100;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);

  wy_style chip_style = {};
  wy_style_init(&chip_style, sizeof(chip_style));
  chip_style.min_width.kind = WY_LENGTH_PX;
  chip_style.min_width.value = 30.0f;
  chip_style.height.kind = WY_LENGTH_PX;
  chip_style.height.value = 20.0f;
  chip_style.align_self = WY_ALIGN_START;
  const wy_node chip = wy_box_create(ctx, root, &chip_style);

  wy_style stretched_style = {};
  wy_style_init(&stretched_style, sizeof(stretched_style));
  stretched_style.height.kind = WY_LENGTH_PX;
  stretched_style.height.value = 20.0f;
  const wy_node stretched = wy_box_create(ctx, root, &stretched_style);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  WY_TEST_CHECK(wy_node_get_layout(ctx, chip).w == 30.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, stretched).w == 200.0f);

  wy_context_destroy(ctx);
}

void TestMinWidth() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 100;
  config.height = 100;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style limited = {};
  wy_style_init(&limited, sizeof(limited));
  limited.width.kind = WY_LENGTH_PX;
  limited.width.value = 10.0f;
  limited.min_width.kind = WY_LENGTH_PX;
  limited.min_width.value = 40.0f;
  const wy_node limited_node = wy_box_create(ctx, root, &limited);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  WY_TEST_CHECK(wy_node_get_layout(ctx, limited_node).w == 40.0f);

  wy_context_destroy(ctx);
}

void TestDisplayNone() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 100;
  config.height = 100;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style hidden_style = {};
  wy_style_init(&hidden_style, sizeof(hidden_style));
  hidden_style.display = WY_DISPLAY_NONE;
  hidden_style.width.kind = WY_LENGTH_PX;
  hidden_style.width.value = 50.0f;
  hidden_style.height.kind = WY_LENGTH_PX;
  hidden_style.height.value = 50.0f;
  const wy_node hidden = wy_box_create(ctx, root, &hidden_style);

  wy_style visible_style = {};
  wy_style_init(&visible_style, sizeof(visible_style));
  visible_style.width.kind = WY_LENGTH_PX;
  visible_style.width.value = 20.0f;
  visible_style.height.kind = WY_LENGTH_PX;
  visible_style.height.value = 20.0f;
  const wy_node visible = wy_box_create(ctx, root, &visible_style);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  const wy_rect hidden_rect = wy_node_get_layout(ctx, hidden);
  WY_TEST_CHECK(hidden_rect.w == 0.0f);
  WY_TEST_CHECK(hidden_rect.h == 0.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, visible).y == 0.0f);

  // Explicit WY_DISPLAY_NONE on a typed component must beat its intrinsic
  // display default (Row/Column/List/Button etc.) both at creation and through
  // wy_component_set_style.
  wy_style column_style = {};
  wy_style_init(&column_style, sizeof(column_style));
  column_style.width.kind = WY_LENGTH_PX;
  column_style.width.value = 50.0f;
  column_style.height.kind = WY_LENGTH_PX;
  column_style.height.value = 50.0f;
  wy_component_desc column_desc = wy_component_desc_zero();
  column_desc.type_id = WY_TYPE_COLUMN;
  column_desc.parent = root;
  column_desc.style = &column_style;
  wy_component column = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &column_desc, &column), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wenyi::Node* column_node = wenyi::FindNode(ctx, column);
  WY_TEST_CHECK(column_node != nullptr && column_node->layout.h == 50.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, column, &hidden_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  column_node = wenyi::FindNode(ctx, column);
  WY_TEST_CHECK(column_node != nullptr && column_node->layout.w == 0.0f &&
                column_node->layout.h == 0.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, column, &column_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  column_node = wenyi::FindNode(ctx, column);
  WY_TEST_CHECK(column_node != nullptr && column_node->layout.h == 50.0f);

  wy_context_destroy(ctx);
}

void TestSdl3DialogFilterPattern() {
  using wenyi::Sdl3DialogFilterPattern;
  WY_TEST_CHECK(Sdl3DialogFilterPattern("*") == "*");
  WY_TEST_CHECK(Sdl3DialogFilterPattern("*.*") == "*");
  WY_TEST_CHECK(Sdl3DialogFilterPattern("*.zip") == "zip");
  WY_TEST_CHECK(Sdl3DialogFilterPattern("*.zip;*.tar;*.tar.gz") == "zip;tar;tar.gz");
  WY_TEST_CHECK(Sdl3DialogFilterPattern("*.jpg; *.png") == "jpg;png");
  WY_TEST_CHECK(Sdl3DialogFilterPattern("*.zip;*.*") == "*");
  WY_TEST_CHECK(Sdl3DialogFilterPattern("") == "*");
}

void TestRelativeOffset() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 200;
  config.height = 200;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 50.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 50.0f;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 10.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 5.0f;
  const wy_node relative = wy_box_create(ctx, root, &style);
  const wy_node child = wy_box_create(ctx, relative, nullptr);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  WY_TEST_CHECK(wy_node_get_layout(ctx, relative).x == 10.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, relative).y == 5.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, child).x == 10.0f);
  WY_TEST_CHECK(wy_node_get_layout(ctx, child).y == 5.0f);

  wy_context_destroy(ctx);
}

void TestSoftwareCapture() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);

  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(width == 32);
    WY_TEST_CHECK(height == 32);
    WY_TEST_CHECK(stride >= width * 4);
    WY_TEST_CHECK(pixels[0] == 0);
    WY_TEST_CHECK(pixels[1] == 0);
    WY_TEST_CHECK(pixels[2] == 255);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestSoftwareCaptureReuse() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, root, &root_style) == WY_OK);

  wy_image* held = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &held) == WY_OK);
  WY_TEST_CHECK(held != nullptr);
  const uint8_t* held_pixels = nullptr;
  if (held != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    held_pixels = wy_image_data(held, &width, &height, &stride);
    WY_TEST_CHECK(width == 32 && height == 32);
    WY_TEST_CHECK(held_pixels[2] == 255 && held_pixels[0] == 0);
  }

  // Changing the scene while a capture is held must allocate a different
  // buffer and leave the held image untouched.
  root_style.background = wy_color{255, 0, 0, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, root, &root_style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_image* changed = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &changed) == WY_OK);
  WY_TEST_CHECK(changed != nullptr);
  if (changed != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(changed, &width, &height, &stride);
    WY_TEST_CHECK(width == 32 && height == 32);
    WY_TEST_CHECK(pixels[0] == 255 && pixels[2] == 0);
    if (held_pixels != nullptr) {
      WY_TEST_CHECK(held_pixels[0] == 0 && held_pixels[2] == 255);
    }
    wy_image_release(changed);
  }
  if (held != nullptr) {
    wy_image_release(held);
  }

  // Reusing a released buffer for identical content must keep the exact frame.
  wy_image* reused = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &reused) == WY_OK);
  WY_TEST_CHECK(reused != nullptr);
  if (reused != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(reused, &width, &height, &stride);
    WY_TEST_CHECK(width == 32 && height == 32);
    WY_TEST_CHECK(pixels[0] == 255 && pixels[2] == 0);
    wy_image_release(reused);
  }

  // A same-byte-size dimension change must invalidate the pooled buffer tag.
  WY_TEST_CHECK(wy_context_resize(ctx, 16, 64, 16, 64, 1.0f) == WY_OK);
  wy_image* resized = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &resized) == WY_OK);
  WY_TEST_CHECK(resized != nullptr);
  if (resized != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(resized, &width, &height, &stride);
    WY_TEST_CHECK(width == 16 && height == 64);
    WY_TEST_CHECK(pixels[0] == 255 && pixels[2] == 0);
    wy_image_release(resized);
  }
  wy_context_destroy(ctx);
}

struct SoftwareCapturePixels {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgba;
  bool ok = false;
};

SoftwareCapturePixels CopySoftwareCapture(wy_image* image) {
  SoftwareCapturePixels out;
  if (image == nullptr) {
    return out;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
  if (pixels == nullptr || width == 0 || height == 0 || stride < width * 4) {
    return out;
  }
  out.width = width;
  out.height = height;
  out.rgba.resize(static_cast<size_t>(width) * height * 4);
  for (uint32_t y = 0; y < height; ++y) {
    std::memcpy(out.rgba.data() + static_cast<size_t>(y) * width * 4,
                pixels + static_cast<size_t>(y) * stride, static_cast<size_t>(width) * 4);
  }
  out.ok = true;
  return out;
}

bool SameSoftwareCapture(const SoftwareCapturePixels& a, const SoftwareCapturePixels& b) {
  return a.ok && b.ok && a.width == b.width && a.height == b.height &&
         a.rgba.size() == b.rgba.size() &&
         std::memcmp(a.rgba.data(), b.rgba.data(), a.rgba.size()) == 0;
}

void TestSoftwareCaptureTileBufferReuse() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 128;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{200, 30, 40, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
  wy_style left_style = {};
  wy_style_init(&left_style, sizeof(left_style));
  left_style.position = WY_POSITION_ABSOLUTE;
  left_style.left.kind = WY_LENGTH_PX;
  left_style.left.value = 10.0f;
  left_style.top.kind = WY_LENGTH_PX;
  left_style.top.value = 10.0f;
  left_style.width.kind = WY_LENGTH_PX;
  left_style.width.value = 60.0f;
  left_style.height.kind = WY_LENGTH_PX;
  left_style.height.value = 60.0f;
  left_style.background = wy_color{20, 180, 60, 255};
  const wy_node left_box = wy_box_create(ctx, wy_context_root(ctx), &left_style);
  wy_style right_style = left_style;
  right_style.left.value = 280.0f;
  right_style.width.value = 30.0f;
  right_style.background = wy_color{30, 60, 200, 255};
  const wy_node right_box = wy_box_create(ctx, wy_context_root(ctx), &right_style);
  WY_TEST_CHECK(left_box != 0 && right_box != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  auto check_pixel = [](wy_image* image, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(pixels != nullptr && x < width && y < height);
    if (pixels == nullptr || x >= width || y >= height) {
      return;
    }
    const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
    WY_TEST_CHECK_EQ(pixel[0], r);
    WY_TEST_CHECK_EQ(pixel[1], g);
    WY_TEST_CHECK_EQ(pixel[2], b);
    WY_TEST_CHECK_EQ(pixel[3], 255);
  };
  wy_image* first = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &first), WY_OK);
  WY_TEST_CHECK(first != nullptr);
  if (first == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  check_pixel(first, 40, 40, 20, 180, 60);
  check_pixel(first, 290, 40, 30, 60, 200);
  check_pixel(first, 150, 4, 200, 30, 40);
  wy_image_release(first);

  // Only the right tile changes. The recycled capture buffer already holds the
  // unchanged left tile, so its cached pixels must stay exact without a copy.
  right_style.background = wy_color{220, 180, 20, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, right_box, &right_style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_image* second = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &second), WY_OK);
  WY_TEST_CHECK(second != nullptr);
  if (second != nullptr) {
    check_pixel(second, 40, 40, 20, 180, 60);
    check_pixel(second, 290, 40, 220, 180, 20);
    check_pixel(second, 150, 4, 200, 30, 40);
    WY_TEST_CHECK(ctx->stats.tile_cache_hits >= 1u);
    WY_TEST_CHECK(ctx->stats.tile_cache_misses >= 1u);
    wy_image_release(second);
  }
  wy_context_destroy(ctx);
}

void TestSoftwareRoundedClipCapture() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 180;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{200, 30, 40, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
  wy_style card_style = {};
  wy_style_init(&card_style, sizeof(card_style));
  card_style.position = WY_POSITION_ABSOLUTE;
  card_style.left.kind = WY_LENGTH_PX;
  card_style.left.value = 20.0f;
  card_style.top.kind = WY_LENGTH_PX;
  card_style.top.value = 20.0f;
  card_style.width.kind = WY_LENGTH_PX;
  card_style.width.value = 120.0f;
  card_style.height.kind = WY_LENGTH_PX;
  card_style.height.value = 100.0f;
  card_style.background = wy_color{30, 60, 200, 255};
  card_style.overflow_x = WY_OVERFLOW_HIDDEN;
  card_style.overflow_y = WY_OVERFLOW_HIDDEN;
  for (float& radius : card_style.border_radius) {
    radius = 20.0f;
  }
  const wy_node card = wy_box_create(ctx, wy_context_root(ctx), &card_style);
  WY_TEST_CHECK(card != 0);
  wy_style child_style = {};
  wy_style_init(&child_style, sizeof(child_style));
  child_style.position = WY_POSITION_ABSOLUTE;
  child_style.left.kind = WY_LENGTH_PX;
  child_style.left.value = 0.0f;
  child_style.top.kind = WY_LENGTH_PX;
  child_style.top.value = 0.0f;
  child_style.width.kind = WY_LENGTH_PX;
  child_style.width.value = 120.0f;
  child_style.height.kind = WY_LENGTH_PX;
  child_style.height.value = 100.0f;
  child_style.background = wy_color{20, 180, 60, 255};
  WY_TEST_CHECK(wy_box_create(ctx, card, &child_style) != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wy_image* image = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &image), WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(pixels != nullptr);
    auto check = [&](uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
      WY_TEST_CHECK(pixels != nullptr && x < width && y < height);
      if (pixels == nullptr || x >= width || y >= height) {
        return;
      }
      const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
      WY_TEST_CHECK_EQ(pixel[0], r);
      WY_TEST_CHECK_EQ(pixel[1], g);
      WY_TEST_CHECK_EQ(pixel[2], b);
      WY_TEST_CHECK_EQ(pixel[3], 255);
    };
    check(80, 80, 20, 180, 60);
    check(28, 80, 20, 180, 60);
    check(21, 21, 200, 30, 40);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestSoftwareCaptureHeldBufferOrdering() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 128;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.allow_software_fallback = 0;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{200, 30, 40, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
  wy_style left_style = {};
  wy_style_init(&left_style, sizeof(left_style));
  left_style.position = WY_POSITION_ABSOLUTE;
  left_style.left.kind = WY_LENGTH_PX;
  left_style.left.value = 10.0f;
  left_style.top.kind = WY_LENGTH_PX;
  left_style.top.value = 10.0f;
  left_style.width.kind = WY_LENGTH_PX;
  left_style.width.value = 60.0f;
  left_style.height.kind = WY_LENGTH_PX;
  left_style.height.value = 60.0f;
  left_style.background = wy_color{20, 180, 60, 255};
  WY_TEST_CHECK(wy_box_create(ctx, wy_context_root(ctx), &left_style) != 0);
  wy_style right_style = left_style;
  right_style.left.value = 280.0f;
  right_style.width.value = 30.0f;
  right_style.background = wy_color{30, 60, 200, 255};
  const wy_node right_box = wy_box_create(ctx, wy_context_root(ctx), &right_style);
  WY_TEST_CHECK(right_box != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wy_image* held_a = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &held_a), WY_OK);
  WY_TEST_CHECK(held_a != nullptr);
  if (held_a == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  const SoftwareCapturePixels pixels_a = CopySoftwareCapture(held_a);
  WY_TEST_CHECK(pixels_a.ok);
  WY_TEST_CHECK_EQ(pixels_a.rgba[(static_cast<size_t>(40) * 320 + 290) * 4], 30);
  WY_TEST_CHECK_EQ(pixels_a.rgba[(static_cast<size_t>(40) * 320 + 290) * 4 + 2], 200);

  // Dirty uncommitted frame B while A is still held; B uses a second buffer
  // because the single recycle slot has no buffer until an image is released.
  right_style.background = wy_color{220, 180, 20, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, right_box, &right_style) == WY_OK);
  wy_image* dirty_b = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &dirty_b), WY_OK);
  WY_TEST_CHECK(dirty_b != nullptr);
  if (dirty_b == nullptr) {
    wy_image_release(held_a);
    wy_context_destroy(ctx);
    return;
  }
  const SoftwareCapturePixels pixels_b = CopySoftwareCapture(dirty_b);
  WY_TEST_CHECK(pixels_b.ok);
  WY_TEST_CHECK_EQ(pixels_b.rgba[(static_cast<size_t>(40) * 320 + 290) * 4], 220);
  WY_TEST_CHECK_EQ(pixels_b.rgba[(static_cast<size_t>(40) * 320 + 290) * 4 + 1], 180);

  // Release A before B so the pool keeps A's pixels with A's valid metadata
  // while the retained software frame/tile cache already describes B.
  wy_image_release(held_a);
  wy_image_release(dirty_b);

  wy_image* recaptured = nullptr;
  WY_TEST_CHECK_EQ(wy_context_capture(ctx, &recaptured), WY_OK);
  WY_TEST_CHECK(recaptured != nullptr);
  if (recaptured != nullptr) {
    const SoftwareCapturePixels pixels_c = CopySoftwareCapture(recaptured);
    WY_TEST_CHECK(pixels_c.ok);
    WY_TEST_CHECK(SameSoftwareCapture(pixels_b, pixels_c));
    wy_image_release(recaptured);
  }
  wy_context_destroy(ctx);
}

void TestSoftwareDebugOverlayCaptureReuse() {
  constexpr uint32_t kWidth = 300;
  constexpr uint32_t kHeight = 128;
  auto build_scene = [](wy_context* ctx) {
    wy_style root_style = {};
    wy_style_init(&root_style, sizeof(root_style));
    root_style.background = wy_color{12, 16, 24, 255};
    WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
    wy_style box_style = {};
    wy_style_init(&box_style, sizeof(box_style));
    box_style.position = WY_POSITION_ABSOLUTE;
    box_style.left.kind = WY_LENGTH_PX;
    box_style.left.value = 40.0f;
    box_style.top.kind = WY_LENGTH_PX;
    box_style.top.value = 30.0f;
    box_style.width.kind = WY_LENGTH_PX;
    box_style.width.value = 90.0f;
    box_style.height.kind = WY_LENGTH_PX;
    box_style.height.value = 50.0f;
    box_style.background = wy_color{40, 90, 150, 255};
    for (float& radius : box_style.border_radius) {
      radius = 8.0f;
    }
    WY_TEST_CHECK(wy_box_create(ctx, wy_context_root(ctx), &box_style) != 0);
  };
  auto create_ctx = [&]() {
    wy_config config = {};
    wy_config_init(&config);
    config.width = kWidth;
    config.height = kHeight;
    config.headless = 1;
    config.renderer = WY_RENDERER_SOFTWARE;
    config.allow_software_fallback = 0;
    return wy_context_create(&config);
  };
  auto capture = [&](wy_context* ctx) {
    wy_image* image = nullptr;
    WY_TEST_CHECK_EQ(wy_context_capture(ctx, &image), WY_OK);
    SoftwareCapturePixels pixels = CopySoftwareCapture(image);
    WY_TEST_CHECK(pixels.ok);
    if (image != nullptr) {
      wy_image_release(image);
    }
    return pixels;
  };
  const uint32_t debug_flags = WY_DEBUG_LAYOUT | WY_DEBUG_PAINT | WY_DEBUG_TILES;

  wy_context* clean_ref_ctx = create_ctx();
  WY_TEST_CHECK(clean_ref_ctx != nullptr);
  SoftwareCapturePixels clean_ref;
  if (clean_ref_ctx != nullptr) {
    build_scene(clean_ref_ctx);
    WY_TEST_CHECK(wy_context_commit(clean_ref_ctx, WY_COMMIT_FORCE) != 0);
    clean_ref = capture(clean_ref_ctx);
    wy_context_destroy(clean_ref_ctx);
  }
  wy_context* debug_ref_ctx = create_ctx();
  WY_TEST_CHECK(debug_ref_ctx != nullptr);
  SoftwareCapturePixels debug_ref;
  if (debug_ref_ctx != nullptr) {
    build_scene(debug_ref_ctx);
    wy_context_set_debug_flags(debug_ref_ctx, debug_flags);
    WY_TEST_CHECK(wy_context_commit(debug_ref_ctx, WY_COMMIT_FORCE) != 0);
    debug_ref = capture(debug_ref_ctx);
    wy_context_destroy(debug_ref_ctx);
  }
  WY_TEST_CHECK(clean_ref.ok && debug_ref.ok);
  WY_TEST_CHECK(!SameSoftwareCapture(clean_ref, debug_ref));

  wy_context* ctx = create_ctx();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    build_scene(ctx);
    wy_context_set_debug_flags(ctx, debug_flags);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const SoftwareCapturePixels debug_first = capture(ctx);
    WY_TEST_CHECK(SameSoftwareCapture(debug_first, debug_ref));
    const SoftwareCapturePixels debug_second = capture(ctx);
    WY_TEST_CHECK(SameSoftwareCapture(debug_second, debug_ref));

    wy_context_set_debug_flags(ctx, 0);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const SoftwareCapturePixels clean_after_debug = capture(ctx);
    WY_TEST_CHECK(SameSoftwareCapture(clean_after_debug, clean_ref));
    WY_TEST_CHECK(!SameSoftwareCapture(clean_after_debug, debug_ref));

    wy_context_set_debug_flags(ctx, debug_flags);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const SoftwareCapturePixels debug_after_clean = capture(ctx);
    WY_TEST_CHECK(SameSoftwareCapture(debug_after_clean, debug_ref));
    WY_TEST_CHECK(!SameSoftwareCapture(debug_after_clean, clean_ref));
    wy_context_destroy(ctx);
  }
}

void TestSoftwareCanvasCapture() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  canvas_desc.style.width.kind = WY_LENGTH_PX;
  canvas_desc.style.width.value = 32.0f;
  canvas_desc.style.height.kind = WY_LENGTH_PX;
  canvas_desc.style.height.value = 32.0f;
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &canvas_desc);
  WY_TEST_CHECK(canvas_node != 0);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    wy_canvas_rect(canvas, wy_rect{8, 8, 16, 16}, 0, 0);
    wy_canvas_fill(canvas, wy_color{0, 255, 0, 255}, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }

  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(width == 32);
    WY_TEST_CHECK(height == 32);
    const uint8_t* inside = pixels + static_cast<size_t>(16) * stride + 16 * 4;
    WY_TEST_CHECK(inside[1] > 200);
    WY_TEST_CHECK(inside[0] < 50);
    const uint8_t* outside = pixels + static_cast<size_t>(2) * stride + 2 * 4;
    WY_TEST_CHECK(outside[2] > 200);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestCanvasRecording() {
  wy_context* ctx = wy_context_create(nullptr);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  const wy_node canvas_node = wy_canvas_create(ctx, root, nullptr);
  WY_TEST_CHECK(canvas_node != 0);

  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    wy_canvas_rect(canvas, wy_rect{0, 0, 100, 40}, 8, 8);
    wy_canvas_fill(canvas, wy_color{0, 0, 255, 255}, WY_FILL_NONZERO);
    wy_canvas_circle(canvas, 20, 20, 10);
    wy_canvas_fill(canvas, wy_color{0, 255, 0, 255}, WY_FILL_EVENODD);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }

  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK(wy_context_dump_tree(ctx, &buffer) == WY_OK);
  if (buffer != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"canvas_commands\":4") != std::string::npos);
    wy_buffer_release(buffer);
  }
  wy_context_destroy(ctx);
}

void TestConfigValidation() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 0;
  WY_TEST_CHECK(wy_context_create(&config) == nullptr);
  config.width = 800;
  config.height = -1;
  WY_TEST_CHECK(wy_context_create(&config) == nullptr);
  config.height = 600;
  config.renderer = static_cast<wy_renderer>(99);
  WY_TEST_CHECK(wy_context_create(&config) == nullptr);
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  {
    wy_context* gpu_context = wy_context_create(&config);
    if (gpu_context != nullptr) {
      wy_info gpu_info = {};
      WY_TEST_CHECK(wy_context_get_info(gpu_context, &gpu_info, sizeof(gpu_info)) == WY_OK);
      WY_TEST_CHECK_EQ(gpu_info.renderer, WY_RENDERER_GPU);
      wy_context_destroy(gpu_context);
    }
  }
  config.allow_software_fallback = 1;
  config.renderer = WY_RENDERER_NULL;
  config.max_frames_in_flight = 9;
  WY_TEST_CHECK(wy_context_create(&config) == nullptr);
  config.max_frames_in_flight = 2;

  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx != nullptr) {
    wy_info info = {};
    WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
    WY_TEST_CHECK_EQ(info.renderer, WY_RENDERER_NULL);
    WY_TEST_CHECK(info.driver != nullptr && std::string_view(info.driver) == "null");
    WY_TEST_CHECK(wy_context_get_info(ctx, nullptr, sizeof(wy_info)) == WY_ERR_INVALID_ARGUMENT);
    wy_context_destroy(ctx);
  }
}

void TestResourceValidation() {
  wy_context* ctx = wy_context_create(nullptr);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  const uint8_t pixel[4] = {255, 255, 255, 255};
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = pixel;
  texture_desc.width = 1;
  texture_desc.height = 1;
  texture_desc.stride = 3;
  WY_TEST_CHECK(wy_texture_create(ctx, &texture_desc) == 0);

  texture_desc.stride = 4;
  texture_desc.width = 9000;
  WY_TEST_CHECK(wy_texture_create(ctx, &texture_desc) == 0);

  texture_desc.width = 1;
  texture_desc.format = 99;
  WY_TEST_CHECK(wy_texture_create(ctx, &texture_desc) == 0);

  texture_desc.format = WY_TEXTURE_RGBA8_UNORM;
  const wy_texture first = wy_texture_create(ctx, &texture_desc);
  WY_TEST_CHECK(first != 0);
  wy_texture_release(ctx, first);
  const wy_texture second = wy_texture_create(ctx, &texture_desc);
  WY_TEST_CHECK(second != 0);
  WY_TEST_CHECK(second != first);
  wy_texture_release(ctx, first);
  wy_texture_release(ctx, second);

  WY_TEST_CHECK(wy_image_node_create(ctx, wy_context_root(ctx), 0xdeadbeefu, wy_rect{}, 0) == 0);

  wy_texture_desc valid_texture = {};
  wy_texture_desc_init(&valid_texture);
  valid_texture.pixels = pixel;
  valid_texture.width = 1;
  valid_texture.height = 1;
  const wy_texture texture = wy_texture_create(ctx, &valid_texture);
  WY_TEST_CHECK(texture != 0);
  const wy_node image = wy_image_node_create(ctx, wy_context_root(ctx), texture, wy_rect{}, 0);
  WY_TEST_CHECK(image != 0);
  wy_node_destroy(ctx, image);
  wy_texture_release(ctx, texture);
  wy_context_destroy(ctx);
}

void TestStyleValidation() {
  wy_context* ctx = wy_context_create(nullptr);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = std::numeric_limits<float>::quiet_NaN();
  WY_TEST_CHECK(wy_node_set_style(ctx, root, &style) == WY_ERR_INVALID_ARGUMENT);
  wy_style_init(&style, sizeof(style));
  style.padding[0] = std::numeric_limits<float>::quiet_NaN();
  WY_TEST_CHECK(wy_node_set_style(ctx, root, &style) == WY_ERR_INVALID_ARGUMENT);
  wy_style_init(&style, sizeof(style));
  style.shadow_ambient_blur = -1.0f;
  WY_TEST_CHECK(wy_node_set_style(ctx, root, &style) == WY_ERR_INVALID_ARGUMENT);
  wy_style_init(&style, sizeof(style));
  style.shadow_ambient_offset_x = std::numeric_limits<float>::quiet_NaN();
  WY_TEST_CHECK(wy_node_set_style(ctx, root, &style) == WY_ERR_INVALID_ARGUMENT);

  WY_TEST_CHECK(wy_node_set_estimated_size(ctx, root, std::numeric_limits<float>::quiet_NaN(),
                                           10.0f) == WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK(wy_node_set_lazy(ctx, root, static_cast<wy_lazy_policy>(9), 0.0f) ==
                WY_ERR_INVALID_ARGUMENT);
  wy_context_destroy(ctx);
}

void TestRoundedRectCapture() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);

  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 32.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 32.0f;
  box_style.background = wy_color{255, 0, 0, 255};
  for (float& radius : box_style.border_radius) {
    radius = 16.0f;
  }
  WY_TEST_CHECK(wy_box_create(ctx, wy_context_root(ctx), &box_style) != 0);

  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(width == 32);
    WY_TEST_CHECK(height == 32);
    const uint8_t* corner = pixels + 1 * stride + 1 * 4;
    WY_TEST_CHECK(corner[2] > 200);
    WY_TEST_CHECK(corner[0] < 50);
    const uint8_t* center = pixels + 16 * stride + 16 * 4;
    WY_TEST_CHECK(center[0] > 200);
    WY_TEST_CHECK(center[2] < 50);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestCanvasGradient() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 32.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 32.0f;
  const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    const wy_gradient_stop stops[2] = {{0.0f, wy_color{255, 0, 0, 255}},
                                       {1.0f, wy_color{0, 0, 255, 255}}};
    wy_gradient gradient = {};
    gradient.struct_size = sizeof(gradient);
    gradient.type = WY_GRADIENT_LINEAR;
    gradient.start = wy_point{0.0f, 0.0f};
    gradient.end = wy_point{32.0f, 0.0f};
    gradient.stops = stops;
    gradient.stop_count = 2;
    wy_canvas_rect(canvas, wy_rect{0, 0, 32, 32}, 0, 0);
    wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* left = pixels + 2 * stride + 2 * 4;
    const uint8_t* right = pixels + 2 * stride + 29 * 4;
    WY_TEST_CHECK(left[0] > 180 && left[2] < 80);
    WY_TEST_CHECK(right[2] > 180 && right[0] < 80);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestCanvasClip() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 32.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 32.0f;
  const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    wy_canvas_rect(canvas, wy_rect{8, 8, 16, 16}, 0, 0);
    wy_canvas_clip(canvas, WY_FILL_NONZERO);
    wy_canvas_rect(canvas, wy_rect{0, 0, 32, 32}, 0, 0);
    wy_canvas_fill(canvas, wy_color{255, 0, 0, 255}, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* inside = pixels + 16 * stride + 16 * 4;
    const uint8_t* outside = pixels + 2 * stride + 2 * 4;
    WY_TEST_CHECK(inside[0] > 200 && inside[2] < 50);
    WY_TEST_CHECK(outside[2] > 200 && outside[0] < 50);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestCanvasTransformAndOpacity() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 32.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 32.0f;
  const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    wy_canvas_translate(canvas, 8.0f, 8.0f);
    wy_canvas_set_opacity(canvas, 0.5f);
    wy_canvas_rect(canvas, wy_rect{8, 8, 16, 16}, 0, 0);
    wy_canvas_fill(canvas, wy_color{255, 0, 0, 255}, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* center = pixels + 20 * stride + 20 * 4;
    const uint8_t* corner = pixels + 2 * stride + 2 * 4;
    WY_TEST_CHECK(center[0] > 100 && center[0] < 160);
    WY_TEST_CHECK(center[2] > 100 && center[2] < 160);
    WY_TEST_CHECK(corner[2] > 200 && corner[0] < 50);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestCanvasImageAndBlend() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const uint8_t pixel[4] = {255, 0, 0, 255};
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = pixel;
  texture_desc.width = 1;
  texture_desc.height = 1;
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  WY_TEST_CHECK(texture != 0);

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 32.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 32.0f;
  const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    wy_canvas_set_blend(canvas, WY_BLEND_PLUS);
    wy_canvas_draw_image(canvas, texture, wy_rect{0, 0, 32, 32}, wy_rect{},
                         wy_color{255, 255, 255, 255}, WY_IMAGE_NEAREST);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* center = pixels + 16 * stride + 16 * 4;
    WY_TEST_CHECK(center[0] > 200 && center[2] > 200);
    wy_image_release(image);
  }
  wy_texture_release(ctx, texture);
  wy_context_destroy(ctx);
}

void TestImageNode() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const uint8_t pixel[4] = {0, 255, 0, 255};
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = pixel;
  texture_desc.width = 1;
  texture_desc.height = 1;
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  WY_TEST_CHECK(texture != 0);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 32.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 32.0f;
  const wy_node image_node =
      wy_image_node_create(ctx, wy_context_root(ctx), texture, wy_rect{}, WY_FIT_STRETCH);
  WY_TEST_CHECK(image_node != 0);
  WY_TEST_CHECK(wy_node_set_style(ctx, image_node, &style) == WY_OK);
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* center = pixels + 16 * stride + 16 * 4;
    WY_TEST_CHECK(center[1] > 200 && center[0] < 50);
    wy_image_release(image);
  }
  wy_texture_release(ctx, texture);
  wy_context_destroy(ctx);
}

void TestNodeOpacityTransformAndShadow() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 16.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 16.0f;
  box_style.background = wy_color{255, 0, 0, 255};
  box_style.opacity = 0.5f;
  box_style.transform[4] = 8.0f;
  box_style.transform[5] = 8.0f;
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &box_style);
  WY_TEST_CHECK(box != 0);

  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* center = pixels + 16 * stride + 16 * 4;
    const uint8_t* corner = pixels + 2 * stride + 2 * 4;
    WY_TEST_CHECK(center[0] > 100 && center[0] < 160);
    WY_TEST_CHECK(center[2] > 100 && center[2] < 160);
    WY_TEST_CHECK(corner[2] > 200 && corner[0] < 50);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestCanvasDashAndBlur() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 32.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 32.0f;
  const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    wy_canvas_set_blur(canvas, 1.0f);
    wy_canvas_set_shadow(canvas, 2.0f, 2.0f, 2.0f, wy_color{0, 0, 0, 255});
    wy_stroke stroke = {};
    stroke.struct_size = sizeof(stroke);
    stroke.width = 2.0f;
    stroke.color = wy_color{255, 0, 0, 255};
    stroke.cap = WY_CAP_ROUND;
    stroke.join = WY_JOIN_ROUND;
    const float dash[2] = {4.0f, 4.0f};
    stroke.dash = dash;
    stroke.dash_count = 2;
    wy_canvas_move_to(canvas, 4.0f, 16.0f);
    wy_canvas_line_to(canvas, 28.0f, 16.0f);
    wy_canvas_stroke(canvas, &stroke);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    bool found_red = false;
    for (int x = 4; x < 28; ++x) {
      const uint8_t* pixel = pixels + 16 * stride + x * 4;
      if (pixel[0] > 100 && pixel[2] < 100) {
        found_red = true;
        break;
      }
    }
    WY_TEST_CHECK(found_red);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestTextCapture() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 64;
  config.height = 64;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 0, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 32.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  const wy_node text = wy_text_create(ctx, wy_context_root(ctx), "A", 1, &text_style);
  WY_TEST_CHECK(text != 0);
  WY_TEST_CHECK(wy_node_set_estimated_size(ctx, text, 32.0f, 32.0f) == WY_OK);

  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    bool found = false;
    for (uint32_t y = 0; y < height && !found; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + x * 4;
        if (pixel[0] > 128 && pixel[1] > 128 && pixel[2] > 128) {
          found = true;
          break;
        }
      }
    }
    WY_TEST_CHECK(found);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestUnicodeFontFallback() {
#if defined(_WIN32)
  wy_config config = {};
  wy_config_init(&config);
  config.width = 160;
  config.height = 80;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 0, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 36.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  const char kText[] = "\xe4\xb8\xad\xe6\x96\x87";
  const wy_node text =
      wy_text_create(ctx, wy_context_root(ctx), kText, sizeof(kText) - 1, &text_style);
  WY_TEST_CHECK(text != 0);
  WY_TEST_CHECK(wy_node_set_estimated_size(ctx, text, 100.0f, 48.0f) == WY_OK);
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    bool found = false;
    for (uint32_t y = 0; y < height && !found; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t* pixel = pixels + static_cast<size_t>(y) * stride + x * 4;
        if (pixel[0] > 100 && pixel[1] > 100 && pixel[2] > 100) {
          found = true;
          break;
        }
      }
    }
    WY_TEST_CHECK(found);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
#endif
}

void TestCanvasEllipseAndSaveRestore() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 32.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 32.0f;
  const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    wy_canvas_begin_path(canvas);
    wy_canvas_ellipse(canvas, 16.0f, 16.0f, 8.0f, 5.0f);
    wy_canvas_fill(canvas, wy_color{255, 0, 0, 255}, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_save(canvas) == WY_OK);
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{8, 8, 16, 16}, 0, 0);
    wy_canvas_clip(canvas, WY_FILL_NONZERO);
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{0, 0, 32, 32}, 0, 0);
    wy_canvas_fill(canvas, wy_color{255, 255, 0, 255}, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_restore(canvas) == WY_OK);
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{0, 0, 4, 4}, 0, 0);
    wy_canvas_fill(canvas, wy_color{0, 255, 0, 255}, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* center = pixels + 16 * stride + 16 * 4;
    const uint8_t* corner = pixels + 2 * stride + 2 * 4;
    WY_TEST_CHECK(center[0] > 150 && center[1] > 150 && center[2] < 100);
    WY_TEST_CHECK(corner[1] > 200 && corner[0] < 100);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestRadialGradientAndNinePatch() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 32.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 32.0f;
  const wy_node node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    const wy_gradient_stop stops[2] = {{0.0f, wy_color{255, 0, 0, 255}},
                                       {1.0f, wy_color{0, 0, 255, 255}}};
    wy_gradient gradient = {};
    gradient.struct_size = sizeof(gradient);
    gradient.type = WY_GRADIENT_RADIAL;
    gradient.start = wy_point{16.0f, 16.0f};
    gradient.radius = 16.0f;
    gradient.stops = stops;
    gradient.stop_count = 2;
    wy_canvas_rect(canvas, wy_rect{0, 0, 32, 32}, 0, 0);
    wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* center = pixels + 16 * stride + 16 * 4;
    const uint8_t* corner = pixels + 1 * stride + 1 * 4;
    WY_TEST_CHECK(center[0] > 180 && center[2] < 80);
    WY_TEST_CHECK(corner[2] > 180 && corner[0] < 80);
    wy_image_release(image);
  }

  uint8_t patch[3 * 3 * 4] = {};
  for (int y = 0; y < 3; ++y) {
    for (int x = 0; x < 3; ++x) {
      const int index = (y * 3 + x) * 4;
      const wy_color color = (x == 1 && y == 1)   ? wy_color{0, 0, 255, 255}
                             : (x == 1 || y == 1) ? wy_color{0, 255, 0, 255}
                                                  : wy_color{255, 0, 0, 255};
      patch[index] = color.r;
      patch[index + 1] = color.g;
      patch[index + 2] = color.b;
      patch[index + 3] = color.a;
    }
  }
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = patch;
  texture_desc.width = 3;
  texture_desc.height = 3;
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  WY_TEST_CHECK(texture != 0);
  wy_canvas* second = wy_canvas_begin(ctx, node);
  WY_TEST_CHECK(second != nullptr);
  if (second != nullptr) {
    wy_canvas_begin_path(second);
    wy_canvas_draw_image_nine(second, texture, wy_rect{0, 0, 32, 32}, wy_rect{0, 0, 3, 3},
                              wy_insets{1, 1, 1, 1}, wy_color{255, 255, 255, 255},
                              WY_IMAGE_NEAREST);
    WY_TEST_CHECK(wy_canvas_end(second) == WY_OK);
  }
  wy_image* patch_image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &patch_image) == WY_OK);
  WY_TEST_CHECK(patch_image != nullptr);
  if (patch_image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(patch_image, &width, &height, &stride);
    const uint8_t* corner = pixels + 0 * stride + 0 * 4;
    const uint8_t* center = pixels + 16 * stride + 16 * 4;
    WY_TEST_CHECK(corner[0] > 180 && corner[2] < 80);
    WY_TEST_CHECK(center[2] > 180 && center[0] < 80);
    wy_image_release(patch_image);
  }
  wy_texture_release(ctx, texture);
  wy_context_destroy(ctx);
}

void TestAntialiasDefault() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 0.5f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 0.5f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 10.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 10.0f;
  box_style.background = wy_color{255, 0, 0, 255};
  WY_TEST_CHECK(wy_box_create(ctx, wy_context_root(ctx), &box_style) != 0);

  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    const uint8_t* outside = pixels + 0 * stride + 0 * 4;
    const uint8_t* inside = pixels + 2 * stride + 2 * 4;
    WY_TEST_CHECK(outside[0] < 50 && outside[2] > 200);
    WY_TEST_CHECK(inside[0] > 200 && inside[2] < 50);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);

  // Curved shapes keep antialiased edge coverage under the default renderer.
  config.width = 32;
  config.height = 32;
  ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_canvas_desc desc = {};
  wy_canvas_desc_init(&desc, sizeof(desc));
  desc.style.width.kind = WY_LENGTH_PX;
  desc.style.width.value = 32.0f;
  desc.style.height.kind = WY_LENGTH_PX;
  desc.style.height.value = 32.0f;
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &desc);
  WY_TEST_CHECK(canvas_node != 0);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  WY_TEST_CHECK(canvas != nullptr);
  if (canvas != nullptr) {
    wy_canvas_begin_path(canvas);
    wy_canvas_circle(canvas, 16.0f, 16.0f, 6.0f);
    wy_canvas_fill(canvas, wy_color{255, 0, 0, 255}, WY_FILL_NONZERO);
    WY_TEST_CHECK(wy_canvas_end(canvas) == WY_OK);
  }
  image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    bool found_partial = false;
    for (uint32_t y = 0; y < height && !found_partial; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t* pixel =
            pixels + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
        if (pixel[0] > 30 && pixel[0] < 225 && pixel[2] > 30 && pixel[2] < 225) {
          found_partial = true;
          break;
        }
      }
    }
    WY_TEST_CHECK(found_partial);
    wy_image_release(image);
  }
  wy_context_destroy(ctx);
}

void TestContentScale() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 16;
  config.height = 16;
  config.content_scale = 2.0f;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{255, 0, 0, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(width == 32);
    WY_TEST_CHECK(height == 32);
    WY_TEST_CHECK(pixels[0] > 200 && pixels[1] < 50);
    wy_image_release(image);
  }
  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK_EQ(info.pixel_width, 32);
  WY_TEST_CHECK(info.display_scale == 2.0f);
  wy_context_destroy(ctx);
}

void TestContextResizeAndLetterbox() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 20;
  config.height = 20;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{255, 0, 0, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
  WY_TEST_CHECK(wy_context_resize(ctx, 20, 20, 40, 30, 1.5f) == WY_OK);
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(width == 40);
    WY_TEST_CHECK(height == 30);
    if (pixels != nullptr) {
      WY_TEST_CHECK(pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 0);
      const uint8_t* center = pixels + static_cast<size_t>(15) * stride + 20 * 4;
      WY_TEST_CHECK(center[0] > 200 && center[1] < 50);
    }
    wy_image_release(image);
  }
  wy_info info = {};
  WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
  WY_TEST_CHECK_EQ(info.pixel_width, 40);
  WY_TEST_CHECK_EQ(info.pixel_height, 30);
  WY_TEST_CHECK(wy_context_resize(ctx, 0, 20, 40, 30, 1.0f) == WY_ERR_INVALID_ARGUMENT);
  wy_context_destroy(ctx);
}

void TestRetainedSettersInvalidateOnlyWhatChanged() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_COLUMN;
  root_style.width = wy_length{WY_LENGTH_PERCENT, 100.0f};
  root_style.height = wy_length{WY_LENGTH_PERCENT, 100.0f};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);

  wy_style card_style = {};
  wy_style_init(&card_style, sizeof(card_style));
  card_style.display = WY_DISPLAY_COLUMN;
  card_style.width = wy_length{WY_LENGTH_PX, 220.0f};
  card_style.height = wy_length{WY_LENGTH_PX, 60.0f};
  card_style.background = wy_color{255, 255, 255, 255};
  const wy_node card = wy_box_create(ctx, wy_context_root(ctx), &card_style);
  WY_TEST_CHECK(card != 0);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 14.0f;
  text_style.line_height = 20.0f;
  text_style.wrap = 1;
  text_style.color = wy_color{50, 50, 51, 255};
  const wy_node text = wy_text_create(ctx, card, "Retained layout", 15, &text_style);
  WY_TEST_CHECK(text != 0);
  if (card == 0 || text == 0) {
    wy_context_destroy(ctx);
    return;
  }

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_scale_info info = {};
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &info) == WY_OK);
  WY_TEST_CHECK_EQ(info.layout_passes, 1);
  uint64_t passes = info.layout_passes;
  uint64_t skips = info.layout_skips;

  // Repeating a state assignment must not dirty or relayout the tree.
  WY_TEST_CHECK(wy_node_set_style(ctx, card, &card_style) == WY_OK);
  WY_TEST_CHECK(wy_node_set_text_style(ctx, text, &text_style) == WY_OK);
  WY_TEST_CHECK(wy_node_set_visible(ctx, card, 1) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &info) == WY_OK);
  WY_TEST_CHECK_EQ(info.layout_passes, passes);
  WY_TEST_CHECK_EQ(info.layout_skips, skips + 1);
  ++skips;

  // Paint-only style updates (hover, press, scroll transform, opacity) repaint
  // without rerunning text measurement or box layout.
  wy_style paint_style = card_style;
  paint_style.background = wy_color{240, 248, 244, 255};
  paint_style.border_radius[0] = 8.0f;
  paint_style.opacity = 0.75f;
  paint_style.transform[4] = 6.0f;
  paint_style.transform[5] = 9.0f;
  paint_style.shadow_color = wy_color{0, 0, 0, 40};
  paint_style.shadow_blur = 2.0f;
  WY_TEST_CHECK(wy_node_set_style(ctx, card, &paint_style) == WY_OK);
  wy_text_style paint_text = text_style;
  paint_text.color = wy_color{7, 193, 96, 255};
  WY_TEST_CHECK(wy_node_set_text_style(ctx, text, &paint_text) == WY_OK);
  WY_TEST_CHECK(wy_node_set_enabled(ctx, card, 0) == WY_OK);
  WY_TEST_CHECK(wy_node_set_visible(ctx, card, 0) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &info) == WY_OK);
  WY_TEST_CHECK_EQ(info.layout_passes, passes);
  WY_TEST_CHECK_EQ(info.layout_skips, skips + 1);
  ++skips;

  // Geometry updates still reflow.
  wy_style wide_style = paint_style;
  wide_style.width = wy_length{WY_LENGTH_PX, 240.0f};
  WY_TEST_CHECK(wy_node_set_style(ctx, card, &wide_style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &info) == WY_OK);
  WY_TEST_CHECK_EQ(info.layout_passes, passes + 1);
  ++passes;

  // Text metric updates still reflow.
  wy_text_style big_text = paint_text;
  big_text.size = 18.0f;
  WY_TEST_CHECK(wy_node_set_text_style(ctx, text, &big_text) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wy_context_get_scale_info(ctx, &info) == WY_OK);
  WY_TEST_CHECK_EQ(info.layout_passes, passes + 1);

  wy_context_destroy(ctx);
}

int CountEvent(void* user, const wy_event* event) {
  auto* count = static_cast<int*>(user);
  if (event != nullptr && event->struct_size == sizeof(wy_event)) {
    ++(*count);
  }
  return 0;
}

void TestDebugEventsAndFlags() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 100;
  config.height = 100;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 100.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 100.0f;
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &box_style);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);

  int count = 0;
  WY_TEST_CHECK(
      wy_node_on_event(ctx, box,
                       WY_EVENT_MASK(WY_EVENT_POINTER_DOWN) | WY_EVENT_MASK(WY_EVENT_KEY_DOWN) |
                           WY_EVENT_MASK(WY_EVENT_TEXT_INPUT) |
                           WY_EVENT_MASK(WY_EVENT_TEXT_EDITING) | WY_EVENT_MASK(WY_EVENT_WHEEL),
                       CountEvent, &count) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 50.0f, 50.0f, 1) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, 65, 0) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_text(ctx, "hi", 2) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_text_editing(ctx, "ni", 2, 1, 1, 0, 2) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_wheel(ctx, 50.0f, 50.0f, 0.0f, 1.0f, 0) == WY_OK);
  WY_TEST_CHECK_EQ(count, 5);

  wy_buffer* events = nullptr;
  WY_TEST_CHECK(wy_context_dump_events(ctx, &events) == WY_OK);
  if (events != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(events, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"type\":8") != std::string::npos);
    WY_TEST_CHECK(json.find("\"text\":\"hi\"") != std::string::npos);
    WY_TEST_CHECK(json.find("\"type\":9") != std::string::npos);
    WY_TEST_CHECK(json.find("\"composition_end\":2") != std::string::npos);
    wy_buffer_release(events);
  }
  WY_TEST_CHECK(wy_context_inject_pointer(ctx, WY_EVENT_KEY_DOWN, 1.0f, 1.0f, 0) ==
                WY_ERR_INVALID_ARGUMENT);
  wy_context_clear_events(ctx);
  WY_TEST_CHECK(wy_context_dump_events(ctx, &events) == WY_OK);
  if (events != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(events, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"events\":[]") != std::string::npos);
    wy_buffer_release(events);
  }

  const char* replay_path = "wenyi_test_events.jsonl";
  {
    std::ofstream replay(replay_path);
    replay << "{\"type\":0,\"x\":50,\"y\":50,\"button\":1}\n";
    replay << "{\"type\":6,\"key\":66,\"modifiers\":0}\n";
    replay << "{\"type\":8,\"text\":\"replay\"}\n";
    replay << "{\"type\":9,\"text\":\"ni\",\"selection_start\":1,\"selection_end\":1,"
              "\"composition_start\":0,\"composition_end\":2}\n";
    replay << "{\"type\":5,\"x\":50,\"y\":50,\"dx\":0,\"dy\":1}\n";
  }
  wy_context_clear_events(ctx);
  count = 0;
  WY_TEST_CHECK(wy_context_replay_events(ctx, replay_path) == WY_OK);
  WY_TEST_CHECK_EQ(count, 5);
  std::remove(replay_path);

  WY_TEST_CHECK_EQ(wy_context_get_debug_flags(ctx), 0u);
  wy_context_set_debug_flags(ctx, WY_DEBUG_LAYOUT | WY_DEBUG_PAINT);
  WY_TEST_CHECK_EQ(wy_context_get_debug_flags(ctx), WY_DEBUG_LAYOUT | WY_DEBUG_PAINT);
  wy_context_destroy(ctx);
}

struct ReentrantHookState {
  wy_context* ctx = nullptr;
  wy_node node = 0;
  int primary_calls = 0;
  int secondary_calls = 0;
  int added = 0;
};

int CountReentrantSecondaryHook(void* user, const wy_event*) {
  auto* state = static_cast<ReentrantHookState*>(user);
  if (state != nullptr) {
    ++state->secondary_calls;
  }
  return 0;
}

int AddReentrantSecondaryHook(void* user, const wy_event*) {
  auto* state = static_cast<ReentrantHookState*>(user);
  if (state == nullptr) {
    return 0;
  }
  ++state->primary_calls;
  if (state->added == 0) {
    state->added = 1;
    WY_TEST_CHECK(wy_node_on_event(state->ctx, state->node, WY_EVENT_MASK(WY_EVENT_POINTER_DOWN),
                                   CountReentrantSecondaryHook, state) == WY_OK);
  }
  return 0;
}

void TestPointerInjectionEx() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 100;
  config.height = 100;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 100.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 100.0f;
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &box_style);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);

  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 50.0f, 50.0f, 1,
                                                WY_POINTER_TYPE_TOUCH, 7, 0.5f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_MOVE, 60.0f, 50.0f, 1,
                                                WY_POINTER_TYPE_PEN, 9, 0.75f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, 60.0f, 50.0f, 1,
                                                WY_POINTER_TYPE_TOUCH, 7, 0.0f),
                   WY_OK);
  // Legacy pointer injection keeps mouse/pointer_id 0/pressure 0 semantics.
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 40.0f, 40.0f, 0), WY_OK);

  wy_buffer* events = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_events(ctx, &events), WY_OK);
  if (events != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(events, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"pointer_type\":1") != std::string::npos);
    WY_TEST_CHECK(json.find("\"pointer_id\":7") != std::string::npos);
    WY_TEST_CHECK(json.find("\"pressure\":0.5") != std::string::npos);
    WY_TEST_CHECK(json.find("\"pointer_type\":2") != std::string::npos);
    WY_TEST_CHECK(json.find("\"pointer_id\":9") != std::string::npos);
    WY_TEST_CHECK(json.find("\"pressure\":0.75") != std::string::npos);
    WY_TEST_CHECK(json.find("\"pointer_type\":0") != std::string::npos);
    wy_buffer_release(events);
  }

  WY_TEST_CHECK_EQ(
      wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 10.0f, 10.0f, 1, 99, 0, 0.0f),
      WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 10.0f, 10.0f, 1,
                                                WY_POINTER_TYPE_TOUCH, -1, 0.0f),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 10.0f, 10.0f, 1,
                                                WY_POINTER_TYPE_TOUCH, 1, 1.5f),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 10.0f, 10.0f, 1,
                                                WY_POINTER_TYPE_TOUCH, 1, -0.1f),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 10.0f, 10.0f, 1,
                                                WY_POINTER_TYPE_TOUCH, 1,
                                                std::numeric_limits<float>::quiet_NaN()),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_KEY_DOWN, 10.0f, 10.0f, 1,
                                                WY_POINTER_TYPE_MOUSE, 0, 0.0f),
                   WY_ERR_INVALID_ARGUMENT);

  wy_context_destroy(ctx);
  (void)box;
}

void TestEventHookReentrancy() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 100;
  config.height = 100;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 100.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 100.0f;
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &style);
  WY_TEST_CHECK(box != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  ReentrantHookState state;
  state.ctx = ctx;
  state.node = box;
  WY_TEST_CHECK(wy_node_on_event(ctx, box, WY_EVENT_MASK(WY_EVENT_POINTER_DOWN),
                                 AddReentrantSecondaryHook, &state) == WY_OK);
  WY_TEST_CHECK(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 50.0f, 50.0f, 1) == WY_OK);
  WY_TEST_CHECK_EQ(state.primary_calls, 1);
  WY_TEST_CHECK_EQ(state.secondary_calls, 0);
  WY_TEST_CHECK(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 50.0f, 50.0f, 1) == WY_OK);
  WY_TEST_CHECK_EQ(state.primary_calls, 2);
  WY_TEST_CHECK_EQ(state.secondary_calls, 1);
  wy_context_destroy(ctx);
}

void TestDebugArtifacts() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 32;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 255, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  const std::string oversized_name((size_t{1} << 20) + 1, 'n');
  WY_TEST_CHECK(wy_node_set_debug_name(ctx, wy_context_root(ctx), oversized_name.c_str()) ==
                WY_ERR_INVALID_ARGUMENT);
  const char* bmp_path = "wenyi_test_capture.bmp";
  WY_TEST_CHECK(wy_context_capture_bmp(ctx, bmp_path) == WY_OK);
  std::ifstream bmp(bmp_path, std::ios::binary | std::ios::ate);
  WY_TEST_CHECK(bmp.good());
  if (bmp.good()) {
    WY_TEST_CHECK(bmp.tellg() > 54);
  }
  bmp.close();
  std::remove(bmp_path);
  wy_frame_stats stats = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK(stats.draw_calls > 0);
  WY_TEST_CHECK(stats.tile_count > 0);
  WY_TEST_CHECK_EQ(stats.tile_cache_misses, stats.tile_count);
  WY_TEST_CHECK((stats.timing_capabilities & WY_TIMING_CAP_CPU_RASTER) != 0);
  WY_TEST_CHECK(stats.raster_us > 0);
  WY_TEST_CHECK_EQ(stats.gpu_timing_valid, 0u);
  const uint32_t first_damage = wy_context_get_damage_rects(ctx, nullptr, 0);
  WY_TEST_CHECK(first_damage > 0);

  WY_TEST_CHECK(wy_context_capture_bmp(ctx, "wenyi_test_capture_2.bmp") == WY_OK);
  std::remove("wenyi_test_capture_2.bmp");
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK_EQ(stats.tile_cache_hits, stats.tile_count);
  WY_TEST_CHECK_EQ(stats.tile_cache_misses, 0u);
  WY_TEST_CHECK_EQ(stats.tile_rasterized, 0u);
  WY_TEST_CHECK_EQ(wy_context_get_damage_rects(ctx, nullptr, 0), 0u);

  wy_buffer* tree = nullptr;
  WY_TEST_CHECK(wy_context_dump_tree(ctx, &tree) == WY_OK);
  if (tree != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(tree, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"style\":") != std::string::npos);
    WY_TEST_CHECK(json.find("\"text_style\":") != std::string::npos);
    wy_buffer_release(tree);
  }

  wy_buffer* display = nullptr;
  WY_TEST_CHECK(wy_context_dump_display_list(ctx, &display) == WY_OK);
  if (display != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(display, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"commands\":") != std::string::npos);
    WY_TEST_CHECK(json.find("\"kind\":\"rect\"") != std::string::npos);
    wy_buffer_release(display);
  }
  wy_context_destroy(ctx);
}

void TestTextIntrinsicLayout() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 120;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = 20.0f;
  const wy_node text = wy_text_create(ctx, wy_context_root(ctx), "Intrinsic text", 14, &style);
  WY_TEST_CHECK(text != 0);
  wy_style layout_style = {};
  wy_style_init(&layout_style, sizeof(layout_style));
  layout_style.align_self = WY_ALIGN_START;
  WY_TEST_CHECK(wy_node_set_style(ctx, text, &layout_style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 1);
  const wy_rect layout = wy_node_get_layout(ctx, text);
  WY_TEST_CHECK(layout.w > 40.0f);
  WY_TEST_CHECK(layout.h >= 20.0f);
  // A text change with identical style must invalidate the per-node text
  // metrics cache used by reflow.
  const std::string longer = "Intrinsic text with a much longer replacement run";
  WY_TEST_CHECK(wy_node_set_text(ctx, text, longer.data(), static_cast<uint32_t>(longer.size())) ==
                WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) == 2);
  const wy_rect relaid = wy_node_get_layout(ctx, text);
  WY_TEST_CHECK(relaid.w > layout.w + 10.0f);
  WY_TEST_CHECK(relaid.h >= layout.h);
  wy_context_destroy(ctx);
}

void TestSnapshotZOrderAndReuse() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 64;
  config.height = 64;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_node root = wy_context_root(ctx);
  auto make_box = [&](wy_color color, int32_t z_index) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 8.0f;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = 8.0f;
    style.background = color;
    style.z_index = z_index;
    return wy_box_create(ctx, root, &style);
  };
  const wy_node red = make_box(wy_color{255, 0, 0, 255}, 0);
  const wy_node green = make_box(wy_color{0, 255, 0, 255}, 2);
  const wy_node blue = make_box(wy_color{0, 0, 255, 255}, 1);
  WY_TEST_CHECK(red != 0 && green != 0 && blue != 0);

  auto color_order = [&]() {
    std::vector<uint32_t> order;
    for (const wenyi::PaintCommand& command : ctx->frame->commands) {
      if (command.kind != wenyi::PaintCommandKind::kRect) {
        continue;
      }
      const wy_color color = command.rect.color;
      order.push_back((static_cast<uint32_t>(color.r) << 16) |
                      (static_cast<uint32_t>(color.g) << 8) | static_cast<uint32_t>(color.b));
    }
    return order;
  };

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == 1);
  WY_TEST_CHECK(color_order() == std::vector<uint32_t>({0xff0000, 0x0000ff, 0x00ff00}));

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 8.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 8.0f;
  style.background = wy_color{255, 255, 0, 255};
  style.z_index = 0;
  WY_TEST_CHECK(wy_node_set_style(ctx, red, &style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == 2);
  WY_TEST_CHECK(color_order() == std::vector<uint32_t>({0xffff00, 0x0000ff, 0x00ff00}));

  // Recycle the oldest snapshot and exercise re-emission after z-order changes.
  style.background = wy_color{0, 255, 0, 255};
  style.z_index = -1;
  WY_TEST_CHECK(wy_node_set_style(ctx, green, &style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == 3);
  WY_TEST_CHECK(color_order() == std::vector<uint32_t>({0x00ff00, 0xffff00, 0x0000ff}));

  style.background = wy_color{0, 0, 255, 255};
  style.z_index = -2;
  WY_TEST_CHECK(wy_node_set_style(ctx, blue, &style) == WY_OK);
  style.background = wy_color{255, 255, 0, 255};
  style.z_index = 2;
  WY_TEST_CHECK(wy_node_set_style(ctx, red, &style) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == 4);
  WY_TEST_CHECK(color_order() == std::vector<uint32_t>({0x0000ff, 0x00ff00, 0xffff00}));
  wy_context_destroy(ctx);
}

bool SnapshotHasRect(const wenyi::FrameSnapshot& snapshot, wy_color color, float width,
                     float min_height, const wy_rect& within) {
  for (const wenyi::PaintCommand& command : snapshot.commands) {
    if (command.kind != wenyi::PaintCommandKind::kRect) {
      continue;
    }
    const wy_rect& rect = command.rect.rect;
    const wy_color& actual = command.rect.color;
    if (actual.r != color.r || actual.g != color.g || actual.b != color.b || actual.a != color.a) {
      continue;
    }
    if (width > 0.0f && std::fabs(rect.w - width) > 0.01f) {
      continue;
    }
    if (rect.h < min_height) {
      continue;
    }
    if (rect.x < within.x - 0.5f || rect.y < within.y - 0.5f ||
        rect.x + rect.w > within.x + within.w + 0.5f ||
        rect.y + rect.h > within.y + within.h + 0.5f) {
      continue;
    }
    return true;
  }
  return false;
}

wy_component CreateEditorComponent(wy_context* ctx, wy_component parent, const wy_style& style,
                                   const wy_text_style& text_style) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = parent;
  desc.style = &style;
  desc.text_style = &text_style;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

void TestTextInputCaretAndSelection() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 260;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style editor_style = {};
  wy_style_init(&editor_style, sizeof(editor_style));
  editor_style.width.kind = WY_LENGTH_PX;
  editor_style.width.value = 240.0f;
  editor_style.height.kind = WY_LENGTH_PX;
  editor_style.height.value = 32.0f;
  editor_style.padding[1] = 8.0f;
  editor_style.padding[3] = 8.0f;
  editor_style.border_width[0] = editor_style.border_width[1] = editor_style.border_width[2] =
      editor_style.border_width[3] = 1.0f;
  editor_style.border_color = wy_color{0x76, 0x76, 0x76, 255};
  editor_style.background = wy_color{255, 255, 255, 255};
  wy_text_style editor_text = {};
  wy_text_style_init(&editor_text);
  editor_text.size = 14.0f;
  editor_text.line_height = 19.6f;
  editor_text.color = wy_color{0, 0, 0, 255};
  editor_text.wrap = 0;

  wy_component decorated = CreateEditorComponent(ctx, root, editor_style, editor_text);
  wy_component clickable = CreateEditorComponent(ctx, root, editor_style, editor_text);
  wy_component locked = CreateEditorComponent(ctx, root, editor_style, editor_text);
  wy_component composing = CreateEditorComponent(ctx, root, editor_style, editor_text);
  WY_TEST_CHECK(decorated != 0 && clickable != 0 && locked != 0 && composing != 0);

  const char* text = "abcdef";
  for (wy_component editor : {decorated, clickable, locked, composing}) {
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, editor, WY_PROP_TEXT, text, 6), WY_OK);
  }
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, decorated, WY_PROP_CARET, 2), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, decorated, WY_PROP_SELECTION_START, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, decorated, WY_PROP_SELECTION_END, 4), WY_OK);
  wy_value focused = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, locked, WY_PROP_READ_ONLY, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, locked, WY_PROP_CARET, 1), WY_OK);
  // Focus the read-only field first: it must never paint an active caret.
  WY_TEST_CHECK_EQ(wy_component_set(ctx, locked, WY_PROP_FOCUSED, &focused), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_NONE), 1);

  const wenyi::Node* locked_node = wenyi::FindNode(ctx, locked);
  WY_TEST_CHECK(locked_node != nullptr);
  {
    const std::unique_ptr<wenyi::FrameSnapshot> read_only_snapshot = wenyi::BuildFrameSnapshot(ctx);
    WY_TEST_CHECK(read_only_snapshot != nullptr);
    if (read_only_snapshot != nullptr && locked_node != nullptr) {
      WY_TEST_CHECK(!SnapshotHasRect(*read_only_snapshot, wy_color{0, 0, 0, 255}, 1.0f, 4.0f,
                                     locked_node->layout));
    }
  }

  // Focus the decorated editable field and re-layout for caret paint.
  WY_TEST_CHECK_EQ(wy_component_set(ctx, decorated, WY_PROP_FOCUSED, &focused), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE), 2);

  wenyi::ComponentData* decorated_data = wenyi::DataFor(ctx, decorated);
  WY_TEST_CHECK(decorated_data != nullptr);
  if (decorated_data == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  const wenyi::Node* decorated_node = wenyi::FindNode(ctx, decorated);
  WY_TEST_CHECK(decorated_node != nullptr);
  WY_TEST_CHECK(decorated_data->text_node != 0);
  if (decorated_node != nullptr) {
    // Single-line inputs and text areas clip their painted content.
    WY_TEST_CHECK(decorated_node->style.overflow_x == WY_OVERFLOW_HIDDEN);
    WY_TEST_CHECK(decorated_node->style.overflow_y == WY_OVERFLOW_HIDDEN);
    // Caret metrics come from the painted text box, inside the host border box.
    WY_TEST_CHECK(decorated_data->caret_rect.w == 1.0f);
    WY_TEST_CHECK(decorated_data->caret_rect.h > 4.0f);
    WY_TEST_CHECK(decorated_data->caret_rect.x >= decorated_node->layout.x);
    WY_TEST_CHECK(decorated_data->caret_rect.x <=
                  decorated_node->layout.x + decorated_node->layout.w);
    WY_TEST_CHECK(decorated_data->caret_rect.y >= decorated_node->layout.y);
    WY_TEST_CHECK(decorated_data->caret_rect.y <
                  decorated_node->layout.y + decorated_node->layout.h);

    wy_value caret_rect = wy_value_zero();
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, decorated, WY_QUERY_CARET_RECT, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<wy_rect*>(user) = item->value.rect;
                           return WY_QUERY_STOP;
                         },
                         &caret_rect.rect),
                     WY_OK);
    WY_TEST_CHECK(std::fabs(caret_rect.rect.x - decorated_data->caret_rect.x) < 0.01f);
    WY_TEST_CHECK(caret_rect.rect.w == 1.0f);

    const std::unique_ptr<wenyi::FrameSnapshot> snapshot = wenyi::BuildFrameSnapshot(ctx);
    WY_TEST_CHECK(snapshot != nullptr);
    if (snapshot != nullptr) {
      // Black caret bar inside the focused input.
      WY_TEST_CHECK(
          SnapshotHasRect(*snapshot, wy_color{0, 0, 0, 255}, 1.0f, 4.0f, decorated_node->layout));
      // Gray translucent selection behind the text.
      WY_TEST_CHECK(SnapshotHasRect(*snapshot, wy_color{0x9E, 0x9E, 0x9E, 0x80}, 0.0f, 4.0f,
                                    decorated_node->layout));
      // A read-only field never paints an active caret.
      if (locked_node != nullptr) {
        WY_TEST_CHECK(
            !SnapshotHasRect(*snapshot, wy_color{0, 0, 0, 255}, 1.0f, 4.0f, locked_node->layout));
      }
      // Nothing paints outside the single-line input box.
      for (const wenyi::PaintCommand& command : snapshot->commands) {
        if (command.kind != wenyi::PaintCommandKind::kRect) {
          continue;
        }
        if (command.rect.rect.w == 1.0f && command.rect.color.a == 255 &&
            command.rect.color.r == 0 && command.rect.color.g == 0 && command.rect.color.b == 0) {
          WY_TEST_CHECK(command.rect.rect.x + command.rect.rect.w <=
                        decorated_node->layout.x + decorated_node->layout.w + 0.5f);
        }
      }
    }
  }

  // Pointer hit-testing: clicking the right edge puts the caret after the text.
  const wenyi::Node* clickable_node = wenyi::FindNode(ctx, clickable);
  WY_TEST_CHECK(clickable_node != nullptr);
  if (clickable_node != nullptr) {
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN,
                                  clickable_node->layout.x + clickable_node->layout.w - 3.0f,
                                  clickable_node->layout.y + clickable_node->layout.h * 0.5f, 1),
        WY_OK);
    wy_value caret = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, clickable, WY_PROP_CARET, &caret), WY_OK);
    WY_TEST_CHECK_EQ(caret.i64, 6);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, clickable_node->layout.x + 2.0f,
                                  clickable_node->layout.y + clickable_node->layout.h * 0.5f, 1),
        WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_CANCEL, 0.0f, 0.0f, 0), WY_OK);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, clickable_node->layout.x + 2.0f,
                                  clickable_node->layout.y + clickable_node->layout.h * 0.5f, 1),
        WY_OK);
    WY_TEST_CHECK_EQ(wy_component_get(ctx, clickable, WY_PROP_CARET, &caret), WY_OK);
    WY_TEST_CHECK_EQ(caret.i64, 0);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE,
                                  clickable_node->layout.x + clickable_node->layout.w - 3.0f,
                                  clickable_node->layout.y + clickable_node->layout.h * 0.5f, 1),
        WY_OK);
    wy_value selection_start = wy_value_none();
    wy_value selection_end = wy_value_none();
    WY_TEST_CHECK_EQ(wy_component_get(ctx, clickable, WY_PROP_SELECTION_START, &selection_start),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_component_get(ctx, clickable, WY_PROP_SELECTION_END, &selection_end),
                     WY_OK);
    WY_TEST_CHECK_EQ(selection_start.i64, 0);
    WY_TEST_CHECK_EQ(selection_end.i64, 6);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP,
                                  clickable_node->layout.x + clickable_node->layout.w - 3.0f,
                                  clickable_node->layout.y + clickable_node->layout.h * 0.5f, 1),
        WY_OK);
  }

  // IME composition inserts at the caret and a commit replaces the selection.
  WY_TEST_CHECK_EQ(wy_component_set(ctx, composing, WY_PROP_FOCUSED, &focused), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, composing, WY_PROP_CARET, 2), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "XY", 2, 0, 2, 0, 2), WY_OK);
  wenyi::ComponentData* composing_data = wenyi::DataFor(ctx, composing);
  WY_TEST_CHECK(composing_data != nullptr);
  if (composing_data != nullptr) {
    const wenyi::Node* composing_text = wenyi::FindNode(ctx, composing_data->text_node);
    WY_TEST_CHECK(composing_text != nullptr);
    if (composing_text != nullptr) {
      WY_TEST_CHECK_EQ(composing_text->text, std::string("abXYcdef"));
    }
    WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "Z", 1), WY_OK);
    WY_TEST_CHECK_EQ(composing_text->text, std::string("abZcdef"));
    WY_TEST_CHECK(composing_data->composition_text.empty());
    WY_TEST_CHECK(!composing_data->ime_active);
  }

  // TextArea clips vertically and horizontally, and its caret stays inside the
  // box even when the text is much wider than the control.
  wy_component_desc area_desc = wy_component_desc_zero();
  area_desc.type_id = WY_TYPE_TEXT_AREA;
  area_desc.parent = root;
  area_desc.style = &editor_style;
  area_desc.text_style = &editor_text;
  wy_component area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &area_desc, &area), WY_OK);
  if (area != 0) {
    const std::string long_text(
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz");
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, long_text.data(),
                                          static_cast<uint32_t>(long_text.size())),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_component_set_i64(ctx, area, WY_PROP_CARET, static_cast<int64_t>(long_text.size())),
        WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set(ctx, area, WY_PROP_FOCUSED, &focused), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const wenyi::Node* area_node = wenyi::FindNode(ctx, area);
    WY_TEST_CHECK(area_node != nullptr);
    if (area_node != nullptr) {
      WY_TEST_CHECK(area_node->style.overflow_x == WY_OVERFLOW_HIDDEN);
      WY_TEST_CHECK(area_node->style.overflow_y == WY_OVERFLOW_HIDDEN);
      const std::unique_ptr<wenyi::FrameSnapshot> area_snapshot = wenyi::BuildFrameSnapshot(ctx);
      WY_TEST_CHECK(area_snapshot != nullptr);
      if (area_snapshot != nullptr) {
        WY_TEST_CHECK(
            SnapshotHasRect(*area_snapshot, wy_color{0, 0, 0, 255}, 1.0f, 4.0f, area_node->layout));
      }
    }
  }

  wy_context_destroy(ctx);
}

struct TestListData {
  uint32_t count = 100;
  float row_height = 20.0f;
  std::string text;
};

wy_status WY_CALL TestListCountThunk(void* user, uint32_t* out_count) {
  if (user == nullptr || out_count == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_count = static_cast<TestListData*>(user)->count;
  return WY_OK;
}

wy_status WY_CALL TestListTextThunk(void* user, uint32_t index, wy_str* out) {
  if (user == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  TestListData* data = static_cast<TestListData*>(user);
  data->text = "Item " + std::to_string(index);
  out->data = data->text.data();
  out->len = static_cast<uint32_t>(data->text.size());
  out->flags = WY_STR_BORROWED;
  return WY_OK;
}

wy_status WY_CALL TestListItemThunk(void* user, uint32_t index, wy_data_item* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  out->struct_size = WY_DATA_ITEM_MIN_SIZE;
  out->height = static_cast<TestListData*>(user)->row_height;
  return TestListTextThunk(user, index, &out->text);
}

wy_status WY_CALL CopyRectQueryThunk(void* user, const wy_query_item* item) {
  if (user == nullptr || item == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *static_cast<wy_rect*>(user) = item->value.rect;
  return WY_QUERY_STOP;
}

wy_status WY_CALL CopyVisibleRangeThunk(void* user, const wy_query_item* item) {
  if (user == nullptr || item == nullptr || item->data == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *static_cast<wy_visible_range*>(user) = *static_cast<const wy_visible_range*>(item->data);
  return WY_QUERY_STOP;
}

struct SelectionRectCollector {
  wy_rect bounds = {};
  int items = 0;
  uint32_t count = 0;
  bool inside = true;
};

wy_status WY_CALL CollectSelectionRectThunk(void* user, const wy_query_item* item) {
  if (user == nullptr || item == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  SelectionRectCollector* collector = static_cast<SelectionRectCollector*>(user);
  ++collector->items;
  collector->count = item->count;
  const wy_rect& rect = item->value.rect;
  if (rect.x < collector->bounds.x - 0.5f || rect.y < collector->bounds.y - 0.5f ||
      rect.x + rect.w > collector->bounds.x + collector->bounds.w + 0.5f ||
      rect.y + rect.h > collector->bounds.y + collector->bounds.h + 0.5f) {
    collector->inside = false;
  }
  return WY_OK;
}

bool SnapshotHasRectIn(const wenyi::FrameSnapshot& snapshot, wy_color color,
                       const wy_rect& within) {
  for (const wenyi::PaintCommand& command : snapshot.commands) {
    if (command.kind != wenyi::PaintCommandKind::kRect) {
      continue;
    }
    const wy_rect& rect = command.rect.rect;
    const wy_color& actual = command.rect.color;
    if (actual.r != color.r || actual.g != color.g || actual.b != color.b || actual.a != color.a) {
      continue;
    }
    if (rect.x >= within.x - 0.5f && rect.y >= within.y - 0.5f &&
        rect.x + rect.w <= within.x + within.w + 0.5f &&
        rect.y + rect.h <= within.y + within.h + 0.5f) {
      return true;
    }
  }
  return false;
}

void TestListInitialMaterialization() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.width.kind = WY_LENGTH_PX;
  list_style.width.value = 200.0f;
  list_style.height.kind = WY_LENGTH_PX;
  list_style.height.value = 100.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_LIST;
  desc.parent = wy_context_root(ctx);
  desc.style = &list_style;
  wy_component list = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &list), WY_OK);
  if (list == 0) {
    wy_context_destroy(ctx);
    return;
  }
  TestListData model;
  wy_data_provider provider = {};
  provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  provider.user = &model;
  provider.count = &TestListCountThunk;
  provider.item = &TestListItemThunk;
  provider.text = &TestListTextThunk;
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, list, &provider), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, list, WY_PROP_SELECTED_INDEX, 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_NONE), 1);

  wenyi::ComponentData* data = wenyi::DataFor(ctx, list);
  const wenyi::Node* list_node = wenyi::FindNode(ctx, list);
  WY_TEST_CHECK(data != nullptr && list_node != nullptr);
  if (data == nullptr || list_node == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK_EQ(data->item_count, 100);
  WY_TEST_CHECK_EQ(data->first_materialized, 0);
  WY_TEST_CHECK_EQ(data->last_materialized, 4);
  WY_TEST_CHECK_EQ(data->item_nodes.size(), 5u);
  WY_TEST_CHECK(std::fabs(data->viewport_extent - 100.0) < 0.01);
  WY_TEST_CHECK(std::fabs(data->max_offset - 1900.0) < 0.01);
  WY_TEST_CHECK_EQ(data->selected_index, 3);
  WY_TEST_CHECK(list_node->a11y_role == WY_A11Y_ROLE_LIST);
  // Virtualization: a 100-row provider only retains the visible rows.
  WY_TEST_CHECK(data->item_nodes.size() <= 6u);

  wy_visible_range range = {};
  range.struct_size = WY_VISIBLE_RANGE_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_query(ctx, list, WY_QUERY_VISIBLE_RANGE, nullptr, 0,
                                      &CopyVisibleRangeThunk, &range),
                   WY_OK);
  WY_TEST_CHECK_EQ(range.first, 0);
  WY_TEST_CHECK_EQ(range.last, 4);
  WY_TEST_CHECK_EQ(range.count, 5u);

  wy_rect last_row = {};
  const wy_value row_argument = wy_value_index(4);
  WY_TEST_CHECK_EQ(wy_component_query(ctx, list, WY_QUERY_ITEM_RECT, &row_argument, 1,
                                      &CopyRectQueryThunk, &last_row),
                   WY_OK);
  WY_TEST_CHECK(last_row.y >= list_node->layout.y - 0.5f);
  WY_TEST_CHECK(last_row.y + last_row.h <= list_node->layout.y + list_node->layout.h + 0.5f);

  // Scrolling rematerializes the new viewport and preserves the selection.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_OFFSET, 40.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  data = wenyi::DataFor(ctx, list);
  WY_TEST_CHECK(data != nullptr);
  if (data != nullptr) {
    WY_TEST_CHECK_EQ(data->first_materialized, 2);
    WY_TEST_CHECK_EQ(data->last_materialized, 6);
    WY_TEST_CHECK_EQ(data->item_nodes.size(), 5u);
    WY_TEST_CHECK_EQ(data->selected_index, 3);
    WY_TEST_CHECK(std::fabs(data->offset - 40.0) < 0.01);
  }

  // Streaming/virtualized lists larger than the retention window must still
  // materialize rows after scrolling past the first 256 rows.
  model.count = 1000;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_REFRESH, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_OFFSET, 10000.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  data = wenyi::DataFor(ctx, list);
  WY_TEST_CHECK(data != nullptr);
  if (data != nullptr) {
    WY_TEST_CHECK_EQ(data->item_count, 1000);
    WY_TEST_CHECK_EQ(data->first_materialized, 500);
    WY_TEST_CHECK_EQ(data->last_materialized, 504);
    WY_TEST_CHECK_EQ(data->item_nodes.size(), 5u);
    WY_TEST_CHECK_EQ(data->selected_index, 3);
  }

  // A provider whose real row height differs from item_height must still settle
  // after one materializing layout instead of forcing a refresh every commit.
  TestListData tall_model;
  tall_model.count = 20;
  tall_model.row_height = 30.0f;
  wy_data_provider tall_provider = provider;
  tall_provider.user = &tall_model;
  wy_component_desc tall_desc = wy_component_desc_zero();
  tall_desc.type_id = WY_TYPE_LIST;
  tall_desc.parent = wy_context_root(ctx);
  tall_desc.style = &list_style;
  wy_component tall_list = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &tall_desc, &tall_list), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, tall_list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, tall_list, &tall_provider), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_NONE) != 0);
  wenyi::ComponentData* tall_data = wenyi::DataFor(ctx, tall_list);
  WY_TEST_CHECK(tall_data != nullptr);
  if (tall_data != nullptr) {
    WY_TEST_CHECK_EQ(tall_data->first_materialized, 0);
    WY_TEST_CHECK_EQ(tall_data->last_materialized, 3);
  }
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_NONE), 0);

  // Selected row visuals use the component's StateSelected style. The row
  // background/radius follows selected_index and clears when selection is -1.
  wy_style selected_row_style = {};
  wy_style_init(&selected_row_style, sizeof(selected_row_style));
  selected_row_style.background = wy_color{0x12, 0x34, 0x56, 0xFF};
  selected_row_style.border_radius[0] = selected_row_style.border_radius[1] =
      selected_row_style.border_radius[2] = selected_row_style.border_radius[3] = 4.0f;
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, tall_list, WY_PROP_ROW_STATE_STYLES, 1), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_state_style(ctx, tall_list, WY_STYLE_STATE_SELECTED, &selected_row_style),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tall_list, WY_PROP_SELECTED_INDEX, 2), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  tall_data = wenyi::DataFor(ctx, tall_list);
  WY_TEST_CHECK(tall_data != nullptr && tall_data->item_nodes.size() > 2u);
  if (tall_data != nullptr && tall_data->item_nodes.size() > 2u) {
    wenyi::Node* row2 = wenyi::FindNode(ctx, tall_data->item_nodes[2]);
    wenyi::Node* row1 = wenyi::FindNode(ctx, tall_data->item_nodes[1]);
    WY_TEST_CHECK(row2 != nullptr && row1 != nullptr);
    if (row2 != nullptr && row1 != nullptr) {
      WY_TEST_CHECK(row2->style.background.r == 0x12 && row2->style.background.g == 0x34 &&
                    row2->style.background.b == 0x56 && row2->style.background.a == 0xFF);
      WY_TEST_CHECK(std::fabs(row2->style.border_radius[0] - 4.0f) < 0.01f);
      WY_TEST_CHECK(row1->style.background.a == 0);
      WY_TEST_CHECK(std::fabs(row1->style.border_radius[0]) < 0.01f);
    }
  }
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tall_list, WY_PROP_SELECTED_INDEX, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  tall_data = wenyi::DataFor(ctx, tall_list);
  if (tall_data != nullptr && tall_data->item_nodes.size() > 2u) {
    wenyi::Node* row2 = wenyi::FindNode(ctx, tall_data->item_nodes[2]);
    wenyi::Node* row1 = wenyi::FindNode(ctx, tall_data->item_nodes[1]);
    WY_TEST_CHECK(row2 != nullptr && row1 != nullptr);
    if (row2 != nullptr && row1 != nullptr) {
      WY_TEST_CHECK(row2->style.background.a == 0);
      WY_TEST_CHECK(row1->style.background.a == 0xFF && row1->style.background.r == 0x12);
    }
  }
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tall_list, WY_PROP_SELECTED_INDEX, -1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  tall_data = wenyi::DataFor(ctx, tall_list);
  if (tall_data != nullptr && tall_data->item_nodes.size() > 2u) {
    wenyi::Node* row1 = wenyi::FindNode(ctx, tall_data->item_nodes[1]);
    WY_TEST_CHECK(row1 != nullptr && row1->style.background.a == 0);
  }
  wy_context_destroy(ctx);
}

struct TemplateListModel {
  uint32_t count = 5;
  bool variable_height = true;
  uint32_t builder_calls = 0;
  uint32_t last_index = 0;
  std::vector<uint32_t> built_indices;
};

wy_status WY_CALL TemplateListCountThunk(void* user, uint32_t* out_count) {
  if (user == nullptr || out_count == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *out_count = static_cast<TemplateListModel*>(user)->count;
  return WY_OK;
}

wy_status WY_CALL TemplateListItemThunk(void* user, uint32_t index, wy_data_item* out) {
  if (user == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  TemplateListModel* model = static_cast<TemplateListModel*>(user);
  if (index >= model->count) {
    return WY_ERR_NOT_FOUND;
  }
  out->struct_size = WY_DATA_ITEM_MIN_SIZE;
  out->height = model->variable_height ? 20.0f + static_cast<float>((index % 3u) * 10u) : 20.0f;
  return WY_OK;
}

wy_status WY_CALL TemplateListRowBuilder(void* user, wy_context* ctx, uint32_t index,
                                         wy_node host) {
  TemplateListModel* model = static_cast<TemplateListModel*>(user);
  if (model == nullptr || ctx == nullptr || host == 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  model->builder_calls++;
  model->last_index = index;
  model->built_indices.push_back(index);
  wy_style icon_style = {};
  wy_style_init(&icon_style, sizeof(icon_style));
  icon_style.width.kind = WY_LENGTH_PX;
  icon_style.width.value = 12.0f;
  icon_style.height.kind = WY_LENGTH_PX;
  icon_style.height.value = 12.0f;
  icon_style.background = (index % 2u) == 0 ? wy_color{255, 0, 0, 255} : wy_color{0, 255, 0, 255};
  wy_node icon = wy_box_create(ctx, host, &icon_style);
  if (icon == 0) {
    return WY_ERR_OUT_OF_MEMORY;
  }
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 14.0f;
  text_style.color = wy_color{255, 255, 255, 255};
  text_style.wrap = 0;
  const std::string label = "Row " + std::to_string(index);
  return wy_text_create(ctx, host, label.data(), static_cast<uint32_t>(label.size()),
                        &text_style) != 0
             ? WY_OK
             : WY_ERR_OUT_OF_MEMORY;
}

void TestListRowTemplates() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 260;
  config.height = 180;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 0, 255};
  WY_TEST_CHECK_EQ(wy_node_set_style(ctx, wy_context_root(ctx), &root_style), WY_OK);
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.position = WY_POSITION_ABSOLUTE;
  list_style.left.kind = WY_LENGTH_PX;
  list_style.left.value = 0.0f;
  list_style.top.kind = WY_LENGTH_PX;
  list_style.top.value = 0.0f;
  list_style.width.kind = WY_LENGTH_PX;
  list_style.width.value = 200.0f;
  list_style.height.kind = WY_LENGTH_PX;
  list_style.height.value = 100.0f;
  list_style.background = wy_color{12, 12, 16, 255};
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_LIST;
  desc.parent = wy_context_root(ctx);
  desc.style = &list_style;
  wy_component list = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &list), WY_OK);
  if (list == 0) {
    wy_context_destroy(ctx);
    return;
  }
  TemplateListModel model;
  wy_data_provider provider = {};
  provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
  provider.user = &model;
  provider.count = &TemplateListCountThunk;
  provider.item = &TemplateListItemThunk;
  provider.row_builder = &TemplateListRowBuilder;
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, list, WY_PROP_VARIABLE_HEIGHT, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, list, WY_PROP_RECYCLE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_data_provider(ctx, list, &provider), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wenyi::ComponentData* data = wenyi::DataFor(ctx, list);
  WY_TEST_CHECK(data != nullptr);
  if (data == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK_EQ(data->item_count, 5);
  WY_TEST_CHECK_EQ(data->first_materialized, 0);
  WY_TEST_CHECK(data->item_nodes.size() >= 3u);
  WY_TEST_CHECK(model.builder_calls >= static_cast<uint32_t>(data->item_nodes.size()));
  WY_TEST_CHECK(!model.built_indices.empty() &&
                model.built_indices.back() == static_cast<uint32_t>(data->last_materialized));
  for (size_t index = 0; index < data->item_nodes.size(); ++index) {
    const wenyi::Node* row = wenyi::FindNode(ctx, data->item_nodes[index]);
    WY_TEST_CHECK(row != nullptr && row->kind == WY_NODE_BOX);
    if (row != nullptr) {
      WY_TEST_CHECK_EQ(row->children.size(), 2u);
      WY_TEST_CHECK_EQ(row->a11y_role, static_cast<int32_t>(WY_A11Y_ROLE_LIST_ITEM));
    }
  }
  const wy_value item_index = wy_value_index(1);
  wy_rect row_rect = {};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, list, WY_QUERY_ITEM_RECT, &item_index, 1,
                                      CopyRectQueryThunk, &row_rect),
                   WY_OK);
  WY_TEST_CHECK(std::fabs(row_rect.h - 30.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(row_rect.y - 20.0f) < 0.01f);
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK && image != nullptr);
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    WY_TEST_CHECK(pixels != nullptr);
    if (pixels != nullptr) {
      const uint8_t* first_icon = pixels + 10 * stride + 12 * 4;
      WY_TEST_CHECK(first_icon[0] > 200 && first_icon[1] < 40 && first_icon[2] < 40);
      const uint8_t* second_icon = pixels + 35 * stride + 12 * 4;
      WY_TEST_CHECK(second_icon[1] > 200 && second_icon[0] < 40 && second_icon[2] < 40);
    }
    wy_image_release(image);
  }

  // Selection targets the row index when the pointer lands on custom children.
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 12.0f, 35.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 12.0f, 35.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  data = wenyi::DataFor(ctx, list);
  WY_TEST_CHECK(data != nullptr && data->selected_index == 1);

  // Variable-height rows keep their cumulative vertical positions and
  // recycling reuses only the materialized visible row hosts.
  const std::vector<wy_node> initial_nodes = data->item_nodes;
  model.count = 100;
  model.variable_height = false;
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 20.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_REFRESH, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_OFFSET, 200.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  data = wenyi::DataFor(ctx, list);
  WY_TEST_CHECK(data != nullptr);
  if (data != nullptr) {
    WY_TEST_CHECK_EQ(data->first_materialized, 10);
    WY_TEST_CHECK_EQ(data->last_materialized, 14);
    WY_TEST_CHECK_EQ(data->item_nodes.size(), 5u);
    std::vector<wy_node> sorted_old = initial_nodes;
    std::vector<wy_node> sorted_new = data->item_nodes;
    std::sort(sorted_old.begin(), sorted_old.end());
    std::sort(sorted_new.begin(), sorted_new.end());
    WY_TEST_CHECK(
        std::includes(sorted_new.begin(), sorted_new.end(), sorted_old.begin(), sorted_old.end()));
    for (wy_node row_id : data->item_nodes) {
      const wenyi::Node* row = wenyi::FindNode(ctx, row_id);
      WY_TEST_CHECK(row != nullptr && row->kind == WY_NODE_BOX && row->children.size() == 2u);
    }
    WY_TEST_CHECK(data->selected_index == 1);
  }
  wy_context_destroy(ctx);
}

void TestInputHorizontalScroll() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style editor_style = {};
  wy_style_init(&editor_style, sizeof(editor_style));
  editor_style.width.kind = WY_LENGTH_PX;
  editor_style.width.value = 140.0f;
  editor_style.height.kind = WY_LENGTH_PX;
  editor_style.height.value = 32.0f;
  editor_style.padding[1] = 8.0f;
  editor_style.padding[3] = 8.0f;
  editor_style.border_width[0] = editor_style.border_width[1] = editor_style.border_width[2] =
      editor_style.border_width[3] = 1.0f;
  wy_text_style editor_text = {};
  wy_text_style_init(&editor_text);
  editor_text.size = 14.0f;
  editor_text.line_height = 19.6f;
  editor_text.wrap = 0;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = wy_context_root(ctx);
  desc.style = &editor_style;
  desc.text_style = &editor_text;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &input), WY_OK);
  if (input == 0) {
    wy_context_destroy(ctx);
    return;
  }
  const std::string long_text(160, 'W');
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, long_text.data(),
                                        static_cast<uint32_t>(long_text.size())),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, input, WY_PROP_CARET, static_cast<int64_t>(long_text.size())),
      WY_OK);
  wy_value focused = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, input, WY_PROP_FOCUSED, &focused), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_NONE), 1);

  wenyi::ComponentData* data = wenyi::DataFor(ctx, input);
  const wenyi::Node* node = wenyi::FindNode(ctx, input);
  WY_TEST_CHECK(data != nullptr && node != nullptr);
  if (data == nullptr || node == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(data->text_node != 0);
  const wenyi::Node* text_node = wenyi::FindNode(ctx, data->text_node);
  WY_TEST_CHECK(text_node != nullptr);
  const float content_left = node->layout.x + node->style.border_width[3] + node->style.padding[3];
  WY_TEST_CHECK(data->text_scroll_x > 0.0f);
  if (text_node != nullptr) {
    WY_TEST_CHECK(std::fabs(text_node->layout.x + data->text_scroll_x - content_left) < 0.5f);
    WY_TEST_CHECK(text_node->layout.x < content_left - 100.0f);
  }
  // The caret is scrolled into the field and stays inside it, at the trailing
  // content edge for a caret at the end of a long single line.
  const float inner_right =
      node->layout.x + node->layout.w - node->style.border_width[1] - node->style.padding[1];
  WY_TEST_CHECK(data->caret_rect.x >= node->layout.x - 0.5f);
  WY_TEST_CHECK(data->caret_rect.x + data->caret_rect.w <= node->layout.x + node->layout.w + 0.5f);
  WY_TEST_CHECK(data->caret_rect.x + data->caret_rect.w >= inner_right - 1.0f);
  WY_TEST_CHECK(data->ime_area.x >= node->layout.x - 0.5f);
  WY_TEST_CHECK(data->ime_area.x + data->ime_area.w <= node->layout.x + node->layout.w + 0.5f);
  // Single-line IME area spans the complete field height so candidate windows
  // open below the input rather than covering the field.
  WY_TEST_CHECK(data->ime_area.y <= node->layout.y + 0.5f);
  WY_TEST_CHECK(data->ime_area.y + data->ime_area.h >= node->layout.y + node->layout.h - 0.5f);
  wy_rect queried = {};
  WY_TEST_CHECK_EQ(wy_component_query(ctx, input, WY_QUERY_CARET_RECT, nullptr, 0,
                                      &CopyRectQueryThunk, &queried),
                   WY_OK);
  WY_TEST_CHECK(std::fabs(queried.x - data->caret_rect.x) < 0.01f);
  WY_TEST_CHECK(std::fabs(queried.y - data->caret_rect.y) < 0.01f);

  // A selection over the scrolled text clips to the field viewport.
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_SELECTION_START, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_SELECTION_END,
                                        static_cast<int64_t>(long_text.size())),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const std::unique_ptr<wenyi::FrameSnapshot> snapshot = wenyi::BuildFrameSnapshot(ctx);
  WY_TEST_CHECK(snapshot != nullptr);
  if (snapshot != nullptr) {
    WY_TEST_CHECK(SnapshotHasRectIn(*snapshot, wy_color{0x9E, 0x9E, 0x9E, 0x80}, node->layout));
    for (const wenyi::PaintCommand& command : snapshot->commands) {
      if (command.kind != wenyi::PaintCommandKind::kRect) {
        continue;
      }
      const wy_color& color = command.rect.color;
      if (color.r != 0x9E || color.g != 0x9E || color.b != 0x9E || color.a != 0x80) {
        continue;
      }
      const wy_rect& rect = command.rect.rect;
      WY_TEST_CHECK(rect.x >= node->layout.x - 0.5f);
      WY_TEST_CHECK(rect.x + rect.w <= node->layout.x + node->layout.w + 0.5f);
    }
  }

  // Moving the caret back to the start scrolls the text home.
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  data = wenyi::DataFor(ctx, input);
  text_node = data == nullptr ? nullptr : wenyi::FindNode(ctx, data->text_node);
  WY_TEST_CHECK(data != nullptr && text_node != nullptr);
  if (data != nullptr && text_node != nullptr) {
    WY_TEST_CHECK(std::fabs(data->text_scroll_x) < 0.01f);
    WY_TEST_CHECK(std::fabs(text_node->layout.x - content_left) < 0.5f);
    WY_TEST_CHECK(std::fabs(data->caret_rect.x - content_left) < 0.5f);
  }
  wy_context_destroy(ctx);
}

void TestInputCaretBlink() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 80;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 200.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 32.0f;
  style.padding[1] = 8.0f;
  style.padding[3] = 8.0f;
  style.border_width[0] = style.border_width[1] = style.border_width[2] = style.border_width[3] =
      1.0f;
  style.border_color = wy_color{0x76, 0x76, 0x76, 255};
  style.background = wy_color{255, 255, 255, 255};
  wy_text_style text = {};
  wy_text_style_init(&text);
  text.size = 14.0f;
  text.line_height = 19.6f;
  text.color = wy_color{0, 0, 0, 255};
  text.wrap = 0;
  const wy_component input = CreateEditorComponent(ctx, root, style, text);
  WY_TEST_CHECK(input != 0);
  if (input == 0) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "blink", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wenyi::Node* node = wenyi::FindNode(ctx, input);
  WY_TEST_CHECK(node != nullptr);
  auto caret_visible = [&]() {
    const std::unique_ptr<wenyi::FrameSnapshot> snapshot = wenyi::BuildFrameSnapshot(ctx);
    return snapshot != nullptr && node != nullptr &&
           SnapshotHasRect(*snapshot, wy_color{0, 0, 0, 255}, 1.0f, 4.0f, node->layout);
  };
  WY_TEST_CHECK(caret_visible());
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  // Half a period keeps the caret visible; crossing the period hides it.
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.3), WY_OK);
  WY_TEST_CHECK(caret_visible());
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.3), WY_OK);
  WY_TEST_CHECK(!caret_visible());
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.6), WY_OK);
  WY_TEST_CHECK(caret_visible());
  // Editing/caret changes restart the visible phase so typing never leaves the
  // caret hidden by an arbitrary phase boundary.
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 4), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(caret_visible());
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.3), WY_OK);
  WY_TEST_CHECK(caret_visible());
  // Blur stops the blink motion source.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK(!caret_visible());
  wy_context_destroy(ctx);
}

void TestTextAreaVerticalScrollAndSelection() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 300;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style area_style = {};
  wy_style_init(&area_style, sizeof(area_style));
  area_style.width.kind = WY_LENGTH_PX;
  area_style.width.value = 180.0f;
  area_style.height.kind = WY_LENGTH_PX;
  area_style.height.value = 70.0f;
  area_style.padding[0] = area_style.padding[1] = area_style.padding[2] = area_style.padding[3] =
      4.0f;
  area_style.border_width[0] = area_style.border_width[1] = area_style.border_width[2] =
      area_style.border_width[3] = 1.0f;
  wy_text_style area_text = {};
  wy_text_style_init(&area_text);
  area_text.size = 14.0f;
  area_text.line_height = 20.0f;
  area_text.wrap = 1;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TEXT_AREA;
  desc.parent = wy_context_root(ctx);
  desc.style = &area_style;
  desc.text_style = &area_text;
  wy_component area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &area), WY_OK);
  if (area == 0) {
    wy_context_destroy(ctx);
    return;
  }
  std::string long_text;
  for (int line = 0; line < 20; ++line) {
    if (!long_text.empty()) {
      long_text.push_back('\n');
    }
    long_text += "Line " + std::to_string(line);
  }
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, long_text.data(),
                                        static_cast<uint32_t>(long_text.size())),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, area, WY_PROP_CARET, static_cast<int64_t>(long_text.size())),
      WY_OK);
  wy_value focused = wy_value_bool(1);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, area, WY_PROP_FOCUSED, &focused), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_NONE), 1);

  wenyi::ComponentData* data = wenyi::DataFor(ctx, area);
  const wenyi::Node* node = wenyi::FindNode(ctx, area);
  WY_TEST_CHECK(data != nullptr && node != nullptr);
  if (data == nullptr || node == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  const float content_top = node->layout.y + node->style.border_width[0] + node->style.padding[0];
  WY_TEST_CHECK(data->text_scroll_y > 0.0f);
  const wenyi::Node* text_node = wenyi::FindNode(ctx, data->text_node);
  WY_TEST_CHECK(text_node != nullptr);
  if (text_node != nullptr) {
    WY_TEST_CHECK(std::fabs(text_node->layout.y + data->text_scroll_y - content_top) < 0.5f);
  }
  const float inner_bottom =
      node->layout.y + node->layout.h - node->style.border_width[2] - node->style.padding[2];
  WY_TEST_CHECK(data->caret_rect.y >= node->layout.y - 0.5f);
  WY_TEST_CHECK(data->caret_rect.y + data->caret_rect.h <= node->layout.y + node->layout.h + 0.5f);
  WY_TEST_CHECK(data->caret_rect.y + data->caret_rect.h >= inner_bottom - 2.0f);
  WY_TEST_CHECK(data->ime_area.y >= node->layout.y - 0.5f);
  WY_TEST_CHECK(data->ime_area.y + data->ime_area.h <= node->layout.y + node->layout.h + 0.5f);
  wy_rect queried = {};
  WY_TEST_CHECK_EQ(
      wy_component_query(ctx, area, WY_QUERY_CARET_RECT, nullptr, 0, &CopyRectQueryThunk, &queried),
      WY_OK);
  WY_TEST_CHECK(std::fabs(queried.y - data->caret_rect.y) < 0.01f);

  // Wheel scrolling moves the content and the caret/IME metrics with it.
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_CARET, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  data = wenyi::DataFor(ctx, area);
  const wenyi::Node* area_node = wenyi::FindNode(ctx, area);
  WY_TEST_CHECK(data != nullptr && area_node != nullptr);
  if (data == nullptr || area_node == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(std::fabs(data->text_scroll_y) < 0.01f);
  const float caret_before = data->caret_rect.y;
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, area_node->layout.x + 20.0f,
                                           area_node->layout.y + 20.0f, 0.0f, 30.0f, 0),
                   WY_OK);
  WY_TEST_CHECK(std::fabs(data->text_scroll_y - 30.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(data->caret_rect.y - (caret_before - 30.0f)) < 0.01f);
  WY_TEST_CHECK(std::fabs(data->ime_area.y -
                          (caret_before - 30.0f - wenyi::InputCaretTopOffset(area_text))) < 0.01f);

  // Restoring the caret to the end scrolls the last line into view again.
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, area, WY_PROP_CARET, static_cast<int64_t>(long_text.size())),
      WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  data = wenyi::DataFor(ctx, area);
  area_node = wenyi::FindNode(ctx, area);
  WY_TEST_CHECK(data != nullptr && area_node != nullptr);
  if (data != nullptr && area_node != nullptr) {
    WY_TEST_CHECK(data->text_scroll_y > 300.0f);
    WY_TEST_CHECK(data->caret_rect.y >= area_node->layout.y - 0.5f);
    WY_TEST_CHECK(data->caret_rect.y + data->caret_rect.h <=
                  area_node->layout.y + area_node->layout.h + 0.5f);
  }

  // Multi-line selection paints one clipped highlight per visible line.
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_SELECTION_START, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_SELECTION_END,
                                        static_cast<int64_t>(long_text.size())),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  data = wenyi::DataFor(ctx, area);
  area_node = wenyi::FindNode(ctx, area);
  WY_TEST_CHECK(data != nullptr && area_node != nullptr);
  if (data != nullptr && area_node != nullptr) {
    const std::unique_ptr<wenyi::FrameSnapshot> snapshot = wenyi::BuildFrameSnapshot(ctx);
    WY_TEST_CHECK(snapshot != nullptr);
    if (snapshot != nullptr) {
      int selection_rects = 0;
      for (const wenyi::PaintCommand& command : snapshot->commands) {
        if (command.kind != wenyi::PaintCommandKind::kRect) {
          continue;
        }
        const wy_color& color = command.rect.color;
        if (color.r != 0x9E || color.g != 0x9E || color.b != 0x9E || color.a != 0x80) {
          continue;
        }
        const wy_rect& rect = command.rect.rect;
        if (rect.w <= 0.0f || rect.h <= 0.0f) {
          continue;
        }
        ++selection_rects;
        WY_TEST_CHECK(rect.y >= area_node->layout.y - 0.5f);
        WY_TEST_CHECK(rect.y + rect.h <= area_node->layout.y + area_node->layout.h + 0.5f);
        WY_TEST_CHECK(rect.x >= area_node->layout.x - 0.5f);
        WY_TEST_CHECK(rect.x + rect.w <= area_node->layout.x + area_node->layout.w + 0.5f);
      }
      WY_TEST_CHECK(selection_rects >= 2);
    }
    SelectionRectCollector selected;
    selected.bounds = area_node->layout;
    WY_TEST_CHECK_EQ(wy_component_query(ctx, area, WY_QUERY_SELECTION_RECTS, nullptr, 0,
                                        &CollectSelectionRectThunk, &selected),
                     WY_OK);
    WY_TEST_CHECK(selected.items >= 2);
    WY_TEST_CHECK(selected.count >= static_cast<uint32_t>(selected.items));
    WY_TEST_CHECK(selected.inside);
  }
  wy_context_destroy(ctx);
}

void TestChoiceIndicatorVisuals() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto create = [&](uint32_t type) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type;
    desc.parent = root;
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
    return component;
  };
  const wy_component checkbox = create(WY_TYPE_CHECKBOX);
  const wy_component radio = create(WY_TYPE_RADIO);
  const wy_component range = create(WY_TYPE_RANGE);
  WY_TEST_CHECK(checkbox != 0 && radio != 0 && range != 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_CHECKED, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, radio, WY_PROP_CHECKED, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.5), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_NONE), 1);

  wenyi::ComponentData* checkbox_data = wenyi::DataFor(ctx, checkbox);
  wenyi::ComponentData* radio_data = wenyi::DataFor(ctx, radio);
  wenyi::ComponentData* range_data = wenyi::DataFor(ctx, range);
  WY_TEST_CHECK(checkbox_data != nullptr && radio_data != nullptr && range_data != nullptr);
  if (checkbox_data == nullptr || radio_data == nullptr || range_data == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(checkbox_data->indicator_node != 0);
  WY_TEST_CHECK(checkbox_data->mark_node != 0);
  WY_TEST_CHECK(radio_data->indicator_node != 0);
  WY_TEST_CHECK(radio_data->mark_node != 0);
  WY_TEST_CHECK(range_data->track_node != 0);
  WY_TEST_CHECK(range_data->fill_node != 0);
  WY_TEST_CHECK(range_data->thumb_node != 0);

  const wenyi::Node* checked_box = wenyi::FindNode(ctx, checkbox_data->indicator_node);
  WY_TEST_CHECK(checked_box != nullptr);
  if (checked_box != nullptr) {
    WY_TEST_CHECK_EQ(static_cast<int>(checked_box->style.background.r), 0x20);
    WY_TEST_CHECK_EQ(static_cast<int>(checked_box->style.background.g), 0x20);
    WY_TEST_CHECK_EQ(static_cast<int>(checked_box->style.background.b), 0x20);
  }
  const wenyi::Node* checked_mark = wenyi::FindNode(ctx, checkbox_data->mark_node);
  WY_TEST_CHECK(checked_mark != nullptr);
  if (checked_mark != nullptr) {
    WY_TEST_CHECK(checked_mark->visible);
  }
  const wenyi::Node* range_fill = wenyi::FindNode(ctx, range_data->fill_node);
  WY_TEST_CHECK(range_fill != nullptr);
  if (range_fill != nullptr) {
    WY_TEST_CHECK(std::fabs(range_fill->style.width.value - 50.0f) < 0.01f);
  }
  const wenyi::Node* range_thumb = wenyi::FindNode(ctx, range_data->thumb_node);
  WY_TEST_CHECK(range_thumb != nullptr);
  if (range_thumb != nullptr) {
    WY_TEST_CHECK_EQ(static_cast<int>(range_thumb->style.background.r), 0x20);
  }

  const std::unique_ptr<wenyi::FrameSnapshot> snapshot = wenyi::BuildFrameSnapshot(ctx);
  WY_TEST_CHECK(snapshot != nullptr);
  if (snapshot != nullptr) {
    bool saw_check_stroke = false;
    for (const wenyi::PaintCommand& command : snapshot->commands) {
      if (command.kind == wenyi::PaintCommandKind::kPath && command.path.stroke &&
          command.path.color.r == 255 && command.path.color.g == 255 &&
          command.path.color.b == 255) {
        saw_check_stroke = true;
      }
    }
    WY_TEST_CHECK(saw_check_stroke);
  }

  // Unchecking hides the check mark again.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_CHECKED, 0), WY_OK);
  WY_TEST_CHECK(!checked_mark->visible);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, checkbox, WY_PROP_INDETERMINATE, 1), WY_OK);
  const wenyi::Node* dash = wenyi::FindNode(ctx, checkbox_data->mark_alt_node);
  WY_TEST_CHECK(dash != nullptr);
  if (dash != nullptr) {
    WY_TEST_CHECK(dash->visible);
  }
  wy_context_destroy(ctx);
}

void TestDefaultButtonVisualDefaults() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 160;
  config.height = 80;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_component button = 0;
  WY_TEST_CHECK_EQ(wy_button_create(ctx, wy_context_root(ctx), "OK", &button), WY_OK);
  WY_TEST_CHECK(button != 0);
  if (button != 0) {
    const wenyi::Node* host = wenyi::FindNode(ctx, button);
    WY_TEST_CHECK(host != nullptr);
    if (host != nullptr) {
      for (float radius : host->style.border_radius) {
        WY_TEST_CHECK(std::fabs(radius - 4.0f) < 1e-4f);
      }
    }
    const wenyi::ComponentData* data = wenyi::DataFor(ctx, button);
    const wenyi::Node* text = data != nullptr ? wenyi::FindNode(ctx, data->text_node) : nullptr;
    WY_TEST_CHECK(text != nullptr);
    if (text != nullptr) {
      WY_TEST_CHECK(text->text_style.align == 1);
      WY_TEST_CHECK(std::fabs(text->text_style.line_height - text->text_style.size) < 1e-4f);
    }
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_TEXT_SIZE, 20), WY_OK);
    if (text != nullptr) {
      WY_TEST_CHECK(std::fabs(text->text_style.size - 20.0f) < 1e-4f);
      WY_TEST_CHECK(std::fabs(text->text_style.line_height - 20.0f) < 1e-4f);
    }
  }
  wy_context_destroy(ctx);
}

void TestFontResources() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 96;
  config.height = 64;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_font default_font = wy_font_default(ctx);
  WY_TEST_CHECK(default_font != 0);
  WY_TEST_CHECK_EQ(wy_font_default(ctx), default_font);
  const char invalid[] = "not a font";
  WY_TEST_CHECK_EQ(wy_font_load(ctx, invalid, sizeof(invalid) - 1), 0u);
  WY_TEST_CHECK_EQ(wy_font_load(ctx, nullptr, 0), 0u);
  // A truncated SFNT header with an oversized table count must be rejected
  // before the stb_truetype fallback walks past the buffer.
  const uint8_t truncated_sfnt[] = {0x00, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
                                    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x14, 0x96,
                                    0x16, 0x17, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00,
                                    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00};
  WY_TEST_CHECK_EQ(wy_font_load(ctx, truncated_sfnt, sizeof(truncated_sfnt)), 0u);
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.font = default_font;
  style.size = 24.0f;
  style.color = wy_color{255, 255, 255, 255};
  WY_TEST_CHECK(wy_text_create(ctx, wy_context_root(ctx), "font", 4, &style) != 0);
  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    wy_image_release(image);
  }
  wy_font_release(ctx, default_font);
  WY_TEST_CHECK(wy_font_default(ctx) != 0);
  wy_context_destroy(ctx);
}

void TestFontContentSharing() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 64;
  config.height = 48;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const void* data = wenyi::font_data::kFallbackTtf;
  const size_t size = wenyi::font_data::kFallbackTtfSize;
  const wy_font first = wy_font_load(ctx, data, size);
  const wy_font second = wy_font_load(ctx, data, size);
  WY_TEST_CHECK(first != 0);
  WY_TEST_CHECK(second != 0);
  WY_TEST_CHECK(first != second);
  const auto* first_ref = ctx->fonts.Get(first);
  const auto* second_ref = ctx->fonts.Get(second);
  WY_TEST_CHECK(first_ref != nullptr && *first_ref != nullptr);
  WY_TEST_CHECK(second_ref != nullptr && *second_ref != nullptr);
  WY_TEST_CHECK(*first_ref == *second_ref);
  // Releasing one handle must not invalidate the shared face or another handle.
  wy_font_release(ctx, first);
  WY_TEST_CHECK(ctx->fonts.Get(first) == nullptr);
  WY_TEST_CHECK(ctx->fonts.Get(second) != nullptr && *ctx->fonts.Get(second) == *second_ref);
  const wy_font third = wy_font_load(ctx, data, size);
  WY_TEST_CHECK(third != 0);
  WY_TEST_CHECK(third != second);
  const auto* third_ref = ctx->fonts.Get(third);
  WY_TEST_CHECK(third_ref != nullptr && *third_ref != nullptr && *third_ref == *second_ref);
  wy_font_release(ctx, second);
  WY_TEST_CHECK(ctx->fonts.Get(second) == nullptr);
  WY_TEST_CHECK(ctx->fonts.Get(third) != nullptr && *ctx->fonts.Get(third) != nullptr);
  wy_font_release(ctx, third);
  WY_TEST_CHECK(ctx->fonts.Get(third) == nullptr);
  // After every handle is released the weak cache entry expires and a later
  // load still succeeds.
  const wy_font fourth = wy_font_load(ctx, data, size);
  WY_TEST_CHECK(fourth != 0);
  wy_font_release(ctx, fourth);
  wy_context_destroy(ctx);
}

void TestAccessibilityDump() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 64;
  config.height = 64;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_a11y_info info = {};
  wy_a11y_info_init(&info);
  info.role = WY_A11Y_ROLE_BUTTON;
  info.flags = WY_A11Y_FOCUSABLE;
  info.name = "Primary action";
  info.description = "Triggers the primary operation";
  WY_TEST_CHECK(wy_node_set_a11y(ctx, wy_context_root(ctx), &info) == WY_OK);
  wy_buffer* buffer = nullptr;
  WY_TEST_CHECK(wy_context_dump_a11y(ctx, &buffer) == WY_OK);
  WY_TEST_CHECK(buffer != nullptr);
  if (buffer != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer, &size);
    const std::string json(data == nullptr ? "" : data, size);
    WY_TEST_CHECK(json.find("\"role\":2") != std::string::npos);
    WY_TEST_CHECK(json.find("\"name\":\"Primary action\"") != std::string::npos);
    WY_TEST_CHECK(json.find("\"flags\":16") != std::string::npos);
    wy_buffer_release(buffer);
  }
  info.role = 999;
  WY_TEST_CHECK(wy_node_set_a11y(ctx, wy_context_root(ctx), &info) == WY_ERR_INVALID_ARGUMENT);
  info.role = WY_A11Y_ROLE_BUTTON;
  std::string oversized((size_t{1} << 20) + 1, 'a');
  info.name = oversized.c_str();
  info.description = nullptr;
  WY_TEST_CHECK(wy_node_set_a11y(ctx, wy_context_root(ctx), &info) == WY_ERR_INVALID_ARGUMENT);
  wy_context_destroy(ctx);
}

void TestTileSparseCoverage() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 512;
  config.height = 512;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 16.0f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 16.0f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 64.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 64.0f;
  box_style.background = wy_color{255, 0, 0, 255};
  WY_TEST_CHECK(wy_box_create(ctx, wy_context_root(ctx), &box_style) != 0);

  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    wy_image_release(image);
  }
  wy_frame_stats stats = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK_EQ(stats.tile_count, 4u);
  WY_TEST_CHECK(stats.tile_rasterized > 0);
  WY_TEST_CHECK(stats.tile_rasterized < stats.tile_count);
  WY_TEST_CHECK_EQ(stats.tile_cache_misses, stats.tile_count);
  wy_context_destroy(ctx);
}

void TestAmbientShadowDamage() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 256;
  config.height = 256;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.allow_software_fallback = 0;
  config.raster_threads = 0;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{0, 0, 0, 255};
  WY_TEST_CHECK_EQ(wy_node_set_style(ctx, wy_context_root(ctx), &root_style), WY_OK);

  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 100.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 100.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 40.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 40.0f;
  style.background = wy_color{255, 255, 255, 255};
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &style);
  WY_TEST_CHECK(box != 0);

  auto capture_pixels = [&](std::vector<uint8_t>* out) {
    wy_image* image = nullptr;
    if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
      return false;
    }
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    bool ok = pixels != nullptr && width == 256 && height == 256;
    if (ok) {
      out->resize(static_cast<size_t>(stride) * height);
      for (uint32_t y = 0; y < height; ++y) {
        std::memcpy(out->data() + static_cast<size_t>(y) * stride,
                    pixels + static_cast<size_t>(y) * stride, stride);
      }
    }
    wy_image_release(image);
    return ok;
  };
  auto pixel = [](const std::vector<uint8_t>& pixels, uint32_t stride, int x, int y) {
    return pixels.data() + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
  };
  std::vector<uint8_t> first;
  WY_TEST_CHECK(capture_pixels(&first));
  WY_TEST_CHECK(!first.empty());
  if (first.empty()) {
    wy_context_destroy(ctx);
    return;
  }
  const uint32_t stride = 256u * 4u;
  WY_TEST_CHECK(pixel(first, stride, 85, 120)[1] <= 3);
  WY_TEST_CHECK(pixel(first, stride, 150, 120)[0] <= 3);

  style.shadow_color = wy_color{255, 0, 0, 255};
  style.shadow_offset_x = 20.0f;
  style.shadow_offset_y = 0.0f;
  style.shadow_blur = 0.0f;
  style.shadow_ambient_color = wy_color{0, 255, 0, 255};
  style.shadow_ambient_offset_x = -20.0f;
  style.shadow_ambient_offset_y = 0.0f;
  style.shadow_ambient_blur = 0.0f;
  WY_TEST_CHECK_EQ(wy_node_set_style(ctx, box, &style), WY_OK);
  std::vector<uint8_t> second;
  WY_TEST_CHECK(capture_pixels(&second));
  WY_TEST_CHECK_EQ(second.size(), first.size());
  if (second.size() == first.size()) {
    const uint8_t* ambient = pixel(second, stride, 85, 120);
    const uint8_t* primary = pixel(second, stride, 150, 120);
    WY_TEST_CHECK(ambient[1] >= 250 && ambient[0] <= 3 && ambient[2] <= 3);
    WY_TEST_CHECK(primary[0] >= 250 && primary[1] <= 3 && primary[2] <= 3);
    const uint8_t* untouched = pixel(second, stride, 10, 10);
    WY_TEST_CHECK(untouched[0] <= 3 && untouched[1] <= 3 && untouched[2] <= 3);
  }
  wy_rect damage[16] = {};
  const uint32_t damage_count =
      wy_context_get_damage_rects(ctx, damage, static_cast<uint32_t>(std::size(damage)));
  WY_TEST_CHECK(damage_count > 0);
  auto covered = [&](float x, float y) {
    for (uint32_t index = 0; index < damage_count && index < std::size(damage); ++index) {
      if (x >= damage[index].x && x < damage[index].x + damage[index].w && y >= damage[index].y &&
          y < damage[index].y + damage[index].h) {
        return true;
      }
    }
    return false;
  };
  WY_TEST_CHECK(covered(85.5f, 120.5f));
  WY_TEST_CHECK(covered(150.5f, 120.5f));
  wy_context_destroy(ctx);
}

void TestTileDamageAndCache() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 512;
  config.height = 512;
  config.headless = 1;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 20, 30, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, wy_context_root(ctx), &root_style) == WY_OK);

  auto make_box = [&](float left, float top, wy_color color) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.position = WY_POSITION_ABSOLUTE;
    style.left.kind = WY_LENGTH_PX;
    style.left.value = left;
    style.top.kind = WY_LENGTH_PX;
    style.top.value = top;
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 80.0f;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = 80.0f;
    style.background = color;
    return wy_box_create(ctx, wy_context_root(ctx), &style);
  };
  const wy_node first = make_box(16.0f, 16.0f, wy_color{255, 0, 0, 255});
  const wy_node second = make_box(400.0f, 400.0f, wy_color{0, 255, 0, 255});
  WY_TEST_CHECK(first != 0 && second != 0);

  wy_image* image = nullptr;
  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    wy_image_release(image);
  }
  wy_frame_stats stats = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK_EQ(stats.tile_cache_misses, stats.tile_count);
  const uint32_t full_damage = wy_context_get_damage_rects(ctx, nullptr, 0);
  WY_TEST_CHECK(full_damage > 0);

  wy_style changed = {};
  wy_style_init(&changed, sizeof(changed));
  changed.position = WY_POSITION_ABSOLUTE;
  changed.left.kind = WY_LENGTH_PX;
  changed.left.value = 400.0f;
  changed.top.kind = WY_LENGTH_PX;
  changed.top.value = 400.0f;
  changed.width.kind = WY_LENGTH_PX;
  changed.width.value = 80.0f;
  changed.height.kind = WY_LENGTH_PX;
  changed.height.value = 80.0f;
  changed.background = wy_color{0, 0, 255, 255};
  WY_TEST_CHECK(wy_node_set_style(ctx, second, &changed) == WY_OK);

  WY_TEST_CHECK(wy_context_capture(ctx, &image) == WY_OK);
  WY_TEST_CHECK(image != nullptr);
  if (image != nullptr) {
    wy_image_release(image);
  }
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &stats) == WY_OK);
  WY_TEST_CHECK(stats.tile_cache_hits > 0);
  WY_TEST_CHECK(stats.tile_cache_misses > 0);
  WY_TEST_CHECK(stats.tile_cache_misses < stats.tile_count);
  const uint32_t partial_damage = wy_context_get_damage_rects(ctx, nullptr, 0);
  WY_TEST_CHECK(partial_damage > 0);
  wy_rect damage[16] = {};
  WY_TEST_CHECK(wy_context_get_damage_rects(
                    ctx, damage, static_cast<uint32_t>(std::size(damage))) == partial_damage);
  float damage_area = 0.0f;
  for (uint32_t index = 0; index < partial_damage && index < std::size(damage); ++index) {
    damage_area += damage[index].w * damage[index].h;
  }
  WY_TEST_CHECK(damage_area > 0.0f);
  WY_TEST_CHECK(damage_area < static_cast<float>(config.width) * config.height);
  wy_context_destroy(ctx);
}

struct DamageSnapshot {
  std::vector<uint8_t> rgba;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

wy_style CommandDamageBoxStyle(wy_color color) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = 420.0f;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = 420.0f;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 28.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 28.0f;
  style.border_radius[0] = 14.0f;
  style.border_radius[1] = 14.0f;
  style.border_radius[2] = 14.0f;
  style.border_radius[3] = 14.0f;
  style.background = color;
  return style;
}

void BuildCommandDamageScene(wy_context* ctx, const std::string& label, wy_color box_color,
                             wy_node* box_out, wy_node* text_out) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 20, 30, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 20.0f;
  text_style.color = wy_color{235, 240, 250, 255};
  const wy_node text = wy_text_create(ctx, wy_context_root(ctx), label.c_str(),
                                      static_cast<uint32_t>(label.size()), &text_style);
  const wy_style box_style = CommandDamageBoxStyle(box_color);
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &box_style);
  if (box_out != nullptr) {
    *box_out = box;
  }
  if (text_out != nullptr) {
    *text_out = text;
  }
}

bool RenderCommandDamagePersistent(wy_context* ctx) {
  if (ctx == nullptr || ctx->backend == nullptr || ctx->frame == nullptr) {
    return false;
  }
  return ctx->backend->render(ctx, *ctx->frame, &ctx->software_image);
}

bool CaptureCommandDamageReference(const wy_config& config, const std::string& label,
                                   wy_color box_color, DamageSnapshot* out) {
  wy_context* reference = wy_context_create(&config);
  if (reference == nullptr) {
    return false;
  }
  BuildCommandDamageScene(reference, label, box_color, nullptr, nullptr);
  wy_context_commit(reference, WY_COMMIT_FORCE);
  wy_image* image = nullptr;
  const bool captured = wy_context_capture(reference, &image) == WY_OK && image != nullptr;
  if (captured) {
    const uint8_t* pixels = wy_image_data(image, &out->width, &out->height, &out->stride);
    if (pixels == nullptr || out->stride == 0) {
      out->rgba.clear();
    } else {
      out->rgba.assign(pixels, pixels + static_cast<size_t>(out->stride) * out->height);
    }
  }
  if (image != nullptr) {
    wy_image_release(image);
  }
  wy_context_destroy(reference);
  return captured && !out->rgba.empty();
}

bool SameDamageImage(const DamageSnapshot& snapshot, const wenyi::Image& image) {
  if (snapshot.width != image.width || snapshot.height != image.height ||
      snapshot.stride != image.stride || snapshot.rgba.size() != image.rgba.size()) {
    return false;
  }
  return std::memcmp(snapshot.rgba.data(), image.rgba.data(), image.rgba.size()) == 0;
}

void TestSoftwareCommandDamage() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 512;
  config.height = 512;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.allow_software_fallback = 0;
  config.raster_threads = 0;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_node box = 0;
  wy_node text = 0;
  const std::string label = "Static text far from the animated control";
  BuildCommandDamageScene(ctx, label, wy_color{220, 70, 60, 255}, &box, &text);
  WY_TEST_CHECK(box != 0 && text != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  const auto first_begin = std::chrono::steady_clock::now();
  const bool first_rendered = RenderCommandDamagePersistent(ctx);
  const auto first_end = std::chrono::steady_clock::now();
  WY_TEST_CHECK(first_rendered);
  wy_frame_stats first_stats = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &first_stats) == WY_OK);
  WY_TEST_CHECK_EQ(first_stats.tile_cache_misses, first_stats.tile_count);
  WY_TEST_CHECK(first_stats.tile_rasterized > 0);
  const std::vector<uint8_t> first_pixels = ctx->software_image.rgba;

  const wy_style changed = CommandDamageBoxStyle(wy_color{60, 180, 90, 255});
  WY_TEST_CHECK(wy_node_set_style(ctx, box, &changed) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const auto damage_begin = std::chrono::steady_clock::now();
  const bool damage_rendered = RenderCommandDamagePersistent(ctx);
  const auto damage_end = std::chrono::steady_clock::now();
  WY_TEST_CHECK(damage_rendered);
  wy_frame_stats damage_stats = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &damage_stats) == WY_OK);
  const wenyi::SoftwareFrameState& state = ctx->software_frame;
  WY_TEST_CHECK(state.last_exact_damage);
  WY_TEST_CHECK(state.last_damage_texts == 0);
  WY_TEST_CHECK(state.last_damage_pixels > 0);
  WY_TEST_CHECK(state.last_damage_pixels < 256u * 256u);
  WY_TEST_CHECK(state.last_damage_draws > 0);
  const uint64_t damage_pixels_evidence = state.last_damage_pixels;
  const uint32_t damage_rects_evidence = state.last_damage_rects;
  const uint32_t damage_draws_evidence = state.last_damage_draws;
  const uint32_t damage_texts_evidence = state.last_damage_texts;
  WY_TEST_CHECK_EQ(damage_stats.tile_rasterized, 0u);
  WY_TEST_CHECK(damage_stats.tile_cache_hits > 0);
  WY_TEST_CHECK(damage_stats.tile_cache_misses > 0);
  WY_TEST_CHECK(damage_stats.tile_cache_misses < damage_stats.tile_count);
  WY_TEST_CHECK(damage_stats.dirty_rects > 0);

  // Pixels outside command damage must be byte-identical to the previous
  // framebuffer: static text and every other tile stay retained.
  wy_rect damage[16] = {};
  const uint32_t damage_count =
      wy_context_get_damage_rects(ctx, damage, static_cast<uint32_t>(std::size(damage)));
  WY_TEST_CHECK(damage_count > 0);
  uint64_t outside_changes = 0;
  for (uint32_t y = 0; y < ctx->software_image.height; ++y) {
    for (uint32_t x = 0; x < ctx->software_image.width; ++x) {
      bool inside = false;
      for (uint32_t index = 0; index < damage_count; ++index) {
        if (static_cast<float>(x) >= damage[index].x &&
            static_cast<float>(x) < damage[index].x + damage[index].w &&
            static_cast<float>(y) >= damage[index].y &&
            static_cast<float>(y) < damage[index].y + damage[index].h) {
          inside = true;
          break;
        }
      }
      if (inside) {
        continue;
      }
      const size_t offset =
          static_cast<size_t>(y) * ctx->software_image.stride + static_cast<size_t>(x) * 4;
      if (std::memcmp(first_pixels.data() + offset, ctx->software_image.rgba.data() + offset, 4) !=
          0) {
        ++outside_changes;
      }
    }
  }
  WY_TEST_CHECK_EQ(outside_changes, 0u);

  DamageSnapshot reference;
  WY_TEST_CHECK(
      CaptureCommandDamageReference(config, label, wy_color{60, 180, 90, 255}, &reference));
  WY_TEST_CHECK(SameDamageImage(reference, ctx->software_image));

  const auto no_damage_begin = std::chrono::steady_clock::now();
  const bool no_damage_rendered = RenderCommandDamagePersistent(ctx);
  const auto no_damage_end = std::chrono::steady_clock::now();
  WY_TEST_CHECK(no_damage_rendered);
  wy_frame_stats no_damage_stats = {};
  WY_TEST_CHECK(wy_context_get_frame_stats(ctx, &no_damage_stats) == WY_OK);
  WY_TEST_CHECK_EQ(no_damage_stats.tile_cache_hits, no_damage_stats.tile_count);
  WY_TEST_CHECK_EQ(no_damage_stats.tile_cache_misses, 0u);
  WY_TEST_CHECK_EQ(no_damage_stats.tile_rasterized, 0u);
  WY_TEST_CHECK_EQ(no_damage_stats.dirty_rects, 0u);
  WY_TEST_CHECK_EQ(wy_context_get_damage_rects(ctx, nullptr, 0), 0u);
  WY_TEST_CHECK(!ctx->software_frame.last_exact_damage);
  WY_TEST_CHECK_EQ(ctx->software_frame.last_damage_pixels, 0u);

  // A changed text command is font-dependent; the backend must fall back
  // instead of assuming its estimated ink bounds are exact.
  const std::string changed_label = "Changed static text";
  WY_TEST_CHECK(wy_node_set_text(ctx, text, changed_label.c_str(),
                                 static_cast<uint32_t>(changed_label.size())) == WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const auto text_begin = std::chrono::steady_clock::now();
  const bool text_rendered = RenderCommandDamagePersistent(ctx);
  const auto text_end = std::chrono::steady_clock::now();
  WY_TEST_CHECK(text_rendered);
  WY_TEST_CHECK(!ctx->software_frame.last_exact_damage);
  DamageSnapshot text_reference;
  WY_TEST_CHECK(CaptureCommandDamageReference(config, changed_label, wy_color{60, 180, 90, 255},
                                              &text_reference));
  WY_TEST_CHECK(SameDamageImage(text_reference, ctx->software_image));

  const auto micros = [](const auto& begin, const auto& end) {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(end - begin).count());
  };
  std::printf(
      "{\"case\":\"software_command_damage\",\"first_render_us\":%llu,"
      "\"damage_render_us\":%llu,\"no_damage_render_us\":%llu,"
      "\"text_fallback_render_us\":%llu,\"first_tile_misses\":%u,"
      "\"damage_tile_hits\":%u,\"damage_tile_misses\":%u,\"damage_tiles_rasterized\":%u,"
      "\"damage_rects\":%u,\"damage_pixels\":%llu,\"damage_draws\":%u,"
      "\"damage_texts\":%u,\"no_damage_rects\":%u}\n",
      static_cast<unsigned long long>(micros(first_begin, first_end)),
      static_cast<unsigned long long>(micros(damage_begin, damage_end)),
      static_cast<unsigned long long>(micros(no_damage_begin, no_damage_end)),
      static_cast<unsigned long long>(micros(text_begin, text_end)), first_stats.tile_cache_misses,
      damage_stats.tile_cache_hits, damage_stats.tile_cache_misses, damage_stats.tile_rasterized,
      damage_rects_evidence, static_cast<unsigned long long>(damage_pixels_evidence),
      damage_draws_evidence, damage_texts_evidence, no_damage_stats.dirty_rects);
  wy_context_destroy(ctx);
}

void TestCppWrapper() {
  wy::Config config;
  config.headless = true;
  auto document = wy::Document::create(config);
  WY_TEST_CHECK(document.has_value());
  if (!document) {
    return;
  }
  auto root = document->root();
  WY_TEST_CHECK(root.valid());

  auto card = wy::div(root, wy::Style{}.padding(16).gap(8).background(0x112233ff));
  card.set_debug_name("card");
  auto text = document->span(card, "Hello", wy::TextStyle{}.size(20).color(0xffffffff));
  WY_TEST_CHECK(text.valid());

  auto canvas = document->canvas(card);
  WY_TEST_CHECK(canvas.begin());
  canvas.rect({0, 0, 40, 40}, 6).fill(0xff0000ff);
  WY_TEST_CHECK(canvas.end() == WY_OK);

  WY_TEST_CHECK_EQ(document->commit(), 1);
  auto dump = document->dump_tree();
  WY_TEST_CHECK(dump.has_value());
  if (dump) {
    WY_TEST_CHECK(dump->text().find("card") != std::string_view::npos);
  }
  wy_tree_dump_desc dump_desc = {};
  wy_tree_dump_desc_init(&dump_desc);
  dump_desc.flags = WY_TREE_DUMP_PRETTY | WY_TREE_DUMP_SUMMARY;
  auto dump_ex = document->dump_tree_ex(dump_desc);
  WY_TEST_CHECK(dump_ex.has_value());
  if (dump_ex) {
    WY_TEST_CHECK(dump_ex->text().find("\"mode\": \"summary\"") != std::string_view::npos);
    WY_TEST_CHECK(dump_ex->text().find('\n') != std::string_view::npos);
    WY_TEST_CHECK(dump_ex->text().find("card") != std::string_view::npos);
  }
  wy_text_metrics measured = {};
  WY_TEST_CHECK(
      wy::text_measure(document->context(), "Hello", wy::TextStyle{}, 0.0f, 0, &measured) == WY_OK);
  WY_TEST_CHECK(measured.line_count == 1 && measured.width > 0.0f && measured.height > 0.0f &&
                measured.ascent > 0.0f);
  auto display = document->dump_display_list();
  WY_TEST_CHECK(display.has_value());
  WY_TEST_CHECK(document->inject_pointer(WY_EVENT_POINTER_DOWN, 12.0f, 12.0f, 1) == WY_OK);
  WY_TEST_CHECK(document->inject_key(WY_EVENT_KEY_DOWN, 65, 0) == WY_OK);
  WY_TEST_CHECK(document->inject_text("x", 1) == WY_OK);
  WY_TEST_CHECK(document->inject_wheel(12.0f, 12.0f, 0.0f, 1.0f, 0) == WY_OK);
  auto events = document->dump_events();
  WY_TEST_CHECK(events.has_value());
  if (events) {
    WY_TEST_CHECK(events->text().find("\"type\":8") != std::string_view::npos);
  }
  document->clear_events();
  auto cleared = document->dump_events();
  WY_TEST_CHECK(cleared.has_value());
  if (cleared) {
    WY_TEST_CHECK(cleared->text().find("\"events\":[]") != std::string_view::npos);
  }
}

std::string GetStringForTest(wy_context* ctx, wy_component component, uint32_t property) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, property, &value), WY_OK);
  if (value.kind != WY_VALUE_STR || value.str.data == nullptr) {
    return std::string();
  }
  return std::string(value.str.data, value.str.len);
}

int64_t GetI64ForTest(wy_context* ctx, wy_component component, uint32_t property) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, property, &value), WY_OK);
  return value.kind == WY_VALUE_I64 ? value.i64 : static_cast<int64_t>(value.u64);
}

double GetF64ForTest(wy_context* ctx, wy_component component, uint32_t property) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, property, &value), WY_OK);
  return value.f64;
}

struct OverlayEventProbe {
  int dismiss_requested = 0;
  int dismissed = 0;
  int canceled = 0;
  int closed = 0;
  int layout_changed = 0;
  int activated = 0;
  int raw_key_down = 0;
  int raw_pointer_enter = 0;
  int raw_text_input = 0;
  int raw_text_editing = 0;
  int raw_text_candidates = 0;
  int node_key_down = 0;
  int64_t request_reason = -1;
  int64_t dismiss_reason = -1;
  bool veto = false;
};

int32_t WY_CALL ObserveOverlayEvent(void* user, const wy_component_event* event) {
  auto* probe = static_cast<OverlayEventProbe*>(user);
  if (probe == nullptr || event == nullptr) {
    return WY_EVENT_STOP;
  }
  if (event->event_id == WY_EVENT_DISMISS_REQUESTED) {
    ++probe->dismiss_requested;
    if (event->payload.kind == WY_VALUE_I64) {
      probe->request_reason = event->payload.i64;
    }
    return probe->veto ? WY_EVENT_STOP : WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_COMPONENT_EVENT_KEY_DOWN) {
    ++probe->raw_key_down;
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_COMPONENT_EVENT_POINTER_ENTER) {
    ++probe->raw_pointer_enter;
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_COMPONENT_EVENT_TEXT_INPUT) {
    ++probe->raw_text_input;
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_COMPONENT_EVENT_TEXT_EDITING) {
    ++probe->raw_text_editing;
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_COMPONENT_EVENT_TEXT_CANDIDATES) {
    ++probe->raw_text_candidates;
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_EVENT_DISMISSED) {
    ++probe->dismissed;
    if (event->payload.kind == WY_VALUE_I64) {
      probe->dismiss_reason = event->payload.i64;
    }
  } else if (event->event_id == WY_EVENT_CANCELED) {
    ++probe->canceled;
  } else if (event->event_id == WY_EVENT_LAYOUT_CHANGED) {
    ++probe->layout_changed;
  } else if (event->event_id == WY_EVENT_CLOSED) {
    ++probe->closed;
  } else if (event->event_id == WY_EVENT_ACTIVATED) {
    ++probe->activated;
  }
  return WY_EVENT_CONTINUE;
}

int CountNodeKeyEvent(void* user, const wy_event* event) {
  auto* probe = static_cast<OverlayEventProbe*>(user);
  if (probe != nullptr && event != nullptr && event->type == WY_EVENT_KEY_DOWN) {
    ++probe->node_key_down;
  }
  return 0;
}

std::string ReadDiagnosticBuffer(wy_buffer* buffer) {
  if (buffer == nullptr) {
    return std::string();
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string text = data == nullptr ? std::string() : std::string(data, size);
  wy_buffer_release(buffer);
  return text;
}

bool QueryOverlayLayer(wy_context* ctx, wy_component component, wy_overlay_layer* out) {
  *out = wy_overlay_layer{};
  bool received = false;
  std::pair<wy_overlay_layer*, bool*> state{out, &received};
  const wy_status status = wy_component_query(
      ctx, component, WY_QUERY_OVERLAY_LAYER, nullptr, 0,
      [](void* user, const wy_query_item* item) -> wy_status {
        auto* state = static_cast<std::pair<wy_overlay_layer*, bool*>*>(user);
        if (item != nullptr && item->data != nullptr &&
            item->data_size >= sizeof(wy_overlay_layer)) {
          *state->first = *static_cast<const wy_overlay_layer*>(item->data);
          *state->second = true;
        }
        return WY_QUERY_STOP;
      },
      &state);
  return status == WY_OK && received;
}

bool QueryOverlayPlacement(wy_context* ctx, wy_component component, wy_overlay_placement* out) {
  *out = wy_overlay_placement{};
  bool received = false;
  std::pair<wy_overlay_placement*, bool*> state{out, &received};
  const wy_status status = wy_component_query(
      ctx, component, WY_QUERY_OVERLAY_PLACEMENT, nullptr, 0,
      [](void* user, const wy_query_item* item) -> wy_status {
        auto* state = static_cast<std::pair<wy_overlay_placement*, bool*>*>(user);
        if (item != nullptr && item->data != nullptr &&
            item->data_size >= sizeof(wy_overlay_placement)) {
          *state->first = *static_cast<const wy_overlay_placement*>(item->data);
          *state->second = true;
        }
        return WY_QUERY_STOP;
      },
      &state);
  return status == WY_OK && received;
}

void TestOverlayPlacementMath() {
  using namespace wenyi;
  auto near = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
  OverlayPlacementSpec base;
  base.viewport = wy_rect{0.0f, 0.0f, 400.0f, 320.0f};
  base.has_anchor = true;
  base.anchor = wy_rect{170.0f, 140.0f, 60.0f, 20.0f};
  base.width = 100.0f;
  base.height = 40.0f;
  base.gap = 4.0f;
  struct PlacementCase {
    int32_t placement;
    float x;
    float y;
  };
  const PlacementCase cases[] = {
      {WY_POPUP_PLACEMENT_BOTTOM_START, 170.0f, 164.0f},
      {WY_POPUP_PLACEMENT_BOTTOM_END, 130.0f, 164.0f},
      {WY_POPUP_PLACEMENT_TOP_START, 170.0f, 96.0f},
      {WY_POPUP_PLACEMENT_TOP_END, 130.0f, 96.0f},
      {WY_POPUP_PLACEMENT_RIGHT_START, 234.0f, 140.0f},
      {WY_POPUP_PLACEMENT_RIGHT_END, 234.0f, 120.0f},
      {WY_POPUP_PLACEMENT_LEFT_START, 66.0f, 140.0f},
      {WY_POPUP_PLACEMENT_LEFT_END, 66.0f, 120.0f},
      {WY_POPUP_PLACEMENT_CENTER, 150.0f, 130.0f},
  };
  for (const PlacementCase& entry : cases) {
    OverlayPlacementSpec spec = base;
    spec.placement = entry.placement;
    const OverlayPlacementSolution solved = ComputeOverlayPlacement(spec);
    WY_TEST_CHECK(near(solved.rect.x, entry.x) && near(solved.rect.y, entry.y));
    WY_TEST_CHECK(near(solved.rect.w, 100.0f) && near(solved.rect.h, 40.0f));
    WY_TEST_CHECK_EQ(solved.requested_placement, entry.placement);
    WY_TEST_CHECK_EQ(solved.resolved_placement, entry.placement);
    WY_TEST_CHECK((solved.flags &
                   (WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_X | WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_Y |
                    WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_X | WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_Y)) ==
                  0);
  }

  // RTL mirrors horizontal alignment and left/right side placements.
  OverlayPlacementSpec rtl = base;
  rtl.placement = WY_POPUP_PLACEMENT_BOTTOM_START;
  rtl.rtl = true;
  OverlayPlacementSolution solved = ComputeOverlayPlacement(rtl);
  WY_TEST_CHECK_EQ(solved.resolved_placement, WY_POPUP_PLACEMENT_BOTTOM_END);
  WY_TEST_CHECK(near(solved.rect.x, 130.0f) && near(solved.rect.y, 164.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_RTL) != 0);
  rtl.placement = WY_POPUP_PLACEMENT_RIGHT_START;
  solved = ComputeOverlayPlacement(rtl);
  WY_TEST_CHECK_EQ(solved.resolved_placement, WY_POPUP_PLACEMENT_LEFT_START);
  WY_TEST_CHECK(near(solved.rect.x, 66.0f) && near(solved.rect.y, 140.0f));

  // Primary-axis flip when the preferred side leaves the viewport.
  OverlayPlacementSpec flip = base;
  flip.anchor = wy_rect{170.0f, 280.0f, 60.0f, 20.0f};
  flip.placement = WY_POPUP_PLACEMENT_BOTTOM_START;
  solved = ComputeOverlayPlacement(flip);
  WY_TEST_CHECK_EQ(solved.resolved_placement, WY_POPUP_PLACEMENT_TOP_START);
  WY_TEST_CHECK(near(solved.rect.y, 236.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_Y) != 0);
  flip.anchor = wy_rect{350.0f, 140.0f, 30.0f, 20.0f};
  flip.placement = WY_POPUP_PLACEMENT_RIGHT_START;
  solved = ComputeOverlayPlacement(flip);
  WY_TEST_CHECK_EQ(solved.resolved_placement, WY_POPUP_PLACEMENT_LEFT_START);
  WY_TEST_CHECK(near(solved.rect.x, 246.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_X) != 0);

  // Collision padding shifts and clamps inside the padded viewport.
  OverlayPlacementSpec padded = base;
  padded.anchor = wy_rect{5.0f, 140.0f, 20.0f, 20.0f};
  padded.placement = WY_POPUP_PLACEMENT_BOTTOM_START;
  padded.collision_padding = 12.0f;
  solved = ComputeOverlayPlacement(padded);
  WY_TEST_CHECK(near(solved.rect.x, 12.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_X) != 0);
  padded.anchor = wy_rect{100.0f, 290.0f, 40.0f, 20.0f};
  solved = ComputeOverlayPlacement(padded);
  WY_TEST_CHECK_EQ(solved.resolved_placement, WY_POPUP_PLACEMENT_TOP_START);
  WY_TEST_CHECK(near(solved.rect.y, 246.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_FLIPPED_Y) != 0);

  // Oversized overlays clamp to the padded top-left and mark CLAMPED.
  OverlayPlacementSpec oversized = base;
  oversized.anchor = wy_rect{200.0f, 160.0f, 0.0f, 0.0f};
  oversized.width = 500.0f;
  oversized.height = 400.0f;
  oversized.collision_padding = 8.0f;
  oversized.placement = WY_POPUP_PLACEMENT_CENTER;
  solved = ComputeOverlayPlacement(oversized);
  WY_TEST_CHECK(near(solved.rect.x, 8.0f) && near(solved.rect.y, 8.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_CLAMPED) != 0);
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_X) != 0);
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_Y) != 0);

  // Anchor point placement clamps to the viewport and has no arrow.
  OverlayPlacementSpec point;
  point.viewport = wy_rect{0.0f, 0.0f, 400.0f, 300.0f};
  point.has_anchor = false;
  point.width = 100.0f;
  point.height = 40.0f;
  point.offset_x = 350.0f;
  point.offset_y = 250.0f;
  point.collision_padding = 8.0f;
  point.arrow_size = 10.0f;
  solved = ComputeOverlayPlacement(point);
  WY_TEST_CHECK(near(solved.rect.x, 292.0f) && near(solved.rect.y, 250.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_ANCHOR_POINT) != 0);
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_SHIFTED_X) != 0);
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_ARROW) == 0);
  WY_TEST_CHECK(solved.arrow.w == 0.0f && solved.arrow.h == 0.0f);

  // Arrow geometry sits on the overlay edge facing the anchor and stays inside.
  OverlayPlacementSpec arrow = base;
  arrow.anchor = wy_rect{150.0f, 140.0f, 100.0f, 20.0f};
  arrow.placement = WY_POPUP_PLACEMENT_BOTTOM_START;
  arrow.width = 120.0f;
  arrow.height = 50.0f;
  arrow.arrow_size = 10.0f;
  solved = ComputeOverlayPlacement(arrow);
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_ARROW) != 0);
  WY_TEST_CHECK(near(solved.arrow.x, 195.0f) && near(solved.arrow.y, solved.rect.y));
  WY_TEST_CHECK(near(solved.arrow.w, 10.0f) && near(solved.arrow.h, 10.0f));
  arrow.placement = WY_POPUP_PLACEMENT_RIGHT_START;
  solved = ComputeOverlayPlacement(arrow);
  WY_TEST_CHECK(near(solved.arrow.x, solved.rect.x));
  WY_TEST_CHECK(near(solved.arrow.y, 145.0f));
  arrow.placement = WY_POPUP_PLACEMENT_TOP_START;
  solved = ComputeOverlayPlacement(arrow);
  WY_TEST_CHECK(near(solved.arrow.y, solved.rect.y + solved.rect.h - 10.0f));

  // Match-anchor-width resolves the effective overlay width.
  OverlayPlacementSpec match = base;
  match.anchor = wy_rect{100.0f, 80.0f, 120.0f, 30.0f};
  match.width = 50.0f;
  match.match_anchor_width = true;
  match.placement = WY_POPUP_PLACEMENT_BOTTOM_START;
  solved = ComputeOverlayPlacement(match);
  WY_TEST_CHECK(near(solved.rect.w, 120.0f) && near(solved.rect.x, 100.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_MATCH_WIDTH) != 0);

  // NaN/Inf and negative guards produce a finite deterministic result.
  OverlayPlacementSpec guarded;
  guarded.viewport =
      wy_rect{std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
              -10.0f, std::numeric_limits<float>::quiet_NaN()};
  guarded.has_anchor = true;
  guarded.anchor =
      wy_rect{std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
              -5.0f, std::numeric_limits<float>::quiet_NaN()};
  guarded.width = std::numeric_limits<float>::quiet_NaN();
  guarded.height = -20.0f;
  guarded.placement = 99;
  guarded.offset_x = std::numeric_limits<float>::infinity();
  guarded.offset_y = -std::numeric_limits<float>::infinity();
  guarded.collision_padding = std::numeric_limits<float>::quiet_NaN();
  guarded.gap = std::numeric_limits<float>::quiet_NaN();
  guarded.arrow_size = std::numeric_limits<float>::infinity();
  solved = ComputeOverlayPlacement(guarded);
  WY_TEST_CHECK(std::isfinite(solved.rect.x) && std::isfinite(solved.rect.y));
  WY_TEST_CHECK(std::isfinite(solved.rect.w) && std::isfinite(solved.rect.h));
  WY_TEST_CHECK(std::isfinite(solved.arrow.x) && std::isfinite(solved.arrow.y));
  WY_TEST_CHECK(std::isfinite(solved.arrow.w) && std::isfinite(solved.arrow.h));
  WY_TEST_CHECK(solved.rect.w >= 0.0f && solved.rect.h >= 0.0f);
  WY_TEST_CHECK_EQ(solved.requested_placement, WY_POPUP_PLACEMENT_BOTTOM_START);
  WY_TEST_CHECK_EQ(solved.resolved_placement, WY_POPUP_PLACEMENT_BOTTOM_START);
  OverlayPlacementSpec negative = base;
  negative.collision_padding = -5.0f;
  negative.arrow_size = -10.0f;
  negative.gap = -5.0f;
  solved = ComputeOverlayPlacement(negative);
  WY_TEST_CHECK(near(solved.rect.y, 160.0f));
  WY_TEST_CHECK((solved.flags & WY_OVERLAY_PLACEMENT_FLAG_ARROW) == 0);
}

void SetStyleBox(wy_style* style, float x, float y, float width, float height) {
  style->position = WY_POSITION_ABSOLUTE;
  style->left.kind = WY_LENGTH_PX;
  style->left.value = x;
  style->top.kind = WY_LENGTH_PX;
  style->top.value = y;
  style->width.kind = WY_LENGTH_PX;
  style->width.value = width;
  style->height.kind = WY_LENGTH_PX;
  style->height.value = height;
}

void wy_style_set_abs(wy_style* style, float x, float y, float width, float height) {
  SetStyleBox(style, x, y, width, height);
}

void TestCoreScrollableAndTextAreaRegressions() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style area_style = {};
  wy_style_init(&area_style, sizeof(area_style));
  area_style.position = WY_POSITION_ABSOLUTE;
  area_style.width.kind = WY_LENGTH_PX;
  area_style.width.value = 260.0f;
  area_style.height.kind = WY_LENGTH_PX;
  area_style.height.value = 104.5f;
  area_style.left.kind = WY_LENGTH_PX;
  area_style.left.value = 20.0f;
  area_style.top.kind = WY_LENGTH_PX;
  area_style.top.value = 20.0f;
  area_style.padding[0] = area_style.padding[1] = area_style.padding[2] = area_style.padding[3] =
      12.0f;
  area_style.border_width[0] = area_style.border_width[1] = area_style.border_width[2] =
      area_style.border_width[3] = 1.0f;
  wy_text_style area_text = {};
  wy_text_style_init(&area_text);
  area_text.size = 14.0f;
  area_text.line_height = 19.6f;
  area_text.wrap = 1;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TEXT_AREA;
  desc.parent = root;
  desc.style = &area_style;
  desc.text_style = &area_text;
  wy_component area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &area), WY_OK);
  WY_TEST_CHECK(area != 0);
  if (area == 0) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "alpha", 5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  wy_value caret = wy_value_i64(5);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &caret, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetStringForTest(ctx, area, WY_PROP_TEXT) == "alpha\n");
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, area, WY_PROP_CARET), 6);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, area, WY_PROP_SELECTION_START), 6);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, area, WY_PROP_SELECTION_END), 6);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wenyi::Node* area_node = wenyi::FindNode(ctx, area);
  wenyi::ComponentData* area_data = wenyi::DataFor(ctx, area);
  WY_TEST_CHECK(area_node != nullptr && area_data != nullptr);
  const wenyi::Node* text_node =
      area_data != nullptr ? wenyi::FindNode(ctx, area_data->text_node) : nullptr;
  WY_TEST_CHECK(text_node != nullptr);
  if (text_node != nullptr && area_node != nullptr && area_data != nullptr) {
    WY_TEST_CHECK(std::fabs(text_node->layout.h - 39.2f) < 0.2f);
    WY_TEST_CHECK(text_node->layout.x >= area_node->layout.x + 12.0f);
    WY_TEST_CHECK(std::fabs(area_data->text_scroll_y) < 0.05f);
    // The internal scrollbar exists, is hidden when two short lines fit, and
    // paints above the editor content when overflow is present.
    WY_TEST_CHECK(area_data->scrollbar_track_node != 0);
    WY_TEST_CHECK(area_data->scrollbar_thumb_node != 0);
    const wenyi::Node* track = wenyi::FindNode(ctx, area_data->scrollbar_track_node);
    const wenyi::Node* thumb = wenyi::FindNode(ctx, area_data->scrollbar_thumb_node);
    WY_TEST_CHECK(track != nullptr && thumb != nullptr);
    if (track != nullptr && thumb != nullptr) {
      WY_TEST_CHECK(!track->visible && !thumb->visible);
    }
  }

  // Enter replaces a selection, participates in undo/redo, respects read-only
  // and max length, and never inserts a newline into single-line Input.
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "hello", 5), WY_OK);
  wy_value selection[2] = {wy_value_i64(1), wy_value_i64(4)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_SELECTION, selection, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetStringForTest(ctx, area, WY_PROP_TEXT) == "h\no");
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, area, WY_PROP_CARET), 2);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_UNDO, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetStringForTest(ctx, area, WY_PROP_TEXT) == "hello");
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_REDO, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(GetStringForTest(ctx, area, WY_PROP_TEXT) == "h\no");
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_READ_ONLY, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetStringForTest(ctx, area, WY_PROP_TEXT) == "h\no");
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, area, WY_PROP_READ_ONLY, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_MAX_LENGTH, 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "123", 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &caret, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
  WY_TEST_CHECK(GetStringForTest(ctx, area, WY_PROP_TEXT) == "123");
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, area, WY_PROP_MAX_LENGTH, 0), WY_OK);

  // CR/CRLF text input is normalized to LF for multiline TextArea.
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, "", 0), WY_OK);
  wy_value zero = wy_value_i64(0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &zero, 1, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "a\rb\r\nc", 6), WY_OK);
  WY_TEST_CHECK(GetStringForTest(ctx, area, WY_PROP_TEXT) == "a\nb\nc");

  wy_style input_style = area_style;
  input_style.top.value = 140.0f;
  input_style.height.value = 38.0f;
  wy_component_desc input_desc = wy_component_desc_zero();
  input_desc.type_id = WY_TYPE_INPUT;
  input_desc.parent = root;
  input_desc.style = &input_style;
  input_desc.text_style = &area_text;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &input_desc, &input), WY_OK);
  if (input != 0) {
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "ab", 2), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    wy_value input_caret = wy_value_i64(2);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_SET_CARET, &input_caret, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0), WY_OK);
    WY_TEST_CHECK(GetStringForTest(ctx, input, WY_PROP_TEXT) == "ab");
    WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "\r", 1), WY_OK);
    WY_TEST_CHECK(GetStringForTest(ctx, input, WY_PROP_TEXT) == "ab");
    WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "c\r\n", 3), WY_OK);
    WY_TEST_CHECK(GetStringForTest(ctx, input, WY_PROP_TEXT) == "abc");
  }

  // Wrapping preserves left-to-right line/order and long unbroken words fill
  // lines instead of wrapping one character per line.
  const char* long_text =
      "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho "
      "sigma tau upsilon phi chi psi omega and more words to overflow the viewport "
      "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho "
      "sigma tau upsilon phi chi psi omega and more words to guarantee vertical scrolling in "
      "every font backend and at fractional scales";
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, long_text,
                                        static_cast<uint32_t>(std::string_view(long_text).size())),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  const wy_value end_caret = wy_value_i64(static_cast<int64_t>(std::string_view(long_text).size()));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &end_caret, 1, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  area_data = wenyi::DataFor(ctx, area);
  area_node = wenyi::FindNode(ctx, area);
  text_node = area_data != nullptr ? wenyi::FindNode(ctx, area_data->text_node) : nullptr;
  WY_TEST_CHECK(area_data != nullptr && area_node != nullptr && text_node != nullptr);
  if (area_data != nullptr && area_node != nullptr && text_node != nullptr) {
    const wenyi::Font* font = wenyi::ResolveContextFont(ctx, 0);
    wenyi::TextLayoutOptions options;
    options.size = area_text.size;
    options.line_height = area_text.line_height;
    options.max_width = text_node->layout.w;
    options.pixel_scale = 1.0f;
    options.wrap = area_text.wrap;
    const std::shared_ptr<const wenyi::TextLayout> layout =
        font->LayoutTextShared(long_text, options);
    WY_TEST_CHECK(layout != nullptr && layout->lines.size() >= 2);
    if (layout != nullptr) {
      std::string joined;
      for (const wenyi::TextLine& line : layout->lines) {
        WY_TEST_CHECK(!line.rtl);
        WY_TEST_CHECK(!line.glyphs.empty());
        if (!line.glyphs.empty()) {
          WY_TEST_CHECK(line.glyphs.front().cluster == 0u);
          WY_TEST_CHECK(!line.glyphs.front().rtl);
        }
        joined += line.text;
      }
      WY_TEST_CHECK(joined == long_text);
    }
    WY_TEST_CHECK(area_data->text_scroll_y > 0.0f);
    WY_TEST_CHECK(text_node->layout.y < area_node->layout.y);
    const wenyi::Node* track = wenyi::FindNode(ctx, area_data->scrollbar_track_node);
    const wenyi::Node* thumb = wenyi::FindNode(ctx, area_data->scrollbar_thumb_node);
    WY_TEST_CHECK(track != nullptr && thumb != nullptr);
    if (track != nullptr && thumb != nullptr) {
      WY_TEST_CHECK(track->visible && thumb->visible);
      WY_TEST_CHECK(thumb->layout.h >= 16.0f && thumb->layout.h < track->layout.h);
      WY_TEST_CHECK(std::fabs(thumb->layout.x + thumb->layout.w * 0.5f -
                              (track->layout.x + track->layout.w * 0.5f)) < 0.1f);
    }
    const double before_scroll = area_data->text_scroll_y;
    const float before_thumb_y = thumb != nullptr ? thumb->layout.y : 0.0f;
    WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, area_node->layout.x + 20.0f,
                                             area_node->layout.y + 20.0f, 0.0f, -20.0f, 0),
                     WY_OK);
    WY_TEST_CHECK(area_data->text_scroll_y < before_scroll);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    area_data = wenyi::DataFor(ctx, area);
    const wenyi::Node* thumb_after =
        area_data != nullptr ? wenyi::FindNode(ctx, area_data->scrollbar_thumb_node) : nullptr;
    WY_TEST_CHECK(thumb_after != nullptr && thumb_after->layout.y < before_thumb_y);
    // The wheel scroll must survive the next commit (no caret-reveal snap back).
    WY_TEST_CHECK(area_data != nullptr && area_data->text_scroll_y < before_scroll);
    WY_TEST_CHECK(area_data != nullptr &&
                  std::fabs(area_data->text_scroll_y -
                            std::clamp(area_data->text_scroll_y, 0.0f, 1.0e9f)) < 0.01f);
  }

  // Long unbroken word fills each wrapped line greedily.
  WY_TEST_CHECK_EQ(
      wy_component_set_str(ctx, area, WY_PROP_TEXT,
                           "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", 62),
      WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  area_data = wenyi::DataFor(ctx, area);
  text_node = area_data != nullptr ? wenyi::FindNode(ctx, area_data->text_node) : nullptr;
  if (area_data != nullptr && text_node != nullptr) {
    const wenyi::Font* font = wenyi::ResolveContextFont(ctx, 0);
    wenyi::TextLayoutOptions options;
    options.size = area_text.size;
    options.line_height = area_text.line_height;
    options.max_width = text_node->layout.w;
    options.pixel_scale = 1.0f;
    options.wrap = area_text.wrap;
    const std::shared_ptr<const wenyi::TextLayout> layout = font->LayoutTextShared(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", options);
    WY_TEST_CHECK(layout != nullptr && layout->lines.size() >= 2 && layout->lines.size() <= 8);
    if (layout != nullptr) {
      WY_TEST_CHECK(layout->lines.front().text.size() > 5u);
      WY_TEST_CHECK(layout->lines.front().glyphs.size() > 5u);
    }
  }

  // Internal scrollbar drag updates the TextArea scroll offset and thumb.
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, area, WY_PROP_TEXT, long_text,
                                        static_cast<uint32_t>(std::string_view(long_text).size())),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, area, WY_ACTION_SET_CARET, &zero, 1, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  area_data = wenyi::DataFor(ctx, area);
  const wenyi::Node* drag_track =
      area_data != nullptr ? wenyi::FindNode(ctx, area_data->scrollbar_track_node) : nullptr;
  const wenyi::Node* drag_thumb =
      area_data != nullptr ? wenyi::FindNode(ctx, area_data->scrollbar_thumb_node) : nullptr;
  WY_TEST_CHECK(drag_track != nullptr && drag_thumb != nullptr);
  if (area_data != nullptr && drag_track != nullptr && drag_thumb != nullptr) {
    WY_TEST_CHECK(drag_track->visible && drag_thumb->visible);
    const float px = drag_thumb->layout.x + drag_thumb->layout.w * 0.5f;
    const float py = drag_thumb->layout.y + drag_thumb->layout.h * 0.5f;
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, px, py, 1), WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, px,
                                               drag_track->layout.y + drag_track->layout.h, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, px,
                                               drag_track->layout.y + drag_track->layout.h, 1),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    area_data = wenyi::DataFor(ctx, area);
    WY_TEST_CHECK(area_data != nullptr && area_data->text_scroll_y > 0.0f);
  }

  // Native wheel containment: wheel over an overflowing inner List scrolls
  // the list while an enclosing overflowing ScrollArea stays put.
  wy_style outer_style = {};
  wy_style_init(&outer_style, sizeof(outer_style));
  SetStyleBox(&outer_style, 20.0f, 180.0f, 360.0f, 160.0f);
  wy_component outer = 0;
  wy_component_desc outer_desc = wy_component_desc_zero();
  outer_desc.type_id = WY_TYPE_SCROLL_AREA;
  outer_desc.parent = root;
  outer_desc.style = &outer_style;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &outer_desc, &outer), WY_OK);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.width.kind = WY_LENGTH_PERCENT;
  content_style.width.value = 100.0f;
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = 500.0f;
  wy_component_desc content_desc = wy_component_desc_zero();
  content_desc.type_id = WY_TYPE_CONTAINER;
  content_desc.parent = outer;
  content_desc.style = &content_style;
  wy_component content = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &content_desc, &content), WY_OK);
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  list_style.position = WY_POSITION_ABSOLUTE;
  SetStyleBox(&list_style, 10.0f, 10.0f, 200.0f, 90.0f);
  list_style.overflow_x = WY_OVERFLOW_HIDDEN;
  list_style.overflow_y = WY_OVERFLOW_HIDDEN;
  wy_component_desc list_desc = wy_component_desc_zero();
  list_desc.type_id = WY_TYPE_LIST;
  list_desc.parent = content;
  list_desc.style = &list_style;
  wy_component list = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &list_desc, &list), WY_OK);
  for (int index = 0; index < 20; ++index) {
    const std::string item = "Row " + std::to_string(index);
    wy_value argument = wy_value_str(item.data(), static_cast<uint32_t>(item.size()));
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_APPEND_ITEM, &argument, 1, nullptr),
                     WY_OK);
  }
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect list_rect = wy_node_get_layout(ctx, list);
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, list_rect.x + list_rect.w * 0.5f,
                                           list_rect.y + list_rect.h * 0.5f, 0.0f, 30.0f, 0),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetF64ForTest(ctx, list, WY_PROP_OFFSET) > 0.0);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, outer, WY_PROP_OFFSET)) < 0.01);
  // Hit testing clips overflowing scrolled content to the ScrollArea viewport.
  const wy_node below = wenyi::HitTestSceneNode(ctx, root, 60.0f, 180.0f + 190.0f);
  WY_TEST_CHECK(below == root || below == 0 || !wenyi::IsDescendant(ctx, outer, below));

  wy_context_destroy(ctx);
}

void TestCoreModalViewportCentering() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style parent_style = {};
  wy_style_init(&parent_style, sizeof(parent_style));
  parent_style.position = WY_POSITION_ABSOLUTE;
  wy_style_set_abs(&parent_style, 40.0f, 50.0f, 200.0f, 120.0f);
  wy_component_desc parent_desc = wy_component_desc_zero();
  parent_desc.type_id = WY_TYPE_CONTAINER;
  parent_desc.parent = root;
  parent_desc.style = &parent_style;
  wy_component parent = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &parent_desc, &parent), WY_OK);
  wy_style modal_style = {};
  wy_style_init(&modal_style, sizeof(modal_style));
  modal_style.width.kind = WY_LENGTH_PX;
  modal_style.width.value = 240.0f;
  modal_style.height.kind = WY_LENGTH_PX;
  modal_style.height.value = 120.0f;
  wy_component_desc modal_desc = wy_component_desc_zero();
  modal_desc.type_id = WY_TYPE_MODAL;
  modal_desc.parent = parent;
  modal_desc.style = &modal_style;
  wy_component modal = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &modal_desc, &modal), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_rect rect = wy_node_get_layout(ctx, modal);
  WY_TEST_CHECK(std::fabs(rect.x - 200.0f) < 0.1f && std::fabs(rect.y - 180.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 800, 600, 1200, 900, 1.5f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, modal);
  WY_TEST_CHECK(std::fabs(rect.x - 280.0f) < 0.1f && std::fabs(rect.y - 240.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 2.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, modal);
  WY_TEST_CHECK(std::fabs(rect.x - 80.0f) < 0.1f && std::fabs(rect.y - 90.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 640, 480, 640, 480, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  // Explicit left/top override remains parent-relative, not viewport-centered.
  wy_style explicit_style = modal_style;
  wy_style_set_abs(&explicit_style, 30.0f, 40.0f, 240.0f, 120.0f);
  wy_component_desc explicit_desc = modal_desc;
  explicit_desc.style = &explicit_style;
  wy_component explicit_modal = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &explicit_desc, &explicit_modal), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, explicit_modal, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, explicit_modal);
  WY_TEST_CHECK(std::fabs(rect.x - (40.0f + 30.0f)) < 0.1f &&
                std::fabs(rect.y - (50.0f + 40.0f)) < 0.1f);

  // Explicit transform override also disables auto centering.
  wy_style transform_style = modal_style;
  transform_style.position = WY_POSITION_ABSOLUTE;
  transform_style.transform[4] = 15.0f;
  transform_style.transform[5] = 25.0f;
  wy_component_desc transform_desc = modal_desc;
  transform_desc.style = &transform_style;
  wy_component transform_modal = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &transform_desc, &transform_modal), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, transform_modal, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, transform_modal);
  WY_TEST_CHECK(std::fabs(rect.x - 40.0f) < 0.1f && std::fabs(rect.y - 50.0f) < 0.1f);

  // Notification and Tooltip semantics stay distinct from Modal centering.
  // A default notification occupies the top-right toast area, not the center.
  wy_style notice_style = {};
  wy_style_init(&notice_style, sizeof(notice_style));
  notice_style.width.kind = WY_LENGTH_PX;
  notice_style.width.value = 200.0f;
  notice_style.height.kind = WY_LENGTH_PX;
  notice_style.height.value = 40.0f;
  wy_component_desc notice_desc = wy_component_desc_zero();
  notice_desc.type_id = WY_TYPE_NOTIFICATION;
  notice_desc.parent = root;
  notice_desc.style = &notice_style;
  wy_component notice = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &notice_desc, &notice), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  rect = wy_node_get_layout(ctx, notice);
  WY_TEST_CHECK(std::fabs(rect.x - 424.0f) < 0.1f && std::fabs(rect.y - 16.0f) < 0.1f);

  wy_context_destroy(ctx);
}

void TestCoreOverlayPlacement() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto abs_style = [](float x, float y, float w, float h) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetStyleBox(&style, x, y, w, h);
    return style;
  };
  auto box_style = [](float w, float h) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    return style;
  };
  auto make_component = [&](uint32_t type, wy_component parent, const wy_style* style) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type;
    desc.parent = parent;
    desc.style = style;
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
    return component;
  };
  auto expect_rect = [&](wy_component component, float x, float y, float w, float h) {
    const wy_rect rect = wy_node_get_layout(ctx, component);
    WY_TEST_CHECK(std::fabs(rect.x - x) < 0.1f && std::fabs(rect.y - y) < 0.1f &&
                  std::fabs(rect.w - w) < 0.1f && std::fabs(rect.h - h) < 0.1f);
  };

  // Tooltip: centered below the anchor, clamped to the viewport, flipped above
  // on bottom overflow, and recomputed on anchor movement/resize.
  wy_style anchor_style = abs_style(100.0f, 100.0f, 80.0f, 30.0f);
  const wy_component anchor = make_component(WY_TYPE_CONTAINER, root, &anchor_style);
  wy_style tooltip_style = box_style(120.0f, 32.0f);
  const wy_component tooltip = make_component(WY_TYPE_TOOLTIP, root, &tooltip_style);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 80.0f, 134.0f, 120.0f, 32.0f);
  const wenyi::Node* tooltip_node = wenyi::FindNode(ctx, tooltip);
  WY_TEST_CHECK(tooltip_node != nullptr);
  if (tooltip_node != nullptr) {
    WY_TEST_CHECK_EQ(tooltip_node->style.z_index, 30);
    WY_TEST_CHECK_EQ(tooltip_node->style.position, WY_POSITION_ABSOLUTE);
  }

  wy_style moved_anchor = abs_style(420.0f, 100.0f, 80.0f, 30.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, anchor, &moved_anchor), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 400.0f, 134.0f, 120.0f, 32.0f);

  wy_style left_anchor = abs_style(10.0f, 100.0f, 20.0f, 30.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, anchor, &left_anchor), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 0.0f, 134.0f, 120.0f, 32.0f);

  wy_style right_anchor = abs_style(610.0f, 100.0f, 20.0f, 30.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, anchor, &right_anchor), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 520.0f, 134.0f, 120.0f, 32.0f);

  wy_style bottom_anchor = abs_style(200.0f, 430.0f, 80.0f, 30.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, anchor, &bottom_anchor), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 180.0f, 394.0f, 120.0f, 32.0f);

  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 800, 600, 800, 600, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 180.0f, 464.0f, 120.0f, 32.0f);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 640, 480, 640, 480, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 180.0f, 394.0f, 120.0f, 32.0f);

  wy_style top_anchor = abs_style(200.0f, 0.0f, 80.0f, 30.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, anchor, &top_anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 640, 40, 640, 40, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 180.0f, 0.0f, 120.0f, 32.0f);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 640, 480, 640, 480, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(tooltip, 180.0f, 34.0f, 120.0f, 32.0f);

  // Explicit left/top placement stays parent-relative even with an anchor.
  wy_style explicit_tooltip = box_style(120.0f, 32.0f);
  explicit_tooltip.position = WY_POSITION_ABSOLUTE;
  explicit_tooltip.left.kind = WY_LENGTH_PX;
  explicit_tooltip.left.value = 30.0f;
  explicit_tooltip.top.kind = WY_LENGTH_PX;
  explicit_tooltip.top.value = 40.0f;
  const wy_component explicit_handle = make_component(WY_TYPE_TOOLTIP, root, &explicit_tooltip);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, explicit_handle, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, explicit_handle, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(explicit_handle, 30.0f, 40.0f, 120.0f, 32.0f);

  // A non-identity transform also disables automatic anchored placement.
  wy_style transform_tooltip = box_style(120.0f, 32.0f);
  transform_tooltip.transform[4] = 12.0f;
  transform_tooltip.transform[5] = 18.0f;
  const wy_component transform_handle = make_component(WY_TYPE_TOOLTIP, root, &transform_tooltip);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, transform_handle, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, transform_handle, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(transform_handle, 0.0f, 0.0f, 120.0f, 32.0f);

  // A tooltip without an anchor keeps its ordinary parent-relative default.
  wy_style anchorless_style = box_style(120.0f, 32.0f);
  const wy_component anchorless = make_component(WY_TYPE_TOOLTIP, root, &anchorless_style);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, anchorless, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(anchorless, 0.0f, 0.0f, 120.0f, 32.0f);

  // A single explicit axis overrides that axis only; the other axis remains
  // anchored.
  wy_style left_only_tooltip = box_style(120.0f, 32.0f);
  left_only_tooltip.left.kind = WY_LENGTH_PX;
  left_only_tooltip.left.value = 30.0f;
  const wy_component left_only = make_component(WY_TYPE_TOOLTIP, root, &left_only_tooltip);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, left_only, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, left_only, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(left_only, 30.0f, 34.0f, 120.0f, 32.0f);

  // An anchor nested under a scrolled ScrollArea moves with the scroll offset
  // and the tooltip follows it both immediately and after the next layout.
  wy_style scroll_style = abs_style(300.0f, 200.0f, 200.0f, 100.0f);
  const wy_component scroll = make_component(WY_TYPE_SCROLL_AREA, root, &scroll_style);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.width.kind = WY_LENGTH_PERCENT;
  content_style.width.value = 100.0f;
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = 300.0f;
  content_style.flex_shrink = 0.0f;
  const wy_component content = make_component(WY_TYPE_CONTAINER, scroll, &content_style);
  wy_style nested_anchor_style = abs_style(20.0f, 150.0f, 80.0f, 30.0f);
  const wy_component nested_anchor =
      make_component(WY_TYPE_CONTAINER, content, &nested_anchor_style);
  wy_style nested_tooltip_style = box_style(120.0f, 32.0f);
  const wy_component nested_tooltip = make_component(WY_TYPE_TOOLTIP, root, &nested_tooltip_style);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, nested_tooltip, WY_PROP_ANCHOR, nested_anchor),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, nested_tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(nested_anchor, 320.0f, 350.0f, 80.0f, 30.0f);
  expect_rect(nested_tooltip, 300.0f, 384.0f, 120.0f, 32.0f);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scroll, WY_PROP_OFFSET, 120.0), WY_OK);
  expect_rect(nested_anchor, 320.0f, 230.0f, 80.0f, 30.0f);
  expect_rect(nested_tooltip, 300.0f, 264.0f, 120.0f, 32.0f);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(nested_anchor, 320.0f, 230.0f, 80.0f, 30.0f);
  expect_rect(nested_tooltip, 300.0f, 264.0f, 120.0f, 32.0f);

  // Notification: top-right viewport toast area, deterministic vertical stack
  // by node id, restacking when hidden, and clamped inside the viewport.
  wy_style notice_one_style = box_style(200.0f, 50.0f);
  const wy_component notice_one = make_component(WY_TYPE_NOTIFICATION, root, &notice_one_style);
  wy_style notice_two_style = box_style(180.0f, 40.0f);
  const wy_component notice_two = make_component(WY_TYPE_NOTIFICATION, root, &notice_two_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_one, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_two, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(notice_one, 424.0f, 16.0f, 200.0f, 50.0f);
  expect_rect(notice_two, 444.0f, 74.0f, 180.0f, 40.0f);
  const wenyi::Node* notice_node = wenyi::FindNode(ctx, notice_one);
  WY_TEST_CHECK(notice_node != nullptr);
  if (notice_node != nullptr) {
    WY_TEST_CHECK_EQ(notice_node->style.z_index, 50);
  }

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_one, WY_PROP_OPEN, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(notice_two, 444.0f, 16.0f, 180.0f, 40.0f);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_one, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(notice_one, 424.0f, 16.0f, 200.0f, 50.0f);
  expect_rect(notice_two, 444.0f, 74.0f, 180.0f, 40.0f);

  // Window resize, device-scale change and page zoom reflow the toast area.
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 800, 600, 1200, 900, 1.5f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(notice_one, 584.0f, 16.0f, 200.0f, 50.0f);
  expect_rect(notice_two, 604.0f, 74.0f, 180.0f, 40.0f);
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 2.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(notice_one, 184.0f, 16.0f, 200.0f, 50.0f);
  expect_rect(notice_two, 204.0f, 74.0f, 180.0f, 40.0f);
  WY_TEST_CHECK_EQ(wy_context_set_page_zoom(ctx, 1.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 640, 480, 640, 480, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(notice_one, 424.0f, 16.0f, 200.0f, 50.0f);
  expect_rect(notice_two, 444.0f, 74.0f, 180.0f, 40.0f);

  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 200, 100, 200, 100, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(notice_one, 0.0f, 16.0f, 200.0f, 50.0f);
  expect_rect(notice_two, 4.0f, 60.0f, 180.0f, 40.0f);
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 640, 480, 640, 480, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  // A notification nested under a padded parent still uses the viewport toast
  // area; explicit insets stay parent-relative and participate in auto stack
  // only on their auto axes.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_one, WY_PROP_OPEN, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, notice_two, WY_PROP_OPEN, 0), WY_OK);
  wy_style notice_parent_style = abs_style(40.0f, 50.0f, 200.0f, 120.0f);
  notice_parent_style.padding[0] = 10.0f;
  notice_parent_style.padding[1] = 10.0f;
  notice_parent_style.padding[2] = 10.0f;
  notice_parent_style.padding[3] = 10.0f;
  const wy_component notice_parent = make_component(WY_TYPE_CONTAINER, root, &notice_parent_style);
  wy_style nested_notice_style = box_style(160.0f, 30.0f);
  const wy_component nested_notice =
      make_component(WY_TYPE_NOTIFICATION, notice_parent, &nested_notice_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, nested_notice, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(nested_notice, 464.0f, 16.0f, 160.0f, 30.0f);

  wy_style explicit_notice_style = box_style(100.0f, 30.0f);
  explicit_notice_style.position = WY_POSITION_ABSOLUTE;
  explicit_notice_style.left.kind = WY_LENGTH_PX;
  explicit_notice_style.left.value = 20.0f;
  explicit_notice_style.top.kind = WY_LENGTH_PX;
  explicit_notice_style.top.value = 30.0f;
  const wy_component explicit_notice =
      make_component(WY_TYPE_NOTIFICATION, notice_parent, &explicit_notice_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, explicit_notice, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(explicit_notice, 70.0f, 90.0f, 100.0f, 30.0f);

  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, nested_notice, WY_PROP_OPEN, 0), WY_OK);
  wy_style top_only_notice_style = box_style(100.0f, 30.0f);
  top_only_notice_style.position = WY_POSITION_ABSOLUTE;
  top_only_notice_style.top.kind = WY_LENGTH_PX;
  top_only_notice_style.top.value = 250.0f;
  const wy_component top_only_notice =
      make_component(WY_TYPE_NOTIFICATION, root, &top_only_notice_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, top_only_notice, WY_PROP_OPEN, 1), WY_OK);
  wy_style auto_notice_style = box_style(100.0f, 30.0f);
  const wy_component auto_notice = make_component(WY_TYPE_NOTIFICATION, root, &auto_notice_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, auto_notice, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(top_only_notice, 524.0f, 250.0f, 100.0f, 30.0f);
  expect_rect(auto_notice, 524.0f, 16.0f, 100.0f, 30.0f);

  wy_style transform_notice_style = box_style(100.0f, 30.0f);
  transform_notice_style.transform[4] = 10.0f;
  transform_notice_style.transform[5] = 20.0f;
  const wy_component transform_notice =
      make_component(WY_TYPE_NOTIFICATION, root, &transform_notice_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, transform_notice, WY_PROP_OPEN, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_rect(transform_notice, 0.0f, 0.0f, 100.0f, 30.0f);
  expect_rect(auto_notice, 524.0f, 16.0f, 100.0f, 30.0f);

  wy_context_destroy(ctx);
}

void TestCoreRangePointerInteraction() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  // The Range host is a row that also holds a client value-text child. Its
  // padding, gap and value text shrink the internal track, so pointer mapping
  // must use the track layout instead of the host row layout.
  wy_style host_style = {};
  wy_style_init(&host_style, sizeof(host_style));
  SetStyleBox(&host_style, 20.0f, 20.0f, 240.0f, 30.0f);
  host_style.padding[1] = 4.0f;
  host_style.padding[3] = 4.0f;
  host_style.gap = 8.0f;
  wy_component_desc range_desc = wy_component_desc_zero();
  range_desc.type_id = WY_TYPE_RANGE;
  range_desc.parent = root;
  range_desc.style = &host_style;
  wy_component range = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &range_desc, &range), WY_OK);
  WY_TEST_CHECK(range != 0);
  if (range == 0) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MAX, 1.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.25), WY_OK);

  wy_style value_style = {};
  wy_style_init(&value_style, sizeof(value_style));
  value_style.width.kind = WY_LENGTH_PX;
  value_style.width.value = 80.0f;
  value_style.height.kind = WY_LENGTH_PX;
  value_style.height.value = 18.0f;
  value_style.flex_shrink = 0.0f;
  wy_component_desc value_desc = wy_component_desc_zero();
  value_desc.type_id = WY_TYPE_TEXT;
  value_desc.parent = range;
  value_desc.style = &value_style;
  wy_component value_text = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &value_desc, &value_text), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, value_text, WY_PROP_TEXT, "Range 0.25", 10), WY_OK);

  // An unrelated child of the Range host outside the internal track must not
  // start slider tracking even though its nearest component is the Range.
  wy_style sibling_style = {};
  wy_style_init(&sibling_style, sizeof(sibling_style));
  sibling_style.position = WY_POSITION_ABSOLUTE;
  sibling_style.left.kind = WY_LENGTH_PX;
  sibling_style.left.value = 190.0f;
  sibling_style.top.kind = WY_LENGTH_PX;
  sibling_style.top.value = 21.0f;
  sibling_style.width.kind = WY_LENGTH_PX;
  sibling_style.width.value = 40.0f;
  sibling_style.height.kind = WY_LENGTH_PX;
  sibling_style.height.value = 6.0f;
  const wy_node sibling = wy_box_create(ctx, range, &sibling_style);
  WY_TEST_CHECK(sibling != 0);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wenyi::ComponentData* data = wenyi::DataFor(ctx, range);
  const wenyi::Node* host = wenyi::FindNode(ctx, range);
  WY_TEST_CHECK(data != nullptr && host != nullptr);
  if (data == nullptr || host == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK(data->track_node != 0 && data->fill_node != 0 && data->thumb_node != 0);
  const wenyi::Node* track = wenyi::FindNode(ctx, data->track_node);
  const wenyi::Node* fill = wenyi::FindNode(ctx, data->fill_node);
  const wenyi::Node* thumb = wenyi::FindNode(ctx, data->thumb_node);
  const wenyi::Node* value_node = wenyi::FindNode(ctx, value_text);
  const wenyi::Node* sibling_node = wenyi::FindNode(ctx, sibling);
  WY_TEST_CHECK(track != nullptr && fill != nullptr && thumb != nullptr && value_node != nullptr &&
                sibling_node != nullptr);
  if (track == nullptr || fill == nullptr || thumb == nullptr || value_node == nullptr ||
      sibling_node == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  const float track_x = track->layout.x;
  const float track_w = track->layout.w;
  const float thumb_w = thumb->layout.w;
  WY_TEST_CHECK(track_w > thumb_w + 20.0f);
  WY_TEST_CHECK(track_w < host->layout.w - 40.0f);
  WY_TEST_CHECK(thumb_w > 0.0f);
  const float center_y = track->layout.y + track->layout.h * 0.5f;
  const double travel = static_cast<double>(track_w - thumb_w);
  auto fraction_x = [&](double fraction) {
    return track_x + thumb_w * 0.5f + static_cast<float>(fraction * travel);
  };
  auto pointer = [&](int32_t type, float x, float y) {
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, type, x, y, 1), WY_OK);
  };
  auto expect_value = [&](double expected) {
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, range, WY_PROP_VALUE) - expected) <= 1.0e-4);
  };
  auto dragging = [&]() {
    const wenyi::ComponentData* current = wenyi::DataFor(ctx, range);
    return current != nullptr && current->dragging;
  };
  auto refresh_visual_nodes = [&]() {
    data = wenyi::DataFor(ctx, range);
    if (data == nullptr) {
      return;
    }
    fill = wenyi::FindNode(ctx, data->fill_node);
    thumb = wenyi::FindNode(ctx, data->thumb_node);
  };

  // Left track edge maps to min, right track edge maps to max.
  pointer(WY_EVENT_POINTER_DOWN, track_x + 0.25f, center_y);
  expect_value(0.0);
  WY_TEST_CHECK(dragging());
  pointer(WY_EVENT_POINTER_UP, track_x + 0.25f, center_y);
  WY_TEST_CHECK(!dragging());
  pointer(WY_EVENT_POINTER_DOWN, track_x + track_w - 0.25f, center_y);
  expect_value(1.0);
  pointer(WY_EVENT_POINTER_UP, track_x + track_w - 0.25f, center_y);

  // Track midpoint maps to midpoint and commits fill/thumb in sync.
  pointer(WY_EVENT_POINTER_DOWN, fraction_x(0.5), center_y);
  expect_value(0.5);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  refresh_visual_nodes();
  WY_TEST_CHECK(fill != nullptr && thumb != nullptr);
  if (fill != nullptr && thumb != nullptr) {
    WY_TEST_CHECK(std::fabs(fill->style.width.value - 50.0f) < 0.01f);
    const float thumb_center = thumb->layout.x + thumb->style.transform[4] + thumb->layout.w * 0.5f;
    WY_TEST_CHECK(std::fabs(thumb_center - fraction_x(0.5)) <= 0.05f);
  }
  pointer(WY_EVENT_POINTER_UP, fraction_x(0.5), center_y);

  // Holding the press and dragging repeatedly across both directions keeps
  // tracking the originally pressed Range, including outside the control.
  pointer(WY_EVENT_POINTER_DOWN, fraction_x(0.5), center_y);
  WY_TEST_CHECK(dragging());
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.8), center_y);
  expect_value(0.8);
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.2), center_y);
  expect_value(0.2);
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.9), 300.0f);
  expect_value(0.9);
  pointer(WY_EVENT_POINTER_MOVE, 2.0f, 300.0f);
  expect_value(0.0);
  pointer(WY_EVENT_POINTER_MOVE, 630.0f, 300.0f);
  expect_value(1.0);
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.4), center_y);
  expect_value(0.4);
  WY_TEST_CHECK(dragging());
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  refresh_visual_nodes();
  if (data != nullptr && fill != nullptr && thumb != nullptr) {
    WY_TEST_CHECK(std::fabs(fill->style.width.value - 40.0f) < 0.01f);
    const float thumb_center = thumb->layout.x + thumb->style.transform[4] + thumb->layout.w * 0.5f;
    WY_TEST_CHECK(std::fabs(thumb_center - fraction_x(0.4)) <= 0.1f);
    WY_TEST_CHECK(std::fabs(track->layout.w - track_w) < 0.01f);
  }
  pointer(WY_EVENT_POINTER_UP, fraction_x(0.4), center_y);
  WY_TEST_CHECK(!dragging());
  expect_value(0.4);
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.75), center_y);
  expect_value(0.4);

  // Grabbing the thumb off-center keeps the value under the pointer until the
  // pointer moves; it must not jump on press.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.25), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  refresh_visual_nodes();
  WY_TEST_CHECK(thumb != nullptr);
  if (thumb != nullptr && data != nullptr) {
    const float thumb_center = thumb->layout.x + thumb->style.transform[4] + thumb->layout.w * 0.5f;
    WY_TEST_CHECK(std::fabs(thumb_center - fraction_x(0.25)) <= 0.1f);
    const float grab = 4.0f;
    const float press_x = thumb_center + grab;
    WY_TEST_CHECK(wenyi::HitTestSceneNode(ctx, root, press_x, center_y) == data->thumb_node);
    pointer(WY_EVENT_POINTER_DOWN, press_x, center_y);
    expect_value(0.25);
    WY_TEST_CHECK(dragging());
    pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.30) + grab, center_y);
    expect_value(0.30);
    pointer(WY_EVENT_POINTER_UP, fraction_x(0.30) + grab, center_y);
    WY_TEST_CHECK(!dragging());
    pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.8), center_y);
    expect_value(0.30);
  }

  // Clicking the value-text component or an unrelated sibling child does not
  // alter the value.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.3), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wenyi::Node* value_node_after = wenyi::FindNode(ctx, value_text);
  const wenyi::Node* sibling_node_after = wenyi::FindNode(ctx, sibling);
  WY_TEST_CHECK(value_node_after != nullptr && sibling_node_after != nullptr);
  if (value_node_after != nullptr && sibling_node_after != nullptr) {
    WY_TEST_CHECK(sibling_node_after->layout.x > track_x + track_w);
    WY_TEST_CHECK(sibling_node_after->layout.y >= host->layout.y);
    WY_TEST_CHECK(sibling_node_after->layout.y + sibling_node_after->layout.h <=
                  host->layout.y + host->layout.h);
    const float text_cx = value_node_after->layout.x + value_node_after->layout.w * 0.5f;
    const float text_cy = value_node_after->layout.y + value_node_after->layout.h * 0.5f;
    WY_TEST_CHECK(wenyi::HitTestSceneNode(ctx, root, text_cx, text_cy) == value_text);
    pointer(WY_EVENT_POINTER_DOWN, text_cx, text_cy);
    pointer(WY_EVENT_POINTER_UP, text_cx, text_cy);
    expect_value(0.3);
    WY_TEST_CHECK(!dragging());
    const float sibling_cx = sibling_node_after->layout.x + sibling_node_after->layout.w * 0.5f;
    const float sibling_cy = sibling_node_after->layout.y + sibling_node_after->layout.h * 0.5f;
    WY_TEST_CHECK(wenyi::HitTestSceneNode(ctx, root, sibling_cx, sibling_cy) == sibling);
    pointer(WY_EVENT_POINTER_DOWN, sibling_cx, sibling_cy);
    expect_value(0.3);
    pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.8), center_y);
    expect_value(0.3);
    pointer(WY_EVENT_POINTER_UP, sibling_cx, sibling_cy);
    expect_value(0.3);
  }

  // A disabled Range ignores pointer input.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, range, WY_PROP_ENABLED, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  pointer(WY_EVENT_POINTER_DOWN, fraction_x(0.75), center_y);
  expect_value(0.3);
  WY_TEST_CHECK(!dragging());
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.25), center_y);
  expect_value(0.3);
  pointer(WY_EVENT_POINTER_UP, fraction_x(0.25), center_y);
  expect_value(0.3);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, range, WY_PROP_ENABLED, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  // Step quantization, rounding and endpoint clamping. Start away from the
  // target so the press lands on the track instead of grabbing the thumb.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.8), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 0.05), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  pointer(WY_EVENT_POINTER_DOWN, fraction_x(0.33), center_y);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, range, WY_PROP_VALUE) - 0.35) <= 1.0e-4);
  pointer(WY_EVENT_POINTER_UP, fraction_x(0.33), center_y);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 0.3), WY_OK);
  pointer(WY_EVENT_POINTER_DOWN, track_x + 1.0f, center_y);
  expect_value(0.0);
  pointer(WY_EVENT_POINTER_MOVE, track_x + track_w - 1.0f, center_y);
  expect_value(1.0);
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.5), center_y);
  expect_value(0.6);
  pointer(WY_EVENT_POINTER_UP, fraction_x(0.5), center_y);

  // Keyboard increment/decrement still uses the configured step.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.5), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, range, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, 0), WY_OK);
  expect_value(0.55);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_LEFT, 0), WY_OK);
  expect_value(0.5);

  // Scrollbar pointer tracking keeps its host-layout and vertical semantics.
  wy_style bar_style = {};
  wy_style_init(&bar_style, sizeof(bar_style));
  SetStyleBox(&bar_style, 320.0f, 20.0f, 16.0f, 100.0f);
  wy_component_desc bar_desc = wy_component_desc_zero();
  bar_desc.type_id = WY_TYPE_SCROLLBAR;
  bar_desc.parent = root;
  bar_desc.style = &bar_style;
  wy_component bar = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &bar_desc, &bar), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, bar, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, bar, WY_PROP_MAX, 100.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect bar_rect = wy_node_get_layout(ctx, bar);
  const float bar_x = bar_rect.x + bar_rect.w * 0.5f;
  pointer(WY_EVENT_POINTER_DOWN, bar_x, bar_rect.y + bar_rect.h * 0.25f);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, bar, WY_PROP_DRAGGING), 1);
  const double bar_down = GetF64ForTest(ctx, bar, WY_PROP_VALUE);
  pointer(WY_EVENT_POINTER_MOVE, bar_x, bar_rect.y + bar_rect.h * 0.75f);
  WY_TEST_CHECK(GetF64ForTest(ctx, bar, WY_PROP_VALUE) > bar_down);
  pointer(WY_EVENT_POINTER_UP, bar_x, bar_rect.y + bar_rect.h * 0.75f);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, bar, WY_PROP_DRAGGING), 0);

  // A full-size paint-only Canvas overlay child (the custom-drawn slider
  // pattern) covers the internal track and receives hit testing. Dragging
  // through it must still update the Range and preserve thumb grab offset.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.25), WY_OK);
  wy_style canvas_style = {};
  wy_style_init(&canvas_style, sizeof(canvas_style));
  canvas_style.position = WY_POSITION_ABSOLUTE;
  canvas_style.left.kind = WY_LENGTH_PX;
  canvas_style.left.value = 0.0f;
  canvas_style.top.kind = WY_LENGTH_PX;
  canvas_style.top.value = 0.0f;
  canvas_style.width.kind = WY_LENGTH_PX;
  canvas_style.width.value = 232.0f;
  canvas_style.height.kind = WY_LENGTH_PX;
  canvas_style.height.value = 22.0f;
  canvas_style.z_index = 1;
  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  canvas_desc.style = canvas_style;
  const wy_node canvas_overlay = wy_canvas_create(ctx, range, &canvas_desc);
  WY_TEST_CHECK(canvas_overlay != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wenyi::ComponentData* overlay_data = wenyi::DataFor(ctx, range);
  const wenyi::Node* overlay_track =
      overlay_data != nullptr ? wenyi::FindNode(ctx, overlay_data->track_node) : nullptr;
  const wenyi::Node* overlay_thumb =
      overlay_data != nullptr ? wenyi::FindNode(ctx, overlay_data->thumb_node) : nullptr;
  const wenyi::Node* overlay_node = wenyi::FindNode(ctx, canvas_overlay);
  WY_TEST_CHECK(overlay_track != nullptr && overlay_thumb != nullptr && overlay_node != nullptr);
  if (overlay_data != nullptr && overlay_track != nullptr && overlay_thumb != nullptr &&
      overlay_node != nullptr) {
    const float overlay_track_x = overlay_track->layout.x;
    const float overlay_track_y = overlay_track->layout.y;
    const float overlay_track_w = overlay_track->layout.w;
    const float overlay_center_y = overlay_track_y + overlay_track->layout.h * 0.5f;
    const float overlay_thumb_w = overlay_thumb->layout.w;
    const double overlay_travel = static_cast<double>(overlay_track_w - overlay_thumb_w);
    auto overlay_fraction_x = [&](double fraction) {
      return overlay_track_x + overlay_thumb_w * 0.5f +
             static_cast<float>(fraction * overlay_travel);
    };
    const float drag_x = overlay_fraction_x(0.40);
    WY_TEST_CHECK(wenyi::HitTestSceneNode(ctx, root, drag_x, overlay_center_y) == canvas_overlay);
    WY_TEST_CHECK(overlay_node->layout.x <= overlay_track_x &&
                  overlay_node->layout.x + overlay_node->layout.w >=
                      overlay_track_x + overlay_track_w);
    WY_TEST_CHECK(overlay_node->layout.y <= overlay_track_y &&
                  overlay_node->layout.y + overlay_node->layout.h >=
                      overlay_track_y + overlay_track->layout.h);
    pointer(WY_EVENT_POINTER_DOWN, drag_x, overlay_center_y);
    expect_value(0.40);
    WY_TEST_CHECK(dragging());
    pointer(WY_EVENT_POINTER_MOVE, overlay_fraction_x(0.80), overlay_center_y);
    expect_value(0.80);
    pointer(WY_EVENT_POINTER_MOVE, overlay_fraction_x(0.15), overlay_center_y);
    expect_value(0.15);
    pointer(WY_EVENT_POINTER_UP, overlay_fraction_x(0.15), overlay_center_y);
    WY_TEST_CHECK(!dragging());
    expect_value(0.15);

    // Pressing the visual thumb through the overlay keeps the grab offset.
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.25), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    overlay_data = wenyi::DataFor(ctx, range);
    overlay_thumb =
        overlay_data != nullptr ? wenyi::FindNode(ctx, overlay_data->thumb_node) : nullptr;
    WY_TEST_CHECK(overlay_thumb != nullptr);
    if (overlay_thumb != nullptr) {
      const float thumb_center_x = overlay_thumb->layout.x + overlay_thumb->style.transform[4] +
                                   overlay_thumb->layout.w * 0.5f;
      const float grab = 4.0f;
      const float press_x = thumb_center_x + grab;
      WY_TEST_CHECK(wenyi::HitTestSceneNode(ctx, root, press_x, overlay_center_y) ==
                    canvas_overlay);
      pointer(WY_EVENT_POINTER_DOWN, press_x, overlay_center_y);
      expect_value(0.25);
      WY_TEST_CHECK(dragging());
      pointer(WY_EVENT_POINTER_MOVE, overlay_fraction_x(0.30) + grab, overlay_center_y);
      expect_value(0.30);
      pointer(WY_EVENT_POINTER_UP, overlay_fraction_x(0.30) + grab, overlay_center_y);
      WY_TEST_CHECK(!dragging());
    }
  }

  // Nested passive container overlays (the Fluent focus-ring shape) are also
  // paint-only Range interaction surfaces when they intersect the track.
  wy_style ring_outer_style = {};
  wy_style_init(&ring_outer_style, sizeof(ring_outer_style));
  ring_outer_style.position = WY_POSITION_ABSOLUTE;
  ring_outer_style.left.kind = WY_LENGTH_PX;
  ring_outer_style.left.value = 0.0f;
  ring_outer_style.top.kind = WY_LENGTH_PX;
  ring_outer_style.top.value = 0.0f;
  ring_outer_style.width.kind = WY_LENGTH_PX;
  ring_outer_style.width.value = 232.0f;
  ring_outer_style.height.kind = WY_LENGTH_PX;
  ring_outer_style.height.value = 22.0f;
  ring_outer_style.z_index = 8;
  wy_component_desc ring_outer_desc = wy_component_desc_zero();
  ring_outer_desc.type_id = WY_TYPE_CONTAINER;
  ring_outer_desc.parent = range;
  ring_outer_desc.style = &ring_outer_style;
  wy_component ring_outer = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &ring_outer_desc, &ring_outer), WY_OK);
  wy_style ring_inner_style = ring_outer_style;
  ring_inner_style.z_index = 9;
  wy_component_desc ring_inner_desc = wy_component_desc_zero();
  ring_inner_desc.type_id = WY_TYPE_CONTAINER;
  ring_inner_desc.parent = ring_outer;
  ring_inner_desc.style = &ring_inner_style;
  wy_component ring_inner = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &ring_inner_desc, &ring_inner), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.25), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  if (ring_outer != 0 && ring_inner != 0) {
    overlay_data = wenyi::DataFor(ctx, range);
    overlay_track =
        overlay_data != nullptr ? wenyi::FindNode(ctx, overlay_data->track_node) : nullptr;
    WY_TEST_CHECK(overlay_track != nullptr);
    if (overlay_track != nullptr) {
      const float ring_center_y = overlay_track->layout.y + overlay_track->layout.h * 0.5f;
      const float ring_press_x = fraction_x(0.5);
      WY_TEST_CHECK(wenyi::HitTestSceneNode(ctx, root, ring_press_x, ring_center_y) == ring_inner);
      pointer(WY_EVENT_POINTER_DOWN, ring_press_x, ring_center_y);
      expect_value(0.5);
      WY_TEST_CHECK(dragging());
      pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.75), ring_center_y);
      expect_value(0.75);
      pointer(WY_EVENT_POINTER_UP, fraction_x(0.75), ring_center_y);
      WY_TEST_CHECK(!dragging());
    }
  }

  wy_context_destroy(ctx);
}

void TestCoreFocusStatePrecedence() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style base = {};
  wy_style_init(&base, sizeof(base));
  SetStyleBox(&base, 20.0f, 20.0f, 200.0f, 32.0f);
  base.background = wy_color{1, 1, 1, 255};
  auto make_component = [&](uint32_t type_id, const wy_style& style) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type_id;
    desc.parent = root;
    desc.style = &style;
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
    return component;
  };
  auto set_states = [&](wy_component component, const wy_style& style) {
    for (uint32_t state = WY_STYLE_STATE_NORMAL; state <= WY_STYLE_STATE_ERROR; ++state) {
      wy_style state_style = style;
      switch (state) {
        case WY_STYLE_STATE_HOVER:
          state_style.background = wy_color{10, 10, 10, 255};
          break;
        case WY_STYLE_STATE_PRESSED:
          state_style.background = wy_color{40, 40, 40, 255};
          break;
        case WY_STYLE_STATE_FOCUS:
          state_style.background = wy_color{70, 70, 70, 255};
          break;
        case WY_STYLE_STATE_DISABLED:
          state_style.background = wy_color{100, 100, 100, 255};
          break;
        case WY_STYLE_STATE_SELECTED:
          state_style.background = wy_color{90, 90, 90, 255};
          break;
        default:
          state_style.background = style.background;
          break;
      }
      WY_TEST_CHECK_EQ(wy_component_set_state_style(ctx, component, state, &state_style), WY_OK);
    }
  };
  auto computed_red = [&](wy_component component) {
    wy_style out = {};
    wy_style_init(&out, sizeof(out));
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, component, WY_QUERY_COMPUTED_STYLE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           if (item->data != nullptr && item->data_size >= sizeof(wy_style)) {
                             *static_cast<wy_style*>(user) =
                                 *static_cast<const wy_style*>(item->data);
                           }
                           return WY_QUERY_STOP;
                         },
                         &out),
                     WY_OK);
    return out.background.r;
  };
  auto state_value = [&](wy_component component) {
    uint64_t state = 0;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, component, WY_QUERY_STATE, nullptr, 0,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<uint64_t*>(user) = item->value.u64;
                           return WY_QUERY_STOP;
                         },
                         &state),
                     WY_OK);
    return state;
  };

  // Text inputs keep focus-visible on pointer focus. Focus must win over
  // hover immediately after the click instead of appearing only on leave.
  const wy_component input = make_component(WY_TYPE_INPUT, base);
  WY_TEST_CHECK(input != 0);
  set_states(input, base);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect input_rect = wy_node_get_layout(ctx, input);
  const float input_cx = input_rect.x + input_rect.w * 0.5f;
  const float input_cy = input_rect.y + input_rect.h * 0.5f;
  WY_TEST_CHECK_EQ(computed_red(input), 1);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, input_cx, input_cy, 0),
                   WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 10);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, input_cx, input_cy, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 40);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, input_cx, input_cy, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 70);
  uint64_t bits = state_value(input);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_FOCUSED) != 0);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_FOCUS_VISIBLE) != 0);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_HOVERED) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 600.0f, 400.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 70);
  bits = state_value(input);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_HOVERED) == 0);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_FOCUS_VISIBLE) != 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_ENABLED, 0), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 100);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, input, WY_PROP_ENABLED, 1), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 70);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, input_cx, input_cy, 0),
                   WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 70);
  wenyi::ComponentData* input_data = wenyi::DataFor(ctx, input);
  WY_TEST_CHECK(input_data != nullptr);
  if (input_data != nullptr) {
    input_data->selected_candidate = 0;
    wenyi::ApplyStateStyle(ctx, input, *input_data);
    WY_TEST_CHECK_EQ(computed_red(input), 90);
    input_data->selected_candidate = -1;
    wenyi::ApplyStateStyle(ctx, input, *input_data);
    WY_TEST_CHECK_EQ(computed_red(input), 70);
  }
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 600.0f, 400.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 70);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(input), 1);

  // Keyboard/programmatic focus on a button wins over hover until a pointer
  // press switches to pointer modality; pointer-focused controls keep
  // hover/pressed feedback because focus_visible is false.
  wy_style button_base = base;
  SetStyleBox(&button_base, 20.0f, 100.0f, 200.0f, 40.0f);
  button_base.background = wy_color{1, 1, 1, 255};
  const wy_component button = make_component(WY_TYPE_BUTTON, button_base);
  WY_TEST_CHECK(button != 0);
  set_states(button, button_base);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_FOCUSABLE, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect button_rect = wy_node_get_layout(ctx, button);
  const float bx = button_rect.x + button_rect.w * 0.5f;
  const float by = button_rect.y + button_rect.h * 0.5f;
  WY_TEST_CHECK_EQ(computed_red(button), 1);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(button), 70);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, bx, by, 0), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(button), 70);
  bits = state_value(button);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_FOCUSED) != 0);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_FOCUS_VISIBLE) != 0);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_HOVERED) != 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 0), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(button), 100);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, button, WY_PROP_ENABLED, 1), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(button), 70);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(button), 40);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, bx, by, 1), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(button), 10);
  bits = state_value(button);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_FOCUSED) != 0);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_FOCUS_VISIBLE) == 0);
  WY_TEST_CHECK((bits & WY_COMPONENT_STATE_HOVERED) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 600.0f, 400.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(computed_red(button), 1);

  wy_context_destroy(ctx);
}

void TestCoreTransformedSubtreeGeometry() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  constexpr float kShiftX = -150.0f;
  constexpr float kShiftY = -800.0f;
  wy_style parent_style = {};
  wy_style_init(&parent_style, sizeof(parent_style));
  SetStyleBox(&parent_style, 0.0f, 0.0f, 640.0f, 480.0f);
  parent_style.transform[4] = kShiftX;
  parent_style.transform[5] = kShiftY;
  wy_component_desc parent_desc = wy_component_desc_zero();
  parent_desc.type_id = WY_TYPE_CONTAINER;
  parent_desc.parent = root;
  parent_desc.style = &parent_style;
  wy_component parent = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &parent_desc, &parent), WY_OK);
  if (parent == 0) {
    wy_context_destroy(ctx);
    return;
  }

  // A text input inside a translated client-ScrollView-shaped parent: layout
  // stays at raw coordinates while the visible transform moves the subtree.
  wy_style input_style = {};
  wy_style_init(&input_style, sizeof(input_style));
  SetStyleBox(&input_style, 250.0f, 860.0f, 240.0f, 32.0f);
  wy_text_style input_text = {};
  wy_text_style_init(&input_text);
  input_text.size = 14.0f;
  input_text.line_height = 18.0f;
  input_text.wrap = 0;
  wy_component_desc input_desc = wy_component_desc_zero();
  input_desc.type_id = WY_TYPE_INPUT;
  input_desc.parent = parent;
  input_desc.style = &input_style;
  input_desc.text_style = &input_text;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &input_desc, &input), WY_OK);
  if (input == 0) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, input, WY_PROP_TEXT, "hello world", 11), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_CARET, 11), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wenyi::ComponentData* data = wenyi::DataFor(ctx, input);
  const wenyi::Node* node = wenyi::FindNode(ctx, input);
  WY_TEST_CHECK(data != nullptr && node != nullptr);
  if (data != nullptr && node != nullptr) {
    const wy_rect visual =
        wy_rect{node->layout.x + kShiftX, node->layout.y + kShiftY, node->layout.w, node->layout.h};
    WY_TEST_CHECK(node->layout.y > 480.0f);
    WY_TEST_CHECK(data->ime_area.x >= visual.x - 0.5f &&
                  data->ime_area.x + data->ime_area.w <= visual.x + visual.w + 0.5f);
    WY_TEST_CHECK(data->ime_area.y >= visual.y - 0.5f &&
                  data->ime_area.y + data->ime_area.h <= visual.y + visual.h + 0.5f);
    WY_TEST_CHECK(data->ime_area.y < visual.y + visual.h);
    WY_TEST_CHECK(data->caret_rect.x >= visual.x - 0.5f &&
                  data->caret_rect.x + data->caret_rect.w <= visual.x + visual.w + 0.5f);
    WY_TEST_CHECK(data->caret_rect.y >= visual.y - 0.5f &&
                  data->caret_rect.y + data->caret_rect.h <= visual.y + visual.h + 0.5f);

    wy_rect queried_ime = {};
    WY_TEST_CHECK_EQ(wy_component_query(ctx, input, WY_QUERY_IME_AREA, nullptr, 0,
                                        &CopyRectQueryThunk, &queried_ime),
                     WY_OK);
    WY_TEST_CHECK(std::fabs(queried_ime.x - data->ime_area.x) < 0.01f);
    WY_TEST_CHECK(std::fabs(queried_ime.y - data->ime_area.y) < 0.01f);
    wy_rect queried_caret = {};
    WY_TEST_CHECK_EQ(wy_component_query(ctx, input, WY_QUERY_CARET_RECT, nullptr, 0,
                                        &CopyRectQueryThunk, &queried_caret),
                     WY_OK);
    WY_TEST_CHECK(std::fabs(queried_caret.x - data->caret_rect.x) < 0.01f);
    WY_TEST_CHECK(std::fabs(queried_caret.y - data->caret_rect.y) < 0.01f);

    // Query points and pointer clicks are scene coordinates and must undo the
    // ancestor transform before mapping into the text box.
    const float center_y = visual.y + visual.h * 0.5f;
    wy_value right_point = wy_value_rect(wy_rect{visual.x + visual.w - 4.0f, center_y, 1.0f, 1.0f});
    int64_t offset = -1;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, input, WY_QUERY_TEXT_OFFSET_AT, &right_point, 1,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<int64_t*>(user) = item->value.i64;
                           return WY_QUERY_STOP;
                         },
                         &offset),
                     WY_OK);
    WY_TEST_CHECK_EQ(offset, 11);
    wy_value left_point = wy_value_rect(wy_rect{visual.x + 4.0f, center_y, 1.0f, 1.0f});
    offset = -1;
    WY_TEST_CHECK_EQ(wy_component_query(
                         ctx, input, WY_QUERY_TEXT_OFFSET_AT, &left_point, 1,
                         [](void* user, const wy_query_item* item) -> wy_status {
                           *static_cast<int64_t*>(user) = item->value.i64;
                           return WY_QUERY_STOP;
                         },
                         &offset),
                     WY_OK);
    WY_TEST_CHECK_EQ(offset, 0);

    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN,
                                               visual.x + visual.w - 4.0f, center_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(GetI64ForTest(ctx, input, WY_PROP_CARET), 11);
    WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, visual.x + visual.w - 4.0f,
                                               center_y, 1),
                     WY_OK);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, visual.x + 4.0f, center_y, 1), WY_OK);
    WY_TEST_CHECK_EQ(GetI64ForTest(ctx, input, WY_PROP_CARET), 0);
    WY_TEST_CHECK_EQ(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, visual.x + 4.0f, center_y, 1), WY_OK);

    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_SELECTION_START, 0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_SELECTION_END, 11), WY_OK);
    SelectionRectCollector selected;
    selected.bounds = visual;
    WY_TEST_CHECK_EQ(wy_component_query(ctx, input, WY_QUERY_SELECTION_RECTS, nullptr, 0,
                                        &CollectSelectionRectThunk, &selected),
                     WY_OK);
    WY_TEST_CHECK(selected.items >= 1 && selected.inside);
  }

  // Range pointer geometry inside the same transformed subtree maps through
  // the inverse transform before comparing against the internal track.
  wy_style range_style = {};
  wy_style_init(&range_style, sizeof(range_style));
  SetStyleBox(&range_style, 220.0f, 980.0f, 200.0f, 24.0f);
  wy_component_desc range_desc = wy_component_desc_zero();
  range_desc.type_id = WY_TYPE_RANGE;
  range_desc.parent = parent;
  range_desc.style = &range_style;
  wy_component range = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &range_desc, &range), WY_OK);
  WY_TEST_CHECK(range != 0);
  if (range != 0) {
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MIN, 0.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_MAX, 1.0), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_STEP, 0.05), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.0), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    wenyi::ComponentData* range_data = wenyi::DataFor(ctx, range);
    WY_TEST_CHECK(range_data != nullptr && range_data->track_node != 0 &&
                  range_data->thumb_node != 0);
    if (range_data != nullptr) {
      const wenyi::Node* track = wenyi::FindNode(ctx, range_data->track_node);
      const wenyi::Node* thumb = wenyi::FindNode(ctx, range_data->thumb_node);
      WY_TEST_CHECK(track != nullptr && thumb != nullptr);
      if (track != nullptr && thumb != nullptr) {
        const float travel = track->layout.w - thumb->layout.w;
        const float scene_x = track->layout.x + thumb->layout.w * 0.5f + travel * 0.5f + kShiftX;
        const float scene_y = track->layout.y + track->layout.h * 0.5f + kShiftY;
        WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, scene_x, scene_y, 1),
                         WY_OK);
        WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, range, WY_PROP_VALUE) - 0.5) <= 0.06);
        WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, scene_x, scene_y, 1),
                         WY_OK);
      }
    }
  }

  // A tooltip anchored to a transformed subtree follows the anchor's visible
  // rect and updates again when the ancestor transform changes.
  wy_style anchor_style = {};
  wy_style_init(&anchor_style, sizeof(anchor_style));
  SetStyleBox(&anchor_style, 250.0f, 1080.0f, 80.0f, 30.0f);
  wy_component_desc anchor_desc = wy_component_desc_zero();
  anchor_desc.type_id = WY_TYPE_CONTAINER;
  anchor_desc.parent = parent;
  anchor_desc.style = &anchor_style;
  wy_component anchor = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &anchor_desc, &anchor), WY_OK);
  wy_style tip_style = {};
  wy_style_init(&tip_style, sizeof(tip_style));
  tip_style.width.kind = WY_LENGTH_PX;
  tip_style.width.value = 120.0f;
  tip_style.height.kind = WY_LENGTH_PX;
  tip_style.height.value = 32.0f;
  wy_component_desc tip_desc = wy_component_desc_zero();
  tip_desc.type_id = WY_TYPE_TOOLTIP;
  tip_desc.parent = root;
  tip_desc.style = &tip_style;
  wy_component tooltip = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &tip_desc, &tooltip), WY_OK);
  if (anchor != 0 && tooltip != 0) {
    WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    wy_rect tip_rect = wy_node_get_layout(ctx, tooltip);
    WY_TEST_CHECK(std::fabs(tip_rect.x - 80.0f) < 0.1f);
    WY_TEST_CHECK(std::fabs(tip_rect.y - 314.0f) < 0.1f);
    wy_style shifted = parent_style;
    shifted.transform[5] = -900.0f;
    WY_TEST_CHECK_EQ(wy_component_set_style(ctx, parent, &shifted), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    tip_rect = wy_node_get_layout(ctx, tooltip);
    WY_TEST_CHECK(std::fabs(tip_rect.x - 80.0f) < 0.1f);
    WY_TEST_CHECK(std::fabs(tip_rect.y - 214.0f) < 0.1f);

    // Raw node transform edits are paint-only for layout; they must still
    // refresh the focused input's scene-space IME metrics and anchored overlay
    // placement.
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const float ime_before_raw_shift = data != nullptr ? data->ime_area.y : 0.0f;
    const wenyi::Node* parent_node = wenyi::FindNode(ctx, parent);
    WY_TEST_CHECK(parent_node != nullptr);
    wy_style raw_shift = {};
    if (parent_node != nullptr) {
      raw_shift = parent_node->style;
    }
    raw_shift.transform[5] = -950.0f;
    WY_TEST_CHECK_EQ(wy_node_set_style(ctx, parent, &raw_shift), WY_OK);
    tip_rect = wy_node_get_layout(ctx, tooltip);
    WY_TEST_CHECK(std::fabs(tip_rect.y - 164.0f) < 0.1f);
    if (data != nullptr) {
      wenyi::ComponentData* current = wenyi::DataFor(ctx, input);
      WY_TEST_CHECK(current != nullptr);
      if (current != nullptr) {
        WY_TEST_CHECK(current->ime_area.y < ime_before_raw_shift - 0.5f);
      }
    }
  }

  wy_context_destroy(ctx);
}

void TestCoreScrollAreaWheelAndThumbDrag() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style scroll_style = {};
  wy_style_init(&scroll_style, sizeof(scroll_style));
  SetStyleBox(&scroll_style, 20.0f, 20.0f, 300.0f, 140.0f);
  wy_component_desc scroll_desc = wy_component_desc_zero();
  scroll_desc.type_id = WY_TYPE_SCROLL_AREA;
  scroll_desc.parent = root;
  scroll_desc.style = &scroll_style;
  wy_component scroll = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &scroll_desc, &scroll), WY_OK);
  if (scroll == 0) {
    wy_context_destroy(ctx);
    return;
  }
  for (int index = 0; index < 16; ++index) {
    wy_style row_style = {};
    wy_style_init(&row_style, sizeof(row_style));
    row_style.width.kind = WY_LENGTH_PERCENT;
    row_style.width.value = 100.0f;
    row_style.height.kind = WY_LENGTH_PX;
    row_style.height.value = 24.0f;
    row_style.flex_shrink = 0.0f;
    wy_component_desc row_desc = wy_component_desc_zero();
    row_desc.type_id = WY_TYPE_TEXT;
    row_desc.parent = scroll;
    row_desc.style = &row_style;
    wy_component row = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &row_desc, &row), WY_OK);
  }
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect scroll_rect = wy_node_get_layout(ctx, scroll);
  const double max_offset = GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET);
  WY_TEST_CHECK(std::fabs(max_offset - 244.0) <= 0.5);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_CONTENT_EXTENT) - 384.0) <= 0.5);

  // Repeated wheel steps with a commit between them must keep the true
  // unscrolled content extent instead of shrinking max_offset as content moves.
  double previous = 0.0;
  for (int step = 0; step < 12; ++step) {
    WY_TEST_CHECK_EQ(
        wy_context_inject_wheel(ctx, scroll_rect.x + 60.0f, scroll_rect.y + 60.0f, 0.0f, 40.0f, 0),
        WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const double offset = GetF64ForTest(ctx, scroll, WY_PROP_OFFSET);
    WY_TEST_CHECK(offset >= previous - 0.01);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET) - max_offset) <= 0.5);
    previous = offset;
  }
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET) - max_offset) <= 0.5);

  // Dragging the internal thumb to successive fractions of its travel must
  // follow the pointer monotonically all the way to max_offset.
  wy_value zero = wy_value_f64(0.0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_TO, &zero, 1, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wenyi::ComponentData* data = wenyi::DataFor(ctx, scroll);
  WY_TEST_CHECK(data != nullptr && data->scrollbar_track_node != 0 &&
                data->scrollbar_thumb_node != 0);
  if (data != nullptr) {
    const wenyi::Node* track = wenyi::FindNode(ctx, data->scrollbar_track_node);
    const wenyi::Node* thumb = wenyi::FindNode(ctx, data->scrollbar_thumb_node);
    WY_TEST_CHECK(track != nullptr && thumb != nullptr && track->visible && thumb->visible);
    if (track != nullptr && thumb != nullptr) {
      const float center_x = thumb->layout.x + thumb->layout.w * 0.5f;
      const float grab_y = thumb->layout.h * 0.5f;
      const float press_y = thumb->layout.y + grab_y;
      const float travel = track->layout.h - thumb->layout.h;
      WY_TEST_CHECK(travel > 10.0f);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, center_x, press_y, 1),
                       WY_OK);
      const float fractions[] = {0.25f, 0.5f, 0.75f, 1.0f};
      double drag_previous = 0.0;
      for (float fraction : fractions) {
        const float y = track->layout.y + grab_y + travel * fraction;
        WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, center_x, y, 1),
                         WY_OK);
        WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
        const double offset = GetF64ForTest(ctx, scroll, WY_PROP_OFFSET);
        WY_TEST_CHECK(offset >= drag_previous - 0.01);
        WY_TEST_CHECK(std::fabs(offset - static_cast<double>(fraction) * max_offset) <= 1.0);
        drag_previous = offset;
      }
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, center_x,
                                                 track->layout.y + grab_y + travel, 1),
                       WY_OK);
    }
  }

  wy_context_destroy(ctx);
}

void TestCoreProgressBarAxisGeometry() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style h_style = {};
  wy_style_init(&h_style, sizeof(h_style));
  SetStyleBox(&h_style, 20.0f, 20.0f, 120.0f, 20.0f);
  wy_component_desc h_desc = wy_component_desc_zero();
  h_desc.type_id = WY_TYPE_PROGRESS_BAR;
  h_desc.parent = root;
  h_desc.style = &h_style;
  wy_component hbar = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &h_desc, &hbar), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, hbar, WY_PROP_PROGRESS, 0.25), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wenyi::Node* h_host = wenyi::FindNode(ctx, hbar);
  wenyi::ComponentData* h_data = wenyi::DataFor(ctx, hbar);
  const wenyi::Node* h_fill = h_data != nullptr ? wenyi::FindNode(ctx, h_data->fill_node) : nullptr;
  WY_TEST_CHECK(h_host != nullptr && h_data != nullptr && h_fill != nullptr);
  if (h_host != nullptr && h_data != nullptr && h_fill != nullptr) {
    WY_TEST_CHECK_EQ(h_fill->style.width.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(h_fill->style.width.value - 25.0f) < 0.01f);
    WY_TEST_CHECK_EQ(h_fill->style.height.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(h_fill->style.height.value - 100.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(h_fill->layout.w - 30.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs(h_fill->layout.h - 20.0f) < 0.5f);
  }

  wy_style v_style = {};
  wy_style_init(&v_style, sizeof(v_style));
  SetStyleBox(&v_style, 180.0f, 20.0f, 20.0f, 120.0f);
  wy_component_desc v_desc = wy_component_desc_zero();
  v_desc.type_id = WY_TYPE_PROGRESS_BAR;
  v_desc.parent = root;
  v_desc.style = &v_style;
  wy_component vbar = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &v_desc, &vbar), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, vbar, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, vbar, WY_PROP_PROGRESS, 0.25), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wenyi::Node* v_host = wenyi::FindNode(ctx, vbar);
  wenyi::ComponentData* v_data = wenyi::DataFor(ctx, vbar);
  const wenyi::Node* v_fill = v_data != nullptr ? wenyi::FindNode(ctx, v_data->fill_node) : nullptr;
  WY_TEST_CHECK(v_host != nullptr && v_data != nullptr && v_fill != nullptr);
  if (v_host != nullptr && v_data != nullptr && v_fill != nullptr) {
    WY_TEST_CHECK_EQ(v_fill->style.width.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(v_fill->style.width.value - 100.0f) < 0.01f);
    WY_TEST_CHECK_EQ(v_fill->style.height.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(v_fill->style.height.value - 25.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(v_fill->layout.w - 20.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs(v_fill->layout.h - 30.0f) < 0.5f);
  }

  auto tick = [&](wy_component component, double milliseconds) {
    wy_value argument = wy_value_f64(milliseconds);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, component, WY_ACTION_TICK, &argument, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  };

  // Horizontal indeterminate: 30% wide segment travels across 70% of the track.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, hbar, WY_PROP_INDETERMINATE, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  auto refresh_fill = [&](wy_component component) {
    wenyi::ComponentData* data = wenyi::DataFor(ctx, component);
    return data != nullptr ? wenyi::FindNode(ctx, data->fill_node) : nullptr;
  };
  h_fill = refresh_fill(hbar);
  WY_TEST_CHECK(h_fill != nullptr);
  if (h_fill != nullptr && h_host != nullptr) {
    WY_TEST_CHECK_EQ(h_fill->style.position, WY_POSITION_ABSOLUTE);
    WY_TEST_CHECK_EQ(h_fill->style.width.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(h_fill->style.width.value - 30.0f) < 0.01f);
    WY_TEST_CHECK_EQ(h_fill->style.height.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(h_fill->style.height.value - 100.0f) < 0.01f);
    WY_TEST_CHECK_EQ(h_fill->style.left.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(h_fill->style.left.value - 0.0f) < 0.01f);
    WY_TEST_CHECK_EQ(h_fill->style.top.kind, WY_LENGTH_PX);
    WY_TEST_CHECK(std::fabs(h_fill->style.top.value - 0.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(h_fill->layout.w - 36.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs(h_fill->layout.h - 20.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs((h_fill->layout.x - h_host->layout.x) - 0.0f) < 0.5f);
  }
  tick(hbar, 600.0);
  h_fill = refresh_fill(hbar);
  WY_TEST_CHECK(h_fill != nullptr);
  if (h_fill != nullptr && h_host != nullptr) {
    WY_TEST_CHECK(std::fabs(h_fill->style.left.value - 35.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(h_fill->style.top.value - 0.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs((h_fill->layout.x - h_host->layout.x) - 42.0f) < 0.5f);
  }
  tick(hbar, 600.0);
  h_fill = refresh_fill(hbar);
  WY_TEST_CHECK(h_fill != nullptr);
  if (h_fill != nullptr && h_host != nullptr) {
    WY_TEST_CHECK(std::fabs(h_fill->style.left.value - 0.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs((h_fill->layout.x - h_host->layout.x) - 0.0f) < 0.5f);
  }
  tick(hbar, 300.0);
  h_fill = refresh_fill(hbar);
  WY_TEST_CHECK(h_fill != nullptr);
  if (h_fill != nullptr && h_host != nullptr) {
    WY_TEST_CHECK(std::fabs(h_fill->style.left.value - 17.5f) < 0.01f);
    WY_TEST_CHECK(std::fabs((h_fill->layout.x - h_host->layout.x) - 21.0f) < 0.5f);
  }

  // Vertical indeterminate uses the vertical axis and toggling WY_PROP_VERTICAL
  // while indeterminate keeps advancing the phase on the new axis.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, vbar, WY_PROP_INDETERMINATE, 1), WY_OK);
  tick(vbar, 300.0);
  v_fill = refresh_fill(vbar);
  WY_TEST_CHECK(v_fill != nullptr);
  if (v_fill != nullptr && v_host != nullptr) {
    WY_TEST_CHECK_EQ(v_fill->style.position, WY_POSITION_ABSOLUTE);
    WY_TEST_CHECK_EQ(v_fill->style.width.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(v_fill->style.width.value - 100.0f) < 0.01f);
    WY_TEST_CHECK_EQ(v_fill->style.height.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(v_fill->style.height.value - 30.0f) < 0.01f);
    WY_TEST_CHECK_EQ(v_fill->style.left.kind, WY_LENGTH_PX);
    WY_TEST_CHECK(std::fabs(v_fill->style.left.value - 0.0f) < 0.01f);
    WY_TEST_CHECK_EQ(v_fill->style.top.kind, WY_LENGTH_PERCENT);
    WY_TEST_CHECK(std::fabs(v_fill->style.top.value - 17.5f) < 0.01f);
    WY_TEST_CHECK(std::fabs(v_fill->layout.w - 20.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs(v_fill->layout.h - 36.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs((v_fill->layout.x - v_host->layout.x) - 0.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs((v_fill->layout.y - v_host->layout.y) - 21.0f) < 0.5f);
  }
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, vbar, WY_PROP_VERTICAL, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  v_fill = refresh_fill(vbar);
  WY_TEST_CHECK(v_fill != nullptr);
  if (v_fill != nullptr && v_host != nullptr) {
    WY_TEST_CHECK(std::fabs(v_fill->style.width.value - 30.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(v_fill->style.height.value - 100.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(v_fill->style.left.value - 17.5f) < 0.01f);
    WY_TEST_CHECK(std::fabs(v_fill->layout.w - 6.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs(v_fill->layout.h - 120.0f) < 0.5f);
    WY_TEST_CHECK(std::fabs((v_fill->layout.x - v_host->layout.x) - 3.5f) < 0.5f);
    WY_TEST_CHECK(std::fabs((v_fill->layout.y - v_host->layout.y) - 0.0f) < 0.5f);
  }
  tick(vbar, 600.0);
  v_fill = refresh_fill(vbar);
  WY_TEST_CHECK(v_fill != nullptr);
  if (v_fill != nullptr && v_host != nullptr) {
    WY_TEST_CHECK(std::fabs(v_fill->style.left.value - 52.5f) < 0.01f);
    WY_TEST_CHECK(std::fabs((v_fill->layout.x - v_host->layout.x) - 10.5f) < 0.5f);
  }
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, vbar, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  v_fill = refresh_fill(vbar);
  WY_TEST_CHECK(v_fill != nullptr);
  if (v_fill != nullptr && v_host != nullptr) {
    WY_TEST_CHECK(std::fabs(v_fill->style.top.value - 52.5f) < 0.01f);
    WY_TEST_CHECK(std::fabs((v_fill->layout.y - v_host->layout.y) - 63.0f) < 0.5f);
  }
  tick(vbar, 600.0);
  v_fill = refresh_fill(vbar);
  WY_TEST_CHECK(v_fill != nullptr);
  if (v_fill != nullptr && v_host != nullptr) {
    WY_TEST_CHECK(std::fabs(v_fill->style.top.value - 17.5f) < 0.01f);
    WY_TEST_CHECK(std::fabs((v_fill->layout.y - v_host->layout.y) - 21.0f) < 0.5f);
  }

  wy_context_destroy(ctx);
}

void TestCorePaintOnlyProgressLayout() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style progress_style = {};
  wy_style_init(&progress_style, sizeof(progress_style));
  SetStyleBox(&progress_style, 20.0f, 20.0f, 120.0f, 20.0f);
  wy_component_desc progress_desc = wy_component_desc_zero();
  progress_desc.type_id = WY_TYPE_PROGRESS_BAR;
  progress_desc.parent = root;
  progress_desc.style = &progress_style;
  wy_component progress = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &progress_desc, &progress), WY_OK);

  wy_style range_style = {};
  wy_style_init(&range_style, sizeof(range_style));
  SetStyleBox(&range_style, 20.0f, 80.0f, 160.0f, 20.0f);
  wy_component_desc range_desc = wy_component_desc_zero();
  range_desc.type_id = WY_TYPE_RANGE;
  range_desc.parent = root;
  range_desc.style = &range_style;
  wy_component range = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &range_desc, &range), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.25), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  wenyi::ComponentData* progress_data = wenyi::DataFor(ctx, progress);
  wenyi::ComponentData* range_data = wenyi::DataFor(ctx, range);
  WY_TEST_CHECK(progress_data != nullptr && range_data != nullptr);
  if (progress_data == nullptr || range_data == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  const wenyi::Node* progress_host = wenyi::FindNode(ctx, progress);
  wenyi::Node* progress_fill = wenyi::FindNode(ctx, progress_data->fill_node);
  wenyi::Node* range_track = wenyi::FindNode(ctx, range_data->track_node);
  wenyi::Node* range_fill = wenyi::FindNode(ctx, range_data->fill_node);
  wenyi::Node* range_thumb = wenyi::FindNode(ctx, range_data->thumb_node);
  WY_TEST_CHECK(progress_host != nullptr && progress_fill != nullptr && range_track != nullptr &&
                range_fill != nullptr && range_thumb != nullptr);
  if (progress_host == nullptr || progress_fill == nullptr || range_track == nullptr ||
      range_fill == nullptr || range_thumb == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  const uint64_t layout_passes = ctx->layout_passes;
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, progress, WY_PROP_PROGRESS, 0.5), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->layout_passes, layout_passes);
  WY_TEST_CHECK(std::fabs(progress_fill->layout.w - 60.0f) < 0.5f);
  WY_TEST_CHECK(std::fabs(progress_fill->layout.h - 20.0f) < 0.5f);
  WY_TEST_CHECK(std::fabs(progress_fill->layout.x - progress_host->layout.x) < 0.5f);

  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, range, WY_PROP_VALUE, 0.75), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->layout_passes, layout_passes);
  WY_TEST_CHECK(std::fabs(range_fill->layout.w - range_track->layout.w * 0.75f) < 0.5f);
  WY_TEST_CHECK(std::fabs((range_thumb->layout.x - range_track->layout.x) -
                          range_track->layout.w * 0.75f) < 0.5f);
  WY_TEST_CHECK(std::fabs((range_thumb->layout.y - range_track->layout.y) -
                          range_track->layout.h * 0.5f) < 0.5f);
  wy_context_destroy(ctx);
}

void TestCoreCleanForceCommitReuse() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  SetStyleBox(&box_style, 10.0f, 10.0f, 60.0f, 30.0f);
  box_style.background = wy_color{200, 40, 40, 255};
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &box_style);
  WY_TEST_CHECK(box != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(ctx->frame != nullptr);
  const wenyi::FrameSnapshot* retained = ctx->frame.get();
  const size_t retained_commands = retained->commands.size();
  const uint64_t first_frame = ctx->frame_index;
  WY_TEST_CHECK_EQ(retained->frame_id, first_frame);
  ctx->stats.draw_calls = 7;
  ctx->stats.instances = 3;
  ctx->stats.triangles = 5;
  ctx->stats.tile_count = 4;
  ctx->stats.tile_rasterized = 2;
  ctx->stats.tile_cache_hits = 3;
  ctx->stats.tile_cache_misses = 1;
  ctx->stats.tile_draw_calls = 9;
  ctx->stats.gpu_draw_calls = 6;
  ctx->stats.glyph_atlas_draws = 2;
  ctx->stats.glyph_atlas_glyphs = 8;
  ctx->stats.glyph_path_draws = 1;
  ctx->stats.layer_cache_hits = 2;
  ctx->stats.layer_cache_misses = 1;
  ctx->stats.layer_cache_entries = 4;
  ctx->stats.layer_cache_bytes = 128;
  ctx->stats.dirty_rects = 3;
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == first_frame + 1);
  WY_TEST_CHECK(ctx->frame.get() == retained);
  WY_TEST_CHECK_EQ(retained->frame_id, first_frame + 1);
  WY_TEST_CHECK_EQ(retained->commands.size(), retained_commands);
  wy_frame_stats stats = {};
  stats.struct_size = sizeof(stats);
  WY_TEST_CHECK_EQ(wy_context_get_frame_stats(ctx, &stats), WY_OK);
  WY_TEST_CHECK_EQ(stats.frame_index, first_frame + 1);
  WY_TEST_CHECK_EQ(stats.layout_us, 0u);
  WY_TEST_CHECK_EQ(stats.paint_us, 0u);
  WY_TEST_CHECK_EQ(stats.dirty_rects, 0u);
  WY_TEST_CHECK_EQ(stats.draw_calls, 7u);
  WY_TEST_CHECK_EQ(stats.instances, 3u);
  WY_TEST_CHECK_EQ(stats.triangles, 5u);
  WY_TEST_CHECK_EQ(stats.tile_count, 4u);
  WY_TEST_CHECK_EQ(stats.tile_rasterized, 2u);
  WY_TEST_CHECK_EQ(stats.tile_cache_hits, 3u);
  WY_TEST_CHECK_EQ(stats.tile_cache_misses, 1u);
  WY_TEST_CHECK_EQ(stats.tile_draw_calls, 9u);
  WY_TEST_CHECK_EQ(stats.gpu_draw_calls, 6u);
  WY_TEST_CHECK_EQ(stats.glyph_atlas_draws, 2u);
  WY_TEST_CHECK_EQ(stats.glyph_atlas_glyphs, 8u);
  WY_TEST_CHECK_EQ(stats.glyph_path_draws, 1u);
  WY_TEST_CHECK_EQ(stats.layer_cache_hits, 2u);
  WY_TEST_CHECK_EQ(stats.layer_cache_misses, 1u);
  WY_TEST_CHECK_EQ(stats.layer_cache_entries, 4u);
  WY_TEST_CHECK_EQ(stats.layer_cache_bytes, 128u);

  box_style.background = wy_color{40, 200, 40, 255};
  WY_TEST_CHECK_EQ(wy_node_set_style(ctx, box, &box_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == first_frame + 2);
  WY_TEST_CHECK(ctx->frame != nullptr && ctx->frame.get() != retained);
  WY_TEST_CHECK(ctx->frame->frame_id == first_frame + 2);
  wy_context_destroy(ctx);
}

void TestCorePurePixelResizeRebuildsSnapshot() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 100;
  config.height = 100;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 100, 100, 151, 150, 1.5f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(ctx->frame != nullptr);
  const wenyi::FrameSnapshot* first = ctx->frame.get();
  const uint64_t first_frame = ctx->frame_index;
  const uint64_t epoch = ctx->scale_epoch;
  const float offset_x = ctx->content_offset_x;
  WY_TEST_CHECK_EQ(ctx->frame->width, 151u);
  WY_TEST_CHECK_EQ(ctx->frame->height, 150u);
  WY_TEST_CHECK_EQ(offset_x, 1.0f);

  // 151 -> 152 keeps the same rounded letterbox offset and scale epoch while
  // changing the physical snapshot width; it must still rebuild the snapshot.
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 100, 100, 152, 150, 1.5f), WY_OK);
  WY_TEST_CHECK(ctx->dirty);
  WY_TEST_CHECK(ctx->frame_requested);
  WY_TEST_CHECK_EQ(ctx->scale_epoch, epoch);
  WY_TEST_CHECK_EQ(ctx->content_offset_x, offset_x);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == first_frame + 1);
  WY_TEST_CHECK(ctx->frame != nullptr && ctx->frame.get() != first);
  WY_TEST_CHECK_EQ(ctx->frame->width, 152u);
  WY_TEST_CHECK_EQ(ctx->frame->height, 150u);
  WY_TEST_CHECK_EQ(ctx->frame->content_offset_x, 1.0f);
  WY_TEST_CHECK_EQ(ctx->frame->scale_epoch, epoch);

  const wenyi::FrameSnapshot* second = ctx->frame.get();
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) == first_frame + 2);
  WY_TEST_CHECK(ctx->frame.get() == second);
  WY_TEST_CHECK_EQ(ctx->frame->width, 152u);
  wy_frame_stats stats = {};
  stats.struct_size = sizeof(stats);
  WY_TEST_CHECK_EQ(wy_context_get_frame_stats(ctx, &stats), WY_OK);
  WY_TEST_CHECK_EQ(stats.paint_us, 0u);
  WY_TEST_CHECK_EQ(stats.layout_us, 0u);
  wy_context_destroy(ctx);
}

void TestCoreDirtyFallbackAndDamageCoalescing() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  SetStyleBox(&style, 10.0f, 10.0f, 40.0f, 20.0f);
  style.background = wy_color{80, 120, 200, 255};
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &style);
  WY_TEST_CHECK(box != 0);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wenyi::Node* node = wenyi::FindNode(ctx, box);
  WY_TEST_CHECK(node != nullptr);
  if (node != nullptr) {
    wenyi::MarkPaintDirty(ctx, box);
    // Simulate exhausted tracking memory: the fallback scan must still clear
    // every dirty node flag after commit.
    ctx->dirty_nodes.clear();
    ctx->dirty_tracking_fallback = true;
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    WY_TEST_CHECK(!ctx->dirty_tracking_fallback);
    WY_TEST_CHECK(ctx->dirty_nodes.empty());
    WY_TEST_CHECK(!node->dirty);
  }
  wy_context_destroy(ctx);

  auto make_frame = [](wy_color first_color, wy_color second_color) {
    wenyi::FrameSnapshot frame;
    frame.width = 100;
    frame.height = 80;
    frame.clear_color = wy_color{0, 0, 0, 255};
    const wy_rect rects[4] = {
        wy_rect{10.0f, 10.0f, 20.0f, 20.0f},
        wy_rect{20.0f, 20.0f, 20.0f, 20.0f},
        wy_rect{60.0f, 5.0f, 10.0f, 10.0f},
        wy_rect{95.0f, 70.0f, 10.0f, 10.0f},
    };
    for (int index = 0; index < 4; ++index) {
      wenyi::PaintCommand command(wenyi::PaintCommandKind::kRect);
      command.rect.rect = rects[index];
      command.rect.color = index == 0   ? first_color
                           : index == 1 ? second_color
                           : index == 2 ? wy_color{40, 40, 40, 255}
                                        : first_color;
      frame.commands.push_back(std::move(command));
    }
    return frame;
  };
  const wenyi::FrameSnapshot previous =
      make_frame(wy_color{255, 0, 0, 255}, wy_color{0, 0, 255, 255});
  const wenyi::FrameSnapshot current =
      make_frame(wy_color{0, 255, 0, 255}, wy_color{255, 255, 0, 255});
  const wenyi::FrameDamage damage =
      wenyi::ComputeFrameDamage(wenyi::AnalyzeFrame(previous), wenyi::AnalyzeFrame(current), true,
                                100, 80, previous.clear_color, current, 2);
  WY_TEST_CHECK(damage.has_damage);
  WY_TEST_CHECK(!damage.full);
  WY_TEST_CHECK_EQ(damage.rects.size(), 2u);
  if (damage.rects.size() == 2) {
    WY_TEST_CHECK(std::fabs(damage.rects[0].x - 8.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(damage.rects[0].y - 8.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(damage.rects[0].w - 34.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(damage.rects[0].h - 34.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(damage.rects[1].x - 93.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(damage.rects[1].y - 68.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(damage.rects[1].w - 7.0f) < 0.01f);
    WY_TEST_CHECK(std::fabs(damage.rects[1].h - 12.0f) < 0.01f);
  }
}

struct ScrollEventProbe {
  uint32_t event_id = 0;
  double payload = 0.0;
  int count = 0;
};

int32_t WY_CALL ScrollEventProbeCallback(void* user, const wy_component_event* event) {
  ScrollEventProbe* probe = static_cast<ScrollEventProbe*>(user);
  if (probe != nullptr && event != nullptr) {
    probe->event_id = event->event_id;
    if (event->payload.kind == WY_VALUE_F64) {
      probe->payload = event->payload.f64;
    }
    ++probe->count;
  }
  return WY_EVENT_CONTINUE;
}

wy_status WY_CALL CopyScrollMetricsThunk(void* user, const wy_query_item* item) {
  if (user == nullptr || item == nullptr || item->data == nullptr ||
      item->data_size < sizeof(wy_scroll_metrics)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  *static_cast<wy_scroll_metrics*>(user) = *static_cast<const wy_scroll_metrics*>(item->data);
  return WY_QUERY_STOP;
}

wy_scroll_metrics QueryScrollMetricsForTest(wy_context* ctx, wy_component component) {
  wy_scroll_metrics metrics = {};
  metrics.struct_size = WY_SCROLL_METRICS_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_query(ctx, component, WY_QUERY_SCROLL_METRICS, nullptr, 0,
                                      CopyScrollMetricsThunk, &metrics),
                   WY_OK);
  return metrics;
}

void TestCoreUnifiedScrollbarDefaults() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  auto check_internal_bar = [&](wy_component component, bool horizontal, float thickness) {
    wenyi::ComponentData* data = wenyi::DataFor(ctx, component);
    WY_TEST_CHECK(data != nullptr);
    if (data == nullptr) {
      return;
    }
    const wenyi::Node* track = wenyi::FindNode(ctx, data->scrollbar_track_node);
    const wenyi::Node* thumb = wenyi::FindNode(ctx, data->scrollbar_thumb_node);
    WY_TEST_CHECK(track != nullptr && thumb != nullptr);
    if (track == nullptr || thumb == nullptr) {
      return;
    }
    WY_TEST_CHECK(track->visible && thumb->visible);
    WY_TEST_CHECK(track->style.background.a == 0);
    WY_TEST_CHECK(thumb->style.background.r == 0x9E);
    WY_TEST_CHECK(thumb->style.background.g == 0x9E);
    WY_TEST_CHECK(thumb->style.background.b == 0x9E);
    WY_TEST_CHECK(thumb->style.background.a == 0xFF);
    const float radius = thickness * 0.5f;
    for (int corner = 0; corner < 4; ++corner) {
      WY_TEST_CHECK(std::fabs(track->style.border_radius[corner] - radius) < 0.01f);
      WY_TEST_CHECK(std::fabs(thumb->style.border_radius[corner] - radius) < 0.01f);
    }
    if (horizontal) {
      WY_TEST_CHECK(std::fabs(track->layout.h - thickness) < 0.01f);
      WY_TEST_CHECK(std::fabs(thumb->layout.h - thickness) < 0.01f);
      WY_TEST_CHECK_EQ(track->style.height.kind, WY_LENGTH_PX);
      WY_TEST_CHECK(std::fabs(track->style.height.value - thickness) < 0.01f);
      WY_TEST_CHECK_EQ(thumb->style.height.kind, WY_LENGTH_PX);
      WY_TEST_CHECK(std::fabs(thumb->style.height.value - thickness) < 0.01f);
    } else {
      WY_TEST_CHECK(std::fabs(track->layout.w - thickness) < 0.01f);
      WY_TEST_CHECK(std::fabs(thumb->layout.w - thickness) < 0.01f);
      WY_TEST_CHECK_EQ(track->style.width.kind, WY_LENGTH_PX);
      WY_TEST_CHECK(std::fabs(track->style.width.value - thickness) < 0.01f);
      WY_TEST_CHECK_EQ(thumb->style.width.kind, WY_LENGTH_PX);
      WY_TEST_CHECK(std::fabs(thumb->style.width.value - thickness) < 0.01f);
    }
  };

  // Multiline TextArea with overflowing text.
  wy_style text_area_style = {};
  wy_style_init(&text_area_style, sizeof(text_area_style));
  SetStyleBox(&text_area_style, 20.0f, 20.0f, 180.0f, 100.0f);
  wy_text_style text_area_text = {};
  wy_text_style_init(&text_area_text);
  text_area_text.size = 14.0f;
  text_area_text.line_height = 16.0f;
  text_area_text.wrap = 1;
  wy_component_desc text_area_desc = wy_component_desc_zero();
  text_area_desc.type_id = WY_TYPE_TEXT_AREA;
  text_area_desc.parent = root;
  text_area_desc.style = &text_area_style;
  text_area_desc.text_style = &text_area_text;
  wy_component text_area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &text_area_desc, &text_area), WY_OK);
  std::string area_text;
  for (int line = 0; line < 24; ++line) {
    if (!area_text.empty()) {
      area_text.push_back('\n');
    }
    area_text += "Line " + std::to_string(line);
  }
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, text_area, WY_PROP_TEXT, area_text.data(),
                                        static_cast<uint32_t>(area_text.size())),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  check_internal_bar(text_area, false, 4.0f);

  // List with overflowing rows.
  wy_style list_style = {};
  wy_style_init(&list_style, sizeof(list_style));
  SetStyleBox(&list_style, 220.0f, 20.0f, 180.0f, 100.0f);
  wy_component_desc list_desc = wy_component_desc_zero();
  list_desc.type_id = WY_TYPE_LIST;
  list_desc.parent = root;
  list_desc.style = &list_style;
  wy_component list = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &list_desc, &list), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, list, WY_PROP_ITEM_HEIGHT, 24.0), WY_OK);
  for (int item = 0; item < 20; ++item) {
    const std::string label = "Row " + std::to_string(item);
    wy_value argument = wy_value_str(label.data(), static_cast<uint32_t>(label.size()));
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, list, WY_ACTION_APPEND_ITEM, &argument, 1, nullptr),
                     WY_OK);
  }
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  check_internal_bar(list, false, 4.0f);

  // Vertical ScrollArea.
  wy_style vertical_style = {};
  wy_style_init(&vertical_style, sizeof(vertical_style));
  SetStyleBox(&vertical_style, 420.0f, 20.0f, 180.0f, 100.0f);
  wy_component_desc vertical_desc = wy_component_desc_zero();
  vertical_desc.type_id = WY_TYPE_SCROLL_AREA;
  vertical_desc.parent = root;
  vertical_desc.style = &vertical_style;
  wy_component vertical_area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &vertical_desc, &vertical_area), WY_OK);
  wy_style tall_style = {};
  wy_style_init(&tall_style, sizeof(tall_style));
  SetStyleBox(&tall_style, 0.0f, 0.0f, 100.0f, 500.0f);
  wy_component_desc tall_desc = wy_component_desc_zero();
  tall_desc.type_id = WY_TYPE_CONTAINER;
  tall_desc.parent = vertical_area;
  tall_desc.style = &tall_style;
  wy_component tall_content = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &tall_desc, &tall_content), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  check_internal_bar(vertical_area, false, 4.0f);
  {
    wenyi::ComponentData* data = wenyi::DataFor(ctx, vertical_area);
    const wenyi::Node* track =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_track_node) : nullptr;
    WY_TEST_CHECK(data != nullptr && track != nullptr);
    if (data != nullptr && track != nullptr) {
      // The transparent track stays hit-testable.
      const float tx = track->layout.x + track->layout.w * 0.5f;
      const float ty = track->layout.y + track->layout.h - 2.0f;
      WY_TEST_CHECK(wenyi::HitTestSceneNode(ctx, root, tx, ty) == data->scrollbar_track_node);
    }
  }

  // Horizontal ScrollArea.
  wy_style horizontal_style = {};
  wy_style_init(&horizontal_style, sizeof(horizontal_style));
  SetStyleBox(&horizontal_style, 20.0f, 150.0f, 180.0f, 100.0f);
  wy_component_desc horizontal_desc = wy_component_desc_zero();
  horizontal_desc.type_id = WY_TYPE_SCROLL_AREA;
  horizontal_desc.parent = root;
  horizontal_desc.style = &horizontal_style;
  wy_component horizontal_area = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &horizontal_desc, &horizontal_area), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, horizontal_area, WY_PROP_VERTICAL, 0), WY_OK);
  wy_style wide_style = {};
  wy_style_init(&wide_style, sizeof(wide_style));
  SetStyleBox(&wide_style, 0.0f, 0.0f, 1000.0f, 100.0f);
  wy_component_desc wide_desc = wy_component_desc_zero();
  wide_desc.type_id = WY_TYPE_CONTAINER;
  wide_desc.parent = horizontal_area;
  wide_desc.style = &wide_style;
  wy_component wide_content = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &wide_desc, &wide_content), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  check_internal_bar(horizontal_area, true, 4.0f);

  // Explicit WY_PROP_THICKNESS overrides preserve the unified styling.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, vertical_area, WY_PROP_THICKNESS, 12.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, horizontal_area, WY_PROP_THICKNESS, 12.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, vertical_area, WY_PROP_THICKNESS) - 12.0) < 0.01);
  check_internal_bar(vertical_area, false, 12.0f);
  check_internal_bar(horizontal_area, true, 12.0f);

  // Standalone Scrollbar follows the same defaults and keeps its proportional
  // value mapping.
  wy_component_desc bar_desc = wy_component_desc_zero();
  bar_desc.type_id = WY_TYPE_SCROLLBAR;
  bar_desc.parent = root;
  wy_component vertical_bar = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &bar_desc, &vertical_bar), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, vertical_bar, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, vertical_bar, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, vertical_bar, WY_PROP_MAX, 100.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, vertical_bar, WY_PROP_VALUE, 50.0), WY_OK);
  wy_component horizontal_bar = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &bar_desc, &horizontal_bar), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, horizontal_bar, WY_PROP_MIN, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, horizontal_bar, WY_PROP_MAX, 100.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, horizontal_bar, WY_PROP_VALUE, 50.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  auto check_standalone_bar = [&](wy_component component, bool vertical) {
    const wenyi::Node* host = wenyi::FindNode(ctx, component);
    wenyi::ComponentData* data = wenyi::DataFor(ctx, component);
    const wenyi::Node* thumb =
        data != nullptr && data->thumb_node != 0 ? wenyi::FindNode(ctx, data->thumb_node) : nullptr;
    WY_TEST_CHECK(host != nullptr && data != nullptr && thumb != nullptr);
    if (host == nullptr || data == nullptr || thumb == nullptr) {
      return;
    }
    WY_TEST_CHECK(host->style.background.a == 0);
    for (int corner = 0; corner < 4; ++corner) {
      WY_TEST_CHECK(std::fabs(host->style.border_radius[corner] - 2.0f) < 0.01f);
      WY_TEST_CHECK(std::fabs(thumb->style.border_radius[corner] - 2.0f) < 0.01f);
    }
    WY_TEST_CHECK(thumb->style.background.r == 0x9E);
    WY_TEST_CHECK(thumb->style.background.g == 0x9E);
    WY_TEST_CHECK(thumb->style.background.b == 0x9E);
    WY_TEST_CHECK(thumb->style.background.a == 0xFF);
    if (vertical) {
      WY_TEST_CHECK_EQ(host->style.width.kind, WY_LENGTH_PX);
      WY_TEST_CHECK(std::fabs(host->style.width.value - 4.0f) < 0.01f);
      WY_TEST_CHECK_EQ(host->style.height.kind, WY_LENGTH_PERCENT);
      WY_TEST_CHECK(std::fabs(host->style.height.value - 100.0f) < 0.01f);
      WY_TEST_CHECK_EQ(thumb->style.width.kind, WY_LENGTH_PERCENT);
      WY_TEST_CHECK(std::fabs(thumb->style.width.value - 100.0f) < 0.01f);
      WY_TEST_CHECK_EQ(thumb->style.height.kind, WY_LENGTH_PERCENT);
      WY_TEST_CHECK(std::fabs(thumb->style.height.value - 20.0f) < 0.01f);
      WY_TEST_CHECK_EQ(thumb->style.top.kind, WY_LENGTH_PERCENT);
      WY_TEST_CHECK(std::fabs(thumb->style.top.value - 40.0f) < 0.01f);
    } else {
      WY_TEST_CHECK_EQ(host->style.width.kind, WY_LENGTH_PERCENT);
      WY_TEST_CHECK(std::fabs(host->style.width.value - 100.0f) < 0.01f);
      WY_TEST_CHECK_EQ(host->style.height.kind, WY_LENGTH_PX);
      WY_TEST_CHECK(std::fabs(host->style.height.value - 4.0f) < 0.01f);
      WY_TEST_CHECK_EQ(thumb->style.width.kind, WY_LENGTH_PERCENT);
      WY_TEST_CHECK(std::fabs(thumb->style.width.value - 20.0f) < 0.01f);
      WY_TEST_CHECK_EQ(thumb->style.height.kind, WY_LENGTH_PERCENT);
      WY_TEST_CHECK(std::fabs(thumb->style.height.value - 100.0f) < 0.01f);
      WY_TEST_CHECK_EQ(thumb->style.left.kind, WY_LENGTH_PERCENT);
      WY_TEST_CHECK(std::fabs(thumb->style.left.value - 40.0f) < 0.01f);
    }
  };
  check_standalone_bar(vertical_bar, true);
  check_standalone_bar(horizontal_bar, false);

  // Explicit thickness and background style overrides stay authoritative.
  wy_style explicit_bar_style = {};
  wy_style_init(&explicit_bar_style, sizeof(explicit_bar_style));
  SetStyleBox(&explicit_bar_style, 560.0f, 20.0f, 60.0f, 80.0f);
  explicit_bar_style.background = wy_color{12, 34, 56, 255};
  wy_component_desc explicit_bar_desc = bar_desc;
  explicit_bar_desc.style = &explicit_bar_style;
  wy_component explicit_bar = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &explicit_bar_desc, &explicit_bar), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, explicit_bar, WY_PROP_VERTICAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, explicit_bar, WY_PROP_THICKNESS, 12.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  {
    const wenyi::Node* host = wenyi::FindNode(ctx, explicit_bar);
    wenyi::ComponentData* data = wenyi::DataFor(ctx, explicit_bar);
    const wenyi::Node* thumb =
        data != nullptr && data->thumb_node != 0 ? wenyi::FindNode(ctx, data->thumb_node) : nullptr;
    WY_TEST_CHECK(host != nullptr && data != nullptr && thumb != nullptr);
    if (host != nullptr && data != nullptr && thumb != nullptr) {
      WY_TEST_CHECK(host->style.background.r == 12);
      WY_TEST_CHECK(host->style.background.g == 34);
      WY_TEST_CHECK(host->style.background.b == 56);
      WY_TEST_CHECK(host->style.background.a == 255);
      WY_TEST_CHECK(std::fabs(host->style.width.value - 12.0f) < 0.01f);
      for (int corner = 0; corner < 4; ++corner) {
        WY_TEST_CHECK(std::fabs(thumb->style.border_radius[corner] - 6.0f) < 0.01f);
      }
      WY_TEST_CHECK(thumb->style.background.r == 0x9E);
      WY_TEST_CHECK(thumb->style.background.a == 0xFF);
    }
  }

  // Standalone scrollbars keep their intrinsic thickness in a flex row even
  // when a sibling claims the full row width.
  {
    wy_style row_style = {};
    wy_style_init(&row_style, sizeof(row_style));
    SetStyleBox(&row_style, 20.0f, 380.0f, 300.0f, 80.0f);
    row_style.display = WY_DISPLAY_ROW;
    row_style.gap = 8.0f;
    wy_component_desc row_desc = wy_component_desc_zero();
    row_desc.type_id = WY_TYPE_ROW;
    row_desc.parent = root;
    row_desc.style = &row_style;
    wy_component row = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &row_desc, &row), WY_OK);

    wy_component_desc row_bar_desc = bar_desc;
    row_bar_desc.parent = row;
    wy_component row_bar = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &row_bar_desc, &row_bar), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, row_bar, WY_PROP_VERTICAL, 1), WY_OK);

    wy_style sibling_style = {};
    wy_style_init(&sibling_style, sizeof(sibling_style));
    sibling_style.width.kind = WY_LENGTH_PERCENT;
    sibling_style.width.value = 100.0f;
    sibling_style.height.kind = WY_LENGTH_PERCENT;
    sibling_style.height.value = 100.0f;
    sibling_style.flex_shrink = 0.0f;
    wy_component_desc sibling_desc = wy_component_desc_zero();
    sibling_desc.type_id = WY_TYPE_CONTAINER;
    sibling_desc.parent = row;
    sibling_desc.style = &sibling_style;
    wy_component sibling = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &sibling_desc, &sibling), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

    const wenyi::Node* host = wenyi::FindNode(ctx, row_bar);
    wenyi::ComponentData* data = wenyi::DataFor(ctx, row_bar);
    const wenyi::Node* thumb =
        data != nullptr && data->thumb_node != 0 ? wenyi::FindNode(ctx, data->thumb_node) : nullptr;
    WY_TEST_CHECK(host != nullptr && thumb != nullptr);
    if (host != nullptr && thumb != nullptr) {
      WY_TEST_CHECK(std::fabs(host->layout.w - 4.0f) < 0.01f);
      WY_TEST_CHECK(std::fabs(host->layout.h - 80.0f) < 0.01f);
      WY_TEST_CHECK(std::fabs(thumb->layout.w - 4.0f) < 0.01f);
    }
  }

  // Internal minimum thumb extent is 24px on both axes (clamped to the track)
  // while larger proportionally derived thumbs keep the viewport/content ratio.
  auto create_area_with_content = [&](float x, float y, float width, float height, bool vertical,
                                      float content_width, float content_height,
                                      wy_component* out_area) {
    wy_style area_style = {};
    wy_style_init(&area_style, sizeof(area_style));
    SetStyleBox(&area_style, x, y, width, height);
    wy_component_desc area_desc = wy_component_desc_zero();
    area_desc.type_id = WY_TYPE_SCROLL_AREA;
    area_desc.parent = root;
    area_desc.style = &area_style;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &area_desc, out_area), WY_OK);
    if (!vertical) {
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, *out_area, WY_PROP_VERTICAL, 0), WY_OK);
    }
    wy_style content_style = {};
    wy_style_init(&content_style, sizeof(content_style));
    SetStyleBox(&content_style, 0.0f, 0.0f, content_width, content_height);
    wy_component_desc content_desc = wy_component_desc_zero();
    content_desc.type_id = WY_TYPE_CONTAINER;
    content_desc.parent = *out_area;
    content_desc.style = &content_style;
    wy_component content = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &content_desc, &content), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  };

  wy_component min_vertical = 0;
  create_area_with_content(20.0f, 280.0f, 180.0f, 100.0f, true, 100.0f, 5000.0f, &min_vertical);
  {
    wenyi::ComponentData* data = wenyi::DataFor(ctx, min_vertical);
    const wenyi::Node* track =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_track_node) : nullptr;
    const wenyi::Node* thumb =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_thumb_node) : nullptr;
    WY_TEST_CHECK(track != nullptr && thumb != nullptr);
    if (track != nullptr && thumb != nullptr) {
      WY_TEST_CHECK(std::fabs(track->layout.h - (100.0f - 2.0f)) < 0.5f);
      WY_TEST_CHECK(std::fabs(thumb->layout.h - 24.0f) < 0.5f);
    }
  }
  wy_component min_horizontal = 0;
  create_area_with_content(220.0f, 280.0f, 180.0f, 100.0f, false, 5000.0f, 100.0f, &min_horizontal);
  {
    wenyi::ComponentData* data = wenyi::DataFor(ctx, min_horizontal);
    const wenyi::Node* track =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_track_node) : nullptr;
    const wenyi::Node* thumb =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_thumb_node) : nullptr;
    WY_TEST_CHECK(track != nullptr && thumb != nullptr);
    if (track != nullptr && thumb != nullptr) {
      WY_TEST_CHECK(std::fabs(track->layout.w - (180.0f - 2.0f)) < 0.5f);
      WY_TEST_CHECK(std::fabs(thumb->layout.w - 24.0f) < 0.5f);
    }
  }
  wy_component proportional_vertical = 0;
  create_area_with_content(420.0f, 280.0f, 180.0f, 100.0f, true, 100.0f, 200.0f,
                           &proportional_vertical);
  {
    wenyi::ComponentData* data = wenyi::DataFor(ctx, proportional_vertical);
    const wenyi::Node* track =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_track_node) : nullptr;
    const wenyi::Node* thumb =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_thumb_node) : nullptr;
    WY_TEST_CHECK(track != nullptr && thumb != nullptr);
    if (track != nullptr && thumb != nullptr) {
      WY_TEST_CHECK(std::fabs(thumb->layout.h - track->layout.h * 0.5f) < 0.5f);
    }
  }
  wy_component short_vertical = 0;
  create_area_with_content(420.0f, 150.0f, 180.0f, 20.0f, true, 100.0f, 1000.0f, &short_vertical);
  {
    wenyi::ComponentData* data = wenyi::DataFor(ctx, short_vertical);
    const wenyi::Node* track =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_track_node) : nullptr;
    const wenyi::Node* thumb =
        data != nullptr ? wenyi::FindNode(ctx, data->scrollbar_thumb_node) : nullptr;
    WY_TEST_CHECK(track != nullptr && thumb != nullptr);
    if (track != nullptr && thumb != nullptr) {
      WY_TEST_CHECK(std::fabs(track->layout.h - 18.0f) < 0.5f);
      WY_TEST_CHECK(std::fabs(thumb->layout.h - track->layout.h) < 0.5f);
    }
  }

  wy_context_destroy(ctx);
}

void TestCoreHorizontalScrollArea() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style scroll_style = {};
  wy_style_init(&scroll_style, sizeof(scroll_style));
  SetStyleBox(&scroll_style, 20.0f, 40.0f, 300.0f, 120.0f);
  wy_component_desc scroll_desc = wy_component_desc_zero();
  scroll_desc.type_id = WY_TYPE_SCROLL_AREA;
  scroll_desc.parent = root;
  scroll_desc.style = &scroll_style;
  wy_component scroll = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &scroll_desc, &scroll), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, scroll, WY_PROP_VERTICAL), 1);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scroll, WY_PROP_VERTICAL, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, scroll, WY_PROP_VERTICAL), 0);

  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  SetStyleBox(&content_style, 0.0f, 0.0f, 800.0f, 400.0f);
  wy_component_desc content_desc = wy_component_desc_zero();
  content_desc.type_id = WY_TYPE_CONTAINER;
  content_desc.parent = scroll;
  content_desc.style = &content_style;
  wy_component content = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &content_desc, &content), WY_OK);

  wy_style ensure_style = {};
  wy_style_init(&ensure_style, sizeof(ensure_style));
  SetStyleBox(&ensure_style, 320.0f, 10.0f, 80.0f, 40.0f);
  wy_component_desc ensure_desc = wy_component_desc_zero();
  ensure_desc.type_id = WY_TYPE_CONTAINER;
  ensure_desc.parent = scroll;
  ensure_desc.style = &ensure_style;
  wy_component ensure_target = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &ensure_desc, &ensure_target), WY_OK);

  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect host_rect = wy_node_get_layout(ctx, scroll);
  const wenyi::Node* host = wenyi::FindNode(ctx, scroll);
  const wenyi::Node* content_node = wenyi::FindNode(ctx, content);
  WY_TEST_CHECK(host != nullptr && content_node != nullptr);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_VIEWPORT_EXTENT) - 300.0) <= 0.5);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_CONTENT_EXTENT) - 800.0) <= 0.5);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET) - 500.0) <= 0.5);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET) - 0.0) <= 0.5);
  if (content_node != nullptr && host != nullptr) {
    WY_TEST_CHECK(std::fabs(content_node->layout.x - host->layout.x) <= 0.5f);
    WY_TEST_CHECK(std::fabs(content_node->layout.w - 800.0f) <= 0.5f);
  }
  {
    const wy_scroll_metrics metrics = QueryScrollMetricsForTest(ctx, scroll);
    WY_TEST_CHECK(std::fabs(metrics.viewport_extent - 300.0) <= 0.5);
    WY_TEST_CHECK(std::fabs(metrics.content_extent - 800.0) <= 0.5);
    WY_TEST_CHECK(std::fabs(metrics.max_offset - 500.0) <= 0.5);
    WY_TEST_CHECK(std::fabs(metrics.offset) <= 0.5);
  }

  // Clipping and hit testing stay inside the horizontal viewport.
  {
    const wy_node inside =
        wenyi::HitTestSceneNode(ctx, root, host_rect.x + 80.0f, host_rect.y + 80.0f);
    WY_TEST_CHECK(inside != 0 && (inside == scroll || wenyi::IsDescendant(ctx, scroll, inside)));
    const wy_node outside =
        wenyi::HitTestSceneNode(ctx, root, host_rect.x + 600.0f, host_rect.y + 80.0f);
    WY_TEST_CHECK(outside != scroll && !wenyi::IsDescendant(ctx, scroll, outside));
  }

  ScrollEventProbe probe;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, scroll, WY_EVENT_SCROLLED,
                                                ScrollEventProbeCallback, &probe, &subscription),
                   WY_OK);
  auto reset_probe = [&]() { probe = ScrollEventProbe{}; };

  // SCROLL_TO / SCROLL_BY / ENSURE_VISIBLE operate on horizontal metrics and
  // emit the active-axis offset in WY_EVENT_SCROLLED.
  reset_probe();
  {
    wy_value argument = wy_value_f64(100.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_TO, &argument, 1, nullptr),
                     WY_OK);
  }
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET) - 100.0) <= 0.5);
  WY_TEST_CHECK(probe.count >= 1 && probe.event_id == WY_EVENT_SCROLLED);
  WY_TEST_CHECK(std::fabs(probe.payload - 100.0) <= 0.5);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  content_node = wenyi::FindNode(ctx, content);
  WY_TEST_CHECK(content_node != nullptr && host != nullptr);
  if (content_node != nullptr && host != nullptr) {
    WY_TEST_CHECK(std::fabs((content_node->layout.x - host->layout.x) + 100.0f) <= 0.5f);
  }
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET) - 500.0) <= 0.5);
  reset_probe();
  {
    wy_value argument = wy_value_f64(-20.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_BY, &argument, 1, nullptr),
                     WY_OK);
  }
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET) - 80.0) <= 0.5);
  WY_TEST_CHECK(probe.count >= 1 && std::fabs(probe.payload - 80.0) <= 0.5);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  content_node = wenyi::FindNode(ctx, content);
  if (content_node != nullptr && host != nullptr) {
    WY_TEST_CHECK(std::fabs((content_node->layout.x - host->layout.x) + 80.0f) <= 0.5f);
  }

  {
    wy_value zero = wy_value_f64(0.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_TO, &zero, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    reset_probe();
    wy_value target = wy_value_handle(ensure_target);
    WY_TEST_CHECK_EQ(
        wy_component_invoke(ctx, scroll, WY_ACTION_ENSURE_VISIBLE, &target, 1, nullptr), WY_OK);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET) - 320.0) <= 0.5);
    WY_TEST_CHECK(probe.count >= 1 && std::fabs(probe.payload - 320.0) <= 0.5);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    const wenyi::Node* target_node = wenyi::FindNode(ctx, ensure_target);
    WY_TEST_CHECK(target_node != nullptr && host != nullptr);
    if (target_node != nullptr && host != nullptr) {
      WY_TEST_CHECK(std::fabs((target_node->layout.x - host->layout.x) - 0.0f) <= 0.5f);
    }
  }
  {
    wy_value zero = wy_value_f64(0.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_TO, &zero, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  }

  // Repeated wheel deltas with commits reach max monotonically without
  // shrinking the unscrolled content extent.
  auto wheel_axis = [&](float dx, float dy) {
    double previous = 0.0;
    for (int step = 0; step < 14; ++step) {
      WY_TEST_CHECK_EQ(
          wy_context_inject_wheel(ctx, host_rect.x + 50.0f, host_rect.y + 50.0f, dx, dy, 0), WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      const double offset = GetF64ForTest(ctx, scroll, WY_PROP_OFFSET);
      WY_TEST_CHECK(offset >= previous - 0.01);
      WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET) - 500.0) <= 0.5);
      WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_CONTENT_EXTENT) - 800.0) <= 0.5);
      previous = offset;
    }
    WY_TEST_CHECK(std::fabs(previous - 500.0) <= 0.5);
  };
  wheel_axis(40.0f, 0.0f);
  {
    wy_value zero = wy_value_f64(0.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_TO, &zero, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  }
  wheel_axis(0.0f, 40.0f);
  {
    wy_value zero = wy_value_f64(0.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_TO, &zero, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  }

  // Track click pages by x and thumb dragging follows 25/50/75/100% of the
  // horizontal travel monotonically to max_offset.
  wenyi::ComponentData* data = wenyi::DataFor(ctx, scroll);
  WY_TEST_CHECK(data != nullptr && data->scrollbar_track_node != 0 &&
                data->scrollbar_thumb_node != 0);
  if (data != nullptr && data->scrollbar_track_node != 0 && data->scrollbar_thumb_node != 0) {
    const wenyi::Node* track = wenyi::FindNode(ctx, data->scrollbar_track_node);
    const wenyi::Node* thumb = wenyi::FindNode(ctx, data->scrollbar_thumb_node);
    WY_TEST_CHECK(track != nullptr && thumb != nullptr && track->visible && thumb->visible);
    if (track != nullptr && thumb != nullptr) {
      const float track_center_y = track->layout.y + track->layout.h * 0.5f;
      const float track_right_x = track->layout.x + track->layout.w - 2.0f;
      WY_TEST_CHECK_EQ(
          wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, track_right_x, track_center_y, 1),
          WY_OK);
      WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET) - 270.0) <= 1.0);
      WY_TEST_CHECK_EQ(
          wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, track_right_x, track_center_y, 1),
          WY_OK);
    }
  }
  {
    wy_value zero = wy_value_f64(0.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_TO, &zero, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  }
  data = wenyi::DataFor(ctx, scroll);
  WY_TEST_CHECK(data != nullptr);
  if (data != nullptr) {
    const wenyi::Node* track = wenyi::FindNode(ctx, data->scrollbar_track_node);
    const wenyi::Node* thumb = wenyi::FindNode(ctx, data->scrollbar_thumb_node);
    WY_TEST_CHECK(track != nullptr && thumb != nullptr && track->visible && thumb->visible);
    if (track != nullptr && thumb != nullptr) {
      const float track_center_y = track->layout.y + track->layout.h * 0.5f;
      const float travel = track->layout.w - thumb->layout.w;
      const float grab = thumb->layout.w * 0.5f;
      const float press_x = thumb->layout.x + grab;
      WY_TEST_CHECK(travel > 10.0f);
      WY_TEST_CHECK_EQ(
          wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, press_x, track_center_y, 1), WY_OK);
      const float fractions[] = {0.25f, 0.5f, 0.75f, 1.0f};
      double drag_previous = 0.0;
      for (float fraction : fractions) {
        const float x = track->layout.x + grab + travel * fraction;
        WY_TEST_CHECK_EQ(
            wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, track_center_y, 1), WY_OK);
        WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
        const double offset = GetF64ForTest(ctx, scroll, WY_PROP_OFFSET);
        WY_TEST_CHECK(offset >= drag_previous - 0.01);
        WY_TEST_CHECK(std::fabs(offset - static_cast<double>(fraction) * 500.0) <= 1.0);
        drag_previous = offset;
      }
      WY_TEST_CHECK_EQ(
          wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, track->layout.x + grab + travel,
                                    track_center_y, 1),
          WY_OK);
    }
  }
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET) - 500.0) <= 0.5);

  // Switching orientation invalidates layout and removes the stale axis shift.
  {
    wy_value offset = wy_value_f64(100.0);
    WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scroll, WY_ACTION_SCROLL_TO, &offset, 1, nullptr),
                     WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    content_node = wenyi::FindNode(ctx, content);
    host = wenyi::FindNode(ctx, scroll);
    WY_TEST_CHECK(content_node != nullptr && host != nullptr);
    if (content_node != nullptr && host != nullptr) {
      WY_TEST_CHECK(std::fabs((content_node->layout.x - host->layout.x) + 100.0f) <= 0.5f);
    }
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scroll, WY_PROP_VERTICAL, 1), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    content_node = wenyi::FindNode(ctx, content);
    host = wenyi::FindNode(ctx, scroll);
    WY_TEST_CHECK(content_node != nullptr && host != nullptr);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_VIEWPORT_EXTENT) - 120.0) <= 0.5);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_CONTENT_EXTENT) - 400.0) <= 0.5);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET) - 280.0) <= 0.5);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET) - 100.0) <= 0.5);
    if (content_node != nullptr && host != nullptr) {
      WY_TEST_CHECK(std::fabs(content_node->layout.x - host->layout.x) <= 0.5f);
      WY_TEST_CHECK(std::fabs((content_node->layout.y - host->layout.y) + 100.0f) <= 0.5f);
    }
    WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scroll, WY_PROP_VERTICAL, 0), WY_OK);
    WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
    content_node = wenyi::FindNode(ctx, content);
    host = wenyi::FindNode(ctx, scroll);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_VIEWPORT_EXTENT) - 300.0) <= 0.5);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_CONTENT_EXTENT) - 800.0) <= 0.5);
    WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET) - 500.0) <= 0.5);
    if (content_node != nullptr && host != nullptr) {
      WY_TEST_CHECK(std::fabs((content_node->layout.x - host->layout.x) + 100.0f) <= 0.5f);
      WY_TEST_CHECK(std::fabs(content_node->layout.y - host->layout.y) <= 0.5f);
    }
  }
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);

  // Transformed horizontal ScrollArea maps scene pointer coordinates back onto
  // the horizontal thumb axis before applying drag fractions.
  wy_style transformed_style = {};
  wy_style_init(&transformed_style, sizeof(transformed_style));
  SetStyleBox(&transformed_style, 60.0f, 220.0f, 300.0f, 120.0f);
  transformed_style.transform[4] = 30.0f;
  transformed_style.transform[5] = 15.0f;
  wy_component_desc transformed_desc = wy_component_desc_zero();
  transformed_desc.type_id = WY_TYPE_SCROLL_AREA;
  transformed_desc.parent = root;
  transformed_desc.style = &transformed_style;
  wy_component transformed = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &transformed_desc, &transformed), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, transformed, WY_PROP_VERTICAL, 0), WY_OK);
  wy_style wide_child_style = {};
  wy_style_init(&wide_child_style, sizeof(wide_child_style));
  SetStyleBox(&wide_child_style, 0.0f, 0.0f, 800.0f, 400.0f);
  wy_component_desc wide_child_desc = wy_component_desc_zero();
  wide_child_desc.type_id = WY_TYPE_CONTAINER;
  wide_child_desc.parent = transformed;
  wide_child_desc.style = &wide_child_style;
  wy_component wide_child = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &wide_child_desc, &wide_child), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  data = wenyi::DataFor(ctx, transformed);
  WY_TEST_CHECK(data != nullptr && data->scrollbar_track_node != 0 &&
                data->scrollbar_thumb_node != 0);
  if (data != nullptr) {
    const wenyi::Node* track = wenyi::FindNode(ctx, data->scrollbar_track_node);
    const wenyi::Node* thumb = wenyi::FindNode(ctx, data->scrollbar_thumb_node);
    WY_TEST_CHECK(track != nullptr && thumb != nullptr && track->visible && thumb->visible);
    if (track != nullptr && thumb != nullptr) {
      const float travel = track->layout.w - thumb->layout.w;
      const float grab = thumb->layout.w * 0.5f;
      const float local_center_y = track->layout.y + track->layout.h * 0.5f;
      const float press_x = thumb->layout.x + grab;
      const wy_node hit =
          wenyi::HitTestSceneNode(ctx, root, press_x + 30.0f, local_center_y + 15.0f);
      WY_TEST_CHECK(hit == data->scrollbar_thumb_node);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, press_x + 30.0f,
                                                 local_center_y + 15.0f, 1),
                       WY_OK);
      const float x_half = track->layout.x + grab + travel * 0.5f + 30.0f;
      WY_TEST_CHECK_EQ(
          wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x_half, local_center_y + 15.0f, 1),
          WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, transformed, WY_PROP_OFFSET) - 250.0) <= 1.0);
      const float x_full = track->layout.x + grab + travel + 30.0f;
      WY_TEST_CHECK_EQ(
          wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x_full, local_center_y + 15.0f, 1),
          WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, transformed, WY_PROP_OFFSET) - 500.0) <= 1.0);
      WY_TEST_CHECK_EQ(
          wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x_full, local_center_y + 15.0f, 1),
          WY_OK);
    }
  }

  wy_context_destroy(ctx);
}

void TestCoreContainerExplicitDisplay() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  wy_style row_style = {};
  wy_style_init(&row_style, sizeof(row_style));
  SetStyleBox(&row_style, 10.0f, 10.0f, 200.0f, 80.0f);
  row_style.display = WY_DISPLAY_ROW;
  wy_component_desc container_desc = wy_component_desc_zero();
  container_desc.type_id = WY_TYPE_CONTAINER;
  container_desc.parent = root;
  container_desc.style = &row_style;
  wy_component container = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &container_desc, &container), WY_OK);

  wy_style child_style = {};
  wy_style_init(&child_style, sizeof(child_style));
  child_style.width.kind = WY_LENGTH_PX;
  child_style.width.value = 40.0f;
  child_style.height.kind = WY_LENGTH_PX;
  child_style.height.value = 20.0f;
  wy_component_desc child_desc = wy_component_desc_zero();
  child_desc.type_id = WY_TYPE_CONTAINER;
  child_desc.parent = container;
  child_desc.style = &child_style;
  wy_component first = 0;
  wy_component second = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &child_desc, &first), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &child_desc, &second), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  const wenyi::Node* node = wenyi::FindNode(ctx, container);
  WY_TEST_CHECK(node != nullptr && node->style.display == WY_DISPLAY_ROW);
  wy_rect first_rect = wy_node_get_layout(ctx, first);
  wy_rect second_rect = wy_node_get_layout(ctx, second);
  WY_TEST_CHECK(std::fabs(first_rect.y - second_rect.y) < 0.01f);
  WY_TEST_CHECK(std::fabs(second_rect.x - (first_rect.x + 40.0f)) < 0.01f);

  // Clearing the explicit style restores the intrinsic column default.
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, container, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  node = wenyi::FindNode(ctx, container);
  WY_TEST_CHECK(node != nullptr && node->style.display == WY_DISPLAY_COLUMN);
  first_rect = wy_node_get_layout(ctx, first);
  second_rect = wy_node_get_layout(ctx, second);
  WY_TEST_CHECK(std::fabs(first_rect.x - second_rect.x) < 0.01f);
  WY_TEST_CHECK(std::fabs(second_rect.y - (first_rect.y + 20.0f)) < 0.01f);

  // Container also accepts an explicit column display and keeps intrinsic
  // defaults for other component types (Row remains row with a default style).
  wy_style explicit_column_style = {};
  wy_style_init(&explicit_column_style, sizeof(explicit_column_style));
  explicit_column_style.display = WY_DISPLAY_COLUMN;
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, container, &explicit_column_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  node = wenyi::FindNode(ctx, container);
  WY_TEST_CHECK(node != nullptr && node->style.display == WY_DISPLAY_COLUMN);

  wy_style row_column_style = {};
  wy_style_init(&row_column_style, sizeof(row_column_style));
  row_column_style.display = WY_DISPLAY_COLUMN;
  wy_component_desc row_desc = wy_component_desc_zero();
  row_desc.type_id = WY_TYPE_ROW;
  row_desc.parent = root;
  row_desc.style = &row_column_style;
  wy_component row = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &row_desc, &row), WY_OK);
  node = wenyi::FindNode(ctx, row);
  WY_TEST_CHECK(node != nullptr && node->style.display == WY_DISPLAY_ROW);

  wy_context_destroy(ctx);
}

void TestMobileRootInsetsAndFocusedEditorReveal() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  // Root insets shift/stretch children while the scene root keeps the full
  // window border box for background painting.
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_COLUMN;
  root_style.align_items = WY_ALIGN_STRETCH;
  WY_TEST_CHECK_EQ(wy_node_set_style(ctx, wy_context_root(ctx), &root_style), WY_OK);
  wy_style panel_style = {};
  wy_style_init(&panel_style, sizeof(panel_style));
  panel_style.width.kind = WY_LENGTH_PERCENT;
  panel_style.width.value = 100.0f;
  panel_style.height.kind = WY_LENGTH_PERCENT;
  panel_style.height.value = 100.0f;
  wy_node panel = wy_box_create(ctx, wy_context_root(ctx), &panel_style);
  WY_TEST_CHECK(panel != 0);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  WY_TEST_CHECK_EQ(wy_node_get_layout(ctx, wy_context_root(ctx)).h, 240.0f);
  WY_TEST_CHECK_EQ(wy_node_get_layout(ctx, panel).y, 0.0f);
  ctx->root_insets = wy_insets{20.0f, 4.0f, 30.0f, 10.0f};
  ctx->layout_valid = false;
  ctx->dirty = true;
  ctx->frame_requested = true;
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  const wy_rect root_rect = wy_node_get_layout(ctx, wy_context_root(ctx));
  const wy_rect panel_rect = wy_node_get_layout(ctx, panel);
  WY_TEST_CHECK_EQ(root_rect.x, 0.0f);
  WY_TEST_CHECK_EQ(root_rect.y, 0.0f);
  WY_TEST_CHECK_EQ(root_rect.w, 320.0f);
  WY_TEST_CHECK_EQ(root_rect.h, 240.0f);
  WY_TEST_CHECK_EQ(panel_rect.x, 10.0f);
  WY_TEST_CHECK_EQ(panel_rect.y, 20.0f);
  WY_TEST_CHECK_EQ(panel_rect.w, 306.0f);
  WY_TEST_CHECK_EQ(panel_rect.h, 190.0f);

  ctx->root_insets = {};
  ctx->layout_valid = false;
  ctx->dirty = true;
  ctx->frame_requested = true;
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  wy_node_destroy(ctx, panel);

  // Shrinking the viewport (keyboard) reveals the focused editor inside its
  // ancestor ScrollArea without leaving it under the IME.
  wy_style scroll_style = {};
  wy_style_init(&scroll_style, sizeof(scroll_style));
  scroll_style.width.kind = WY_LENGTH_PERCENT;
  scroll_style.width.value = 100.0f;
  scroll_style.height.kind = WY_LENGTH_PERCENT;
  scroll_style.height.value = 100.0f;
  wy_component_desc scroll_desc = wy_component_desc_zero();
  scroll_desc.type_id = WY_TYPE_SCROLL_AREA;
  scroll_desc.parent = wy_context_root(ctx);
  scroll_desc.style = &scroll_style;
  wy_component scroll = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &scroll_desc, &scroll), WY_OK);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  content_style.width.kind = WY_LENGTH_PERCENT;
  content_style.width.value = 100.0f;
  content_style.height.kind = WY_LENGTH_PX;
  content_style.height.value = 500.0f;
  content_style.flex_shrink = 0.0f;
  wy_component_desc content_desc = wy_component_desc_zero();
  content_desc.type_id = WY_TYPE_CONTAINER;
  content_desc.parent = scroll;
  content_desc.style = &content_style;
  wy_component content = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &content_desc, &content), WY_OK);
  wy_style input_style = {};
  wy_style_init(&input_style, sizeof(input_style));
  input_style.position = WY_POSITION_ABSOLUTE;
  input_style.left.kind = WY_LENGTH_PX;
  input_style.left.value = 20.0f;
  input_style.top.kind = WY_LENGTH_PX;
  input_style.top.value = 180.0f;
  input_style.width.kind = WY_LENGTH_PX;
  input_style.width.value = 200.0f;
  input_style.height.kind = WY_LENGTH_PX;
  input_style.height.value = 30.0f;
  wy_component_desc input_desc = wy_component_desc_zero();
  input_desc.type_id = WY_TYPE_INPUT;
  input_desc.parent = content;
  input_desc.style = &input_style;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &input_desc, &input), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scroll, WY_PROP_OFFSET, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  WY_TEST_CHECK(std::fabs(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET)) < 0.5);

  // Simulate an IME/keyboard inset contracting the root viewport. Focused
  // input bottom was 210; visible content height becomes 120 (margin 8).
  ctx->root_insets = wy_insets{0.0f, 0.0f, 120.0f, 0.0f};
  ctx->layout_valid = false;
  ctx->dirty = true;
  ctx->frame_requested = true;
  ctx->reveal_focused_editor = true;
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  const double offset = GetF64ForTest(ctx, scroll, WY_PROP_OFFSET);
  const wy_rect input_rect = wy_node_get_layout(ctx, input);
  WY_TEST_CHECK(offset > 50.0);
  WY_TEST_CHECK(input_rect.y >= 7.5f);
  WY_TEST_CHECK(input_rect.y + input_rect.h <= 112.5f);
  wy_context_destroy(ctx);
}

void TestCoreAnimationKeepsWindowFrameRequestsAlive() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 220;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style bar_style = {};
  wy_style_init(&bar_style, sizeof(bar_style));
  SetStyleBox(&bar_style, 20.0f, 20.0f, 120.0f, 20.0f);
  wy_component_desc bar_desc = wy_component_desc_zero();
  bar_desc.type_id = WY_TYPE_PROGRESS_BAR;
  bar_desc.parent = root;
  bar_desc.style = &bar_style;
  wy_component bar = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &bar_desc, &bar), WY_OK);

  wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
  keys[0].prop = WY_PROP_PROGRESS;
  keys[0].time = 0.0;
  keys[0].easing = WY_EASING_LINEAR;
  keys[0].value = wy_value_f64(0.0);
  keys[1].prop = WY_PROP_PROGRESS;
  keys[1].time = 1.0;
  keys[1].easing = WY_EASING_LINEAR;
  keys[1].value = wy_value_f64(1.0);
  wy_animation_desc desc = wy_animation_desc_zero();
  desc.target = bar;
  desc.keys = keys;
  desc.key_count = 2;
  desc.duration_ms = 100;
  desc.iteration_count = 0;
  desc.direction = WY_ANIMATION_DIRECTION_NORMAL;
  desc.fill_mode = WY_ANIMATION_FILL_FORWARDS;
  wy_animation animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  // A committed frame clears dirty/frame_requested flags; the still-playing
  // animation must keep wy_window_needs_frame true for the next frame.
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(!ctx->dirty);
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_animation_pause(ctx, animation), WY_OK);
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_animation_stop(ctx, animation), WY_OK);
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  // A finite playing animation keeps motion active until it completes.
  desc.iteration_count = 1;
  desc.duration_ms = 50;
  animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  wy_animation_info info = {};
  info.struct_size = WY_ANIMATION_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_animation_get_info(ctx, animation, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.state, static_cast<uint32_t>(WY_ANIMATION_STATE_COMPLETED));
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);
  wy_context_destroy(ctx);
}

void TestCorePresenceIdleAndPaintOnlyFrames() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_window window = {};
  window.scene = ctx;
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 0);
  const wy_component root = wy_context_root(ctx);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 90.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 28.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = root;
  desc.style = &style;
  wy_component button = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &button), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(ctx->layout_valid);
  WY_TEST_CHECK(!ctx->dirty);
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 0);

  // Idle fast path: repeated frames do not advance/commit or touch layout.
  const wy_frame_id idle_frame = ctx->frame_index;
  const uint64_t idle_layout_passes = ctx->layout_passes;
  const wy_frame_stats idle_stats = ctx->stats;
  for (int index = 0; index < 64; ++index) {
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 1.0 / 60.0), WY_OK);
  }
  WY_TEST_CHECK_EQ(ctx->frame_index, idle_frame);
  WY_TEST_CHECK_EQ(ctx->layout_passes, idle_layout_passes);
  WY_TEST_CHECK_EQ(ctx->stats.frame_index, idle_stats.frame_index);
  WY_TEST_CHECK_EQ(ctx->stats.layout_us, idle_stats.layout_us);
  WY_TEST_CHECK(!ctx->dirty && !ctx->frame_requested);
  WY_TEST_CHECK(!wenyi::ComputeMotionFrameReasons(ctx).NeedsFrame());
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 0);

  // Active presence keeps needs_frame true and advances paint-only without
  // invalidating layout; final hide is the only layout-dirty transition.
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, button, WY_PROP_PRESENCE_EXIT_MS, 100), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(!ctx->dirty);
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 1);
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK(wenyi::ComputeMotionFrameReasons(ctx).presence);
  const uint64_t progress_layout_passes = ctx->layout_passes;
  const wy_frame_id progress_frame = ctx->frame_index;
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.04), WY_OK);
  WY_TEST_CHECK_EQ(ctx->frame_index, progress_frame + 1);
  WY_TEST_CHECK_EQ(ctx->layout_passes, progress_layout_passes);
  WY_TEST_CHECK(ctx->layout_valid);
  const wenyi::ComponentData* button_data = wenyi::DataFor(ctx, button);
  WY_TEST_CHECK(button_data != nullptr);
  if (button_data != nullptr) {
    WY_TEST_CHECK_EQ(button_data->presence_phase, static_cast<uint32_t>(WY_PRESENCE_PHASE_EXITING));
    WY_TEST_CHECK(std::fabs(button_data->presence_elapsed_ms - 40.0) < 1e-6);
  }
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 1);

  // Completion hides the node (one layout invalidation) then idle again.
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.06), WY_OK);
  WY_TEST_CHECK_EQ(ctx->layout_passes, progress_layout_passes + 1);
  WY_TEST_CHECK(ctx->layout_valid);
  WY_TEST_CHECK(!ctx->dirty);
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 0);
  WY_TEST_CHECK(!wy_node_is_visible(ctx, button));
  const wy_frame_id after_exit_frame = ctx->frame_index;
  const uint64_t after_exit_layout_passes = ctx->layout_passes;
  for (int index = 0; index < 32; ++index) {
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  }
  WY_TEST_CHECK_EQ(ctx->frame_index, after_exit_frame);
  WY_TEST_CHECK_EQ(ctx->layout_passes, after_exit_layout_passes);
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 0);

  // Paint-only opacity animation progress does not invalidate layout.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, button, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_animation_key keys[2] = {wy_animation_key_zero(), wy_animation_key_zero()};
  keys[0].prop = WY_PROP_OPACITY;
  keys[0].time = 0.0;
  keys[0].easing = WY_EASING_LINEAR;
  keys[0].value = wy_value_f64(1.0);
  keys[1].prop = WY_PROP_OPACITY;
  keys[1].time = 1.0;
  keys[1].easing = WY_EASING_LINEAR;
  keys[1].value = wy_value_f64(0.5);
  wy_animation_desc animation_desc = wy_animation_desc_zero();
  animation_desc.target = button;
  animation_desc.keys = keys;
  animation_desc.key_count = 2;
  animation_desc.duration_ms = 100;
  wy_animation animation = 0;
  WY_TEST_CHECK_EQ(wy_animation_create(ctx, &animation_desc, &animation), WY_OK);
  WY_TEST_CHECK_EQ(wy_animation_play(ctx, animation), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(ctx->layout_valid);
  const uint64_t animation_layout_passes = ctx->layout_passes;
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  WY_TEST_CHECK_EQ(ctx->layout_passes, animation_layout_passes);
  WY_TEST_CHECK(ctx->layout_valid);
  WY_TEST_CHECK_EQ(wy_animation_destroy(ctx, animation), WY_OK);

  wy_context_destroy(ctx);
}

void TestCoreFocusedInputPresenceCaretFrameNeed() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_window window = {};
  window.scene = ctx;
  const wy_component root = wy_context_root(ctx);
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = 120.0f;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = 28.0f;
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_INPUT;
  desc.parent = root;
  desc.style = &style;
  wy_component input = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &input), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, input, WY_PROP_PRESENCE_EXIT_MS, 100), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wenyi::ComputeMotionFrameReasons(ctx).caret);
  WY_TEST_CHECK_EQ(wenyi::HasActiveTimeBasedMotion(ctx), true);
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 1);

  // Exiting stops caret motion immediately; completion hides the input and
  // returns a clean idle window with no lingering caret frame need.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_PRESENCE_HIDE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(!wenyi::ComputeMotionFrameReasons(ctx).caret);
  WY_TEST_CHECK(wenyi::ComputeMotionFrameReasons(ctx).presence);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 1);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
  const wenyi::ComponentData* input_data = wenyi::DataFor(ctx, input);
  WY_TEST_CHECK(input_data != nullptr && input_data->presence_phase == WY_PRESENCE_PHASE_HIDDEN);
  WY_TEST_CHECK(!wy_node_is_visible(ctx, input));
  WY_TEST_CHECK(!wenyi::ComputeMotionFrameReasons(ctx).caret);
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 0);
  WY_TEST_CHECK(!ctx->dirty);
  const wy_frame_id idle_frame = ctx->frame_index;
  const uint64_t idle_layout_passes = ctx->layout_passes;
  for (int index = 0; index < 32; ++index) {
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  }
  WY_TEST_CHECK_EQ(ctx->frame_index, idle_frame);
  WY_TEST_CHECK_EQ(ctx->layout_passes, idle_layout_passes);
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 0);

  // Reopening restores visibility and focusable caret motion.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_PRESENCE_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_node_is_visible(ctx, input));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(wenyi::ComputeMotionFrameReasons(ctx).caret);
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 1);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, input, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(!wenyi::ComputeMotionFrameReasons(ctx).caret);
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_window_needs_frame(&window), 0);
  wy_context_destroy(ctx);
}

struct SlotReentryProbe {
  wy_context* ctx = nullptr;
  wy_component host = 0;
  wy_component child = 0;
  int events = 0;
  wy_status host_destroy = WY_OK;
  wy_status child_destroy = WY_OK;
};

int32_t WY_CALL ProbeSlotReentry(void* user, const wy_component_event* event) {
  auto* probe = static_cast<SlotReentryProbe*>(user);
  if (probe == nullptr || event == nullptr || event->event_id != WY_EVENT_SLOT_CHANGED) {
    return WY_EVENT_CONTINUE;
  }
  ++probe->events;
  probe->host_destroy = wy_component_destroy(probe->ctx, probe->host);
  probe->child_destroy = wy_component_destroy(probe->ctx, probe->child);
  return WY_EVENT_CONTINUE;
}

void TestCoreSlotA11yCleanupAndReentrancy() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 240;
  config.height = 160;
  config.headless = 1;
  config.renderer = WY_RENDERER_NULL;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_CONTAINER;
  desc.parent = root;
  wy_component owner = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &owner), WY_OK);
  desc.type_id = WY_TYPE_BUTTON;
  wy_component target = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &target), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, owner, WY_PROP_A11Y_LABELLED_BY, target), WY_OK);
  wenyi::Node* owner_node = wenyi::FindNode(ctx, owner);
  WY_TEST_CHECK(owner_node != nullptr && owner_node->A11yRelations().labelled_by == target);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, target), WY_OK);
  owner_node = wenyi::FindNode(ctx, owner);
  WY_TEST_CHECK(owner_node != nullptr && owner_node->A11yRelations().labelled_by == 0);
  WY_TEST_CHECK(ctx->app.components->has_a11y_relations);

  desc.type_id = WY_TYPE_TEXT;
  desc.parent = root;
  wy_component child = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &child), WY_OK);
  SlotReentryProbe probe;
  probe.ctx = ctx;
  probe.host = owner;
  probe.child = child;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, owner, WY_EVENT_SLOT_CHANGED, ProbeSlotReentry,
                                                &probe, &subscription),
                   WY_OK);
  wy_value args[3] = {wy_value_i64(5), wy_value_handle(child), wy_value_str("leaf", 4)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, owner, WY_ACTION_SLOT_ATTACH, args, 3, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(probe.events, 1);
  WY_TEST_CHECK_EQ(probe.host_destroy, WY_ERR_REENTRANT);
  WY_TEST_CHECK_EQ(probe.child_destroy, WY_OK);
  WY_TEST_CHECK(wy_component_is_valid(ctx, owner) == 1);
  WY_TEST_CHECK(wy_component_is_valid(ctx, child) == 0);
  wenyi::ComponentData* owner_data = wenyi::DataFor(ctx, owner);
  WY_TEST_CHECK(owner_data != nullptr && owner_data->slots.empty());
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  wy_context_destroy(ctx);
}

void TestCoreScrollPaintOnlyAndTouchFling() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_style scroll_style = {};
  wy_style_init(&scroll_style, sizeof(scroll_style));
  SetStyleBox(&scroll_style, 20.0f, 20.0f, 200.0f, 100.0f);
  wy_style content_style = {};
  wy_style_init(&content_style, sizeof(content_style));
  SetStyleBox(&content_style, 0.0f, 0.0f, 200.0f, 400.0f);
  wy_component_desc scroll_desc = wy_component_desc_zero();
  scroll_desc.type_id = WY_TYPE_SCROLL_AREA;
  scroll_desc.parent = root;
  scroll_desc.style = &scroll_style;
  wy_component scroll = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &scroll_desc, &scroll), WY_OK);
  wy_component_desc content_desc = wy_component_desc_zero();
  content_desc.type_id = WY_TYPE_CONTAINER;
  content_desc.parent = scroll;
  content_desc.style = &content_style;
  wy_component content = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &content_desc, &content), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const uint64_t layout_passes = ctx->layout_passes;

  // Touch drag scrolls without invalidating layout; release starts inertia.
  wenyi::DebugEvent event;
  event.target = content;
  event.button = 1;
  event.pointer_id = 7;
  event.pointer_type = WY_POINTER_TYPE_TOUCH;
  event.type = WY_EVENT_POINTER_DOWN;
  event.x = 120.0f;
  event.y = 90.0f;
  event.timestamp = 1.0;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  event.type = WY_EVENT_POINTER_MOVE;
  event.x = 120.0f;
  event.y = 70.0f;
  event.timestamp = 1.03;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  event.x = 120.0f;
  event.y = 30.0f;
  event.timestamp = 1.06;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  WY_TEST_CHECK(ctx->layout_valid);
  WY_TEST_CHECK_EQ(ctx->layout_passes, layout_passes);
  const double released = GetF64ForTest(ctx, scroll, WY_PROP_OFFSET);
  WY_TEST_CHECK(released > 55.0);
  event.type = WY_EVENT_POINTER_UP;
  event.x = 120.0f;
  event.y = 30.0f;
  event.timestamp = 1.08;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  const double after_frame = GetF64ForTest(ctx, scroll, WY_PROP_OFFSET);
  WY_TEST_CHECK(after_frame > released + 2.0);
  WY_TEST_CHECK_EQ(ctx->layout_passes, layout_passes);
  for (int frame = 0; frame < 180 && wenyi::HasActiveTimeBasedMotion(ctx); ++frame) {
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  }
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  WY_TEST_CHECK_EQ(ctx->layout_passes, layout_passes);
  WY_TEST_CHECK(GetF64ForTest(ctx, scroll, WY_PROP_OFFSET) <=
                GetF64ForTest(ctx, scroll, WY_PROP_MAX_OFFSET) + 0.01);

  // A new touch press cancels any active inertia instead of drifting away.
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, scroll, WY_PROP_OFFSET, 0.0), WY_OK);
  event.type = WY_EVENT_POINTER_DOWN;
  event.x = 120.0f;
  event.y = 90.0f;
  event.timestamp = 2.0;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  event.type = WY_EVENT_POINTER_MOVE;
  event.x = 120.0f;
  event.y = 70.0f;
  event.timestamp = 2.03;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  event.y = 30.0f;
  event.timestamp = 2.06;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  event.type = WY_EVENT_POINTER_UP;
  event.timestamp = 2.08;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  WY_TEST_CHECK(wenyi::HasActiveTimeBasedMotion(ctx));
  event.type = WY_EVENT_POINTER_DOWN;
  event.y = 90.0f;
  event.timestamp = 2.1;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  WY_TEST_CHECK(!wenyi::HasActiveTimeBasedMotion(ctx));
  event.type = WY_EVENT_POINTER_CANCEL;
  wenyi::UpdateComponentInteractionState(ctx, event, false);
  wy_context_destroy(ctx);
}

void TestCoreOverlayLayerMechanism() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 420;
  config.height = 360;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto abs_style = [](float x, float y, float w, float h) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    SetStyleBox(&style, x, y, w, h);
    return style;
  };
  auto box_style = [](float w, float h) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = w;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = h;
    return style;
  };
  auto create = [&](uint32_t type, wy_component parent, const wy_style* style) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type;
    desc.parent = parent;
    desc.style = style;
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
    return component;
  };
  auto create_popup = [&](wy_component parent, float w, float h, wy_component* content_out) {
    const wy_component popup = create(WY_TYPE_POPUP, parent, nullptr);
    const wy_style content_style = box_style(w, h);
    const wy_component content = create(WY_TYPE_CONTAINER, popup, &content_style);
    if (content_out != nullptr) {
      *content_out = content;
    }
    return popup;
  };
  auto create_button = [&](wy_component parent, float x, float y, float w, float h) {
    const wy_style style = abs_style(x, y, w, h);
    return create(WY_TYPE_BUTTON, parent, &style);
  };
  auto is_focused = [&](wy_component component) {
    return GetI64ForTest(ctx, component, WY_PROP_FOCUSED) != 0;
  };
  auto subscribe_lifecycle = [&](wy_component component, OverlayEventProbe* probe) {
    wy_subscription subscription = 0;
    WY_TEST_CHECK_EQ(
        wy_component_subscribe(ctx, component, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                               ObserveOverlayEvent, probe, &subscription),
        WY_OK);
    return subscription;
  };
  auto expect_layout = [&](wy_component component, float x, float y, float w, float h) {
    const wy_rect rect = wy_node_get_layout(ctx, component);
    WY_TEST_CHECK(std::fabs(rect.x - x) < 0.1f && std::fabs(rect.y - y) < 0.1f &&
                  std::fabs(rect.w - w) < 0.1f && std::fabs(rect.h - h) < 0.1f);
  };

  const wy_style anchor_style = abs_style(40.0f, 40.0f, 80.0f, 30.0f);
  const wy_style bg_style = abs_style(320.0f, 220.0f, 80.0f, 30.0f);
  const wy_component anchor = create(WY_TYPE_BUTTON, root, &anchor_style);
  const wy_component bg = create(WY_TYPE_BUTTON, root, &bg_style);
  OverlayEventProbe bg_probe;
  wy_subscription bg_subscription = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, bg, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, ObserveOverlayEvent, &bg_probe, &bg_subscription),
      WY_OK);

  // Placement, caching, layer stack and query surface.
  wy_component content1 = 0;
  const wy_component popup1 = create_popup(root, 120.0f, 50.0f, &content1);
  const wy_component inside1 = create_button(content1, 0.0f, 0.0f, 110.0f, 22.0f);
  const wy_component inside2 = create_button(content1, 0.0f, 24.0f, 110.0f, 22.0f);
  OverlayEventProbe probe1;
  const wy_subscription probe1_sub = subscribe_lifecycle(popup1, &probe1);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup1, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, popup1, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_BOTTOM_START), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_CLOSE_ON_BACKDROP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, anchor, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(is_focused(anchor));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup1, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_layout(popup1, 40.0f, 74.0f, 120.0f, 50.0f);
  WY_TEST_CHECK(is_focused(inside1));
  WY_TEST_CHECK_EQ(wy_context_focus_next(ctx, 1), WY_OK);
  WY_TEST_CHECK(is_focused(inside2));
  WY_TEST_CHECK_EQ(wy_context_focus_next(ctx, 1), WY_OK);
  WY_TEST_CHECK(is_focused(inside1));

  wy_overlay_placement placement = {};
  WY_TEST_CHECK(QueryOverlayPlacement(ctx, popup1, &placement));
  WY_TEST_CHECK_EQ(placement.requested_placement, WY_POPUP_PLACEMENT_BOTTOM_START);
  WY_TEST_CHECK_EQ(placement.resolved_placement, WY_POPUP_PLACEMENT_BOTTOM_START);
  WY_TEST_CHECK_EQ(placement.anchor, anchor);
  WY_TEST_CHECK(placement.generation > 0);
  WY_TEST_CHECK(
      std::fabs(placement.rect.x - 40.0f) < 0.1f && std::fabs(placement.rect.y - 74.0f) < 0.1f &&
      std::fabs(placement.rect.w - 120.0f) < 0.1f && std::fabs(placement.rect.h - 50.0f) < 0.1f);

  wy_overlay_layer layer = {};
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup1, &layer));
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_OPEN) != 0);
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_FOCUS_TRAP) != 0);
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_TOP_TRAPPING) != 0);
  WY_TEST_CHECK_EQ(layer.rank, 0);
  WY_TEST_CHECK_EQ(layer.z_index, 70);
  WY_TEST_CHECK_EQ(layer.order > 0, true);
  WY_TEST_CHECK_EQ(layer.scroll_lock_depth, 0u);
  WY_TEST_CHECK((layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_ESCAPE) != 0);
  WY_TEST_CHECK((layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_OUTSIDE_POINTER) != 0);
  WY_TEST_CHECK((layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_ANCESTOR_CLOSE) != 0);
  WY_TEST_CHECK_EQ(layer.return_focus, anchor);

  // A forced commit with no state change does not recompute placement or relayout.
  wy_scale_info before_scale = {};
  before_scale.struct_size = sizeof(before_scale);
  WY_TEST_CHECK_EQ(wy_context_get_scale_info(ctx, &before_scale), WY_OK);
  const uint32_t placement_generation = placement.generation;
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(QueryOverlayPlacement(ctx, popup1, &placement));
  WY_TEST_CHECK_EQ(placement.generation, placement_generation);
  wy_scale_info after_scale = {};
  after_scale.struct_size = sizeof(after_scale);
  WY_TEST_CHECK_EQ(wy_context_get_scale_info(ctx, &after_scale), WY_OK);
  WY_TEST_CHECK_EQ(after_scale.layout_passes, before_scale.layout_passes);

  // Moving the anchor recomputes placement; resize/DPI changes also invalidate.
  const wy_style moved_anchor = abs_style(200.0f, 50.0f, 80.0f, 30.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, anchor, &moved_anchor), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_layout(popup1, 200.0f, 84.0f, 120.0f, 50.0f);
  WY_TEST_CHECK(QueryOverlayPlacement(ctx, popup1, &placement));
  WY_TEST_CHECK(placement.generation > placement_generation);
  const uint32_t moved_generation = placement.generation;
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 500, 400, 500, 400, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(QueryOverlayPlacement(ctx, popup1, &placement));
  WY_TEST_CHECK(placement.generation > moved_generation);
  const uint32_t resized_generation = placement.generation;
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 420, 360, 420, 360, 1.0f), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(QueryOverlayPlacement(ctx, popup1, &placement));
  WY_TEST_CHECK(placement.generation > resized_generation);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, anchor, &anchor_style), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_layout(popup1, 40.0f, 74.0f, 120.0f, 50.0f);

  // Property-driven collision padding, RTL mirror, arrow geometry and match width.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_OVERLAY_RTL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_MATCH_ANCHOR_WIDTH, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup1, WY_PROP_ARROW_SIZE, 8.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup1, WY_PROP_COLLISION_PADDING, 4.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_layout(popup1, 40.0f, 74.0f, 80.0f, 50.0f);
  WY_TEST_CHECK(QueryOverlayPlacement(ctx, popup1, &placement));
  WY_TEST_CHECK((placement.flags & WY_OVERLAY_PLACEMENT_FLAG_RTL) != 0);
  WY_TEST_CHECK((placement.flags & WY_OVERLAY_PLACEMENT_FLAG_MATCH_WIDTH) != 0);
  WY_TEST_CHECK((placement.flags & WY_OVERLAY_PLACEMENT_FLAG_ARROW) != 0);
  WY_TEST_CHECK_EQ(placement.requested_placement, WY_POPUP_PLACEMENT_BOTTOM_START);
  WY_TEST_CHECK_EQ(placement.resolved_placement, WY_POPUP_PLACEMENT_BOTTOM_END);
  WY_TEST_CHECK(std::fabs(placement.rect.w - 80.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(placement.arrow_rect.w - 8.0f) < 0.1f &&
                std::fabs(placement.arrow_rect.h - 8.0f) < 0.1f &&
                std::fabs(placement.arrow_rect.y - 74.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_OVERLAY_RTL, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_MATCH_ANCHOR_WIDTH, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup1, WY_PROP_ARROW_SIZE, 0.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup1, WY_PROP_COLLISION_PADDING, 0.0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  expect_layout(popup1, 40.0f, 74.0f, 120.0f, 50.0f);

  // Nested stacking: popup2 is above popup1 and only the topmost dismisses.
  wy_component content2 = 0;
  const wy_component popup2 = create_popup(root, 100.0f, 40.0f, &content2);
  const wy_component inside3 = create_button(content2, 0.0f, 0.0f, 90.0f, 18.0f);
  const wy_component inside4 = create_button(content2, 0.0f, 20.0f, 90.0f, 18.0f);
  OverlayEventProbe probe2;
  const wy_subscription probe2_sub = subscribe_lifecycle(popup2, &probe2);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup2, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, popup2, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_BOTTOM_START), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_CLOSE_ON_BACKDROP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_focused(inside3));
  wy_overlay_layer layer2 = {};
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup2, &layer2));
  WY_TEST_CHECK_EQ(layer2.rank, 1);
  WY_TEST_CHECK((layer2.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup1, &layer));
  WY_TEST_CHECK_EQ(layer.rank, 0);
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) == 0);
  // Explicit z-index overrides open order; restoring the default returns to
  // open-order precedence for equal z.
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, popup1, WY_PROP_OVERLAY_Z, 100), WY_OK);
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup1, &layer));
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup2, &layer2));
  WY_TEST_CHECK_EQ(layer.z_index, 100);
  WY_TEST_CHECK_EQ(layer.rank, 1);
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
  WY_TEST_CHECK_EQ(layer2.rank, 0);
  WY_TEST_CHECK((layer2.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) == 0);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, popup1, WY_PROP_OVERLAY_Z, 0), WY_OK);
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup1, &layer));
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup2, &layer2));
  WY_TEST_CHECK_EQ(layer.z_index, 70);
  WY_TEST_CHECK_EQ(layer.rank, 0);
  WY_TEST_CHECK_EQ(layer2.rank, 1);
  WY_TEST_CHECK((layer2.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
  WY_TEST_CHECK_EQ(wy_context_focus_next(ctx, 1), WY_OK);
  WY_TEST_CHECK(is_focused(inside4));
  WY_TEST_CHECK_EQ(wy_context_focus_next(ctx, 1), WY_OK);
  WY_TEST_CHECK(is_focused(inside3));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bg, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(is_focused(inside3));
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(probe2.request_reason, static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ESCAPE));
  WY_TEST_CHECK_EQ(probe2.dismiss_reason, static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ESCAPE));
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_LAST_DISMISS_REASON),
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ESCAPE));
  WY_TEST_CHECK(is_focused(inside1));

  // Dismiss-request veto keeps the topmost layer open and consumes Escape.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_focused(inside3));
  probe2.veto = true;
  const int veto_requests = probe2.dismiss_requested;
  const int veto_dismissed = probe2.dismissed;
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(probe2.dismiss_requested, veto_requests + 1);
  WY_TEST_CHECK_EQ(probe2.dismissed, veto_dismissed);
  WY_TEST_CHECK(is_focused(inside3));
  probe2.veto = false;
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_OPEN), 0);
  WY_TEST_CHECK(is_focused(inside1));

  // Programmatic dismiss with an explicit reason.
  WY_TEST_CHECK_EQ(
      wy_component_popup_dismiss_reason(ctx, popup1, WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(probe1.dismiss_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS));
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_LAST_DISMISS_REASON),
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS));
  WY_TEST_CHECK(is_focused(anchor));

  // Outside pointer dismissal consumes down/up and never activates background.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_FOCUS_TRAP, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_CLOSE_ON_BACKDROP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup1, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const int activates_before = bg_probe.activated;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 360.0f, 235.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 360.0f, 235.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(bg_probe.activated, activates_before);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(probe1.dismiss_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_OUTSIDE_POINTER));

  // Non-modal, non-trapping overlays without outside dismissal pass through.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_CLOSE_ON_BACKDROP, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_CLOSE_ON_FOCUS_LOSS, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup1, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 360.0f, 235.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 360.0f, 235.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(bg_probe.activated, activates_before + 1);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_OPEN), 1);
  const int dismissed_before_hide = probe1.dismissed;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup1, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(probe1.dismissed, dismissed_before_hide);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_LAST_DISMISS_REASON),
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_PROGRAMMATIC));

  // Focus-loss policy closes non-trapping overlays when focus moves outside.
  wy_component content4 = 0;
  const wy_component popup4 = create_popup(root, 90.0f, 30.0f, &content4);
  const wy_component inside5 = create_button(content4, 0.0f, 0.0f, 80.0f, 22.0f);
  OverlayEventProbe probe4;
  const wy_subscription probe4_sub = subscribe_lifecycle(popup4, &probe4);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup4, WY_PROP_CLOSE_ON_FOCUS_LOSS, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup4, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, inside5, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(is_focused(inside5));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bg, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup4, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(probe4.dismiss_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS));
  WY_TEST_CHECK(is_focused(bg));

  // Focus restore falls back safely when the explicit return target is destroyed.
  const wy_style ret_style = abs_style(10.0f, 200.0f, 60.0f, 24.0f);
  const wy_style fallback_style = abs_style(90.0f, 200.0f, 60.0f, 24.0f);
  const wy_component ret = create(WY_TYPE_BUTTON, root, &ret_style);
  const wy_component fallback = create(WY_TYPE_BUTTON, root, &fallback_style);
  wy_component content_f = 0;
  const wy_component popup_f = create_popup(root, 90.0f, 30.0f, &content_f);
  const wy_component inside6 = create_button(content_f, 0.0f, 0.0f, 80.0f, 22.0f);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup_f, WY_PROP_RETURN_FOCUS, ret), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup_f, WY_PROP_RETURN_FOCUS_FALLBACK, fallback),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_f, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_f, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, ret, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(is_focused(ret));
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup_f, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(is_focused(inside6));
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, ret), WY_OK);
  WY_TEST_CHECK(is_focused(inside6));
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup_f, WY_PROP_OPEN), 0);
  WY_TEST_CHECK(is_focused(fallback));

  // Anchor destruction closes the anchored overlay with an explicit reason.
  const wy_style anchor3_style = abs_style(250.0f, 300.0f, 50.0f, 20.0f);
  const wy_component anchor3 = create(WY_TYPE_CONTAINER, root, &anchor3_style);
  wy_component content3 = 0;
  const wy_component popup3 = create_popup(root, 90.0f, 30.0f, &content3);
  OverlayEventProbe probe3;
  const wy_subscription probe3_sub = subscribe_lifecycle(popup3, &probe3);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup3, WY_PROP_ANCHOR, anchor3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup3, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup3, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, anchor3), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup3, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup3, WY_PROP_LAST_DISMISS_REASON),
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ANCHOR_DESTROYED));
  WY_TEST_CHECK_EQ(probe3.dismiss_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ANCHOR_DESTROYED));

  // Ancestor close cascades to nested overlays with ancestor-close reason.
  wy_component content_outer = 0;
  const wy_component popup_outer = create_popup(root, 120.0f, 60.0f, &content_outer);
  wy_component content_inner = 0;
  const wy_component popup_inner = create_popup(content_outer, 80.0f, 24.0f, &content_inner);
  OverlayEventProbe probe_inner;
  const wy_subscription probe_inner_sub = subscribe_lifecycle(popup_inner, &probe_inner);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_inner, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup_outer, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup_inner, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup_outer, WY_ACTION_HIDE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup_outer, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup_inner, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(probe_inner.dismiss_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ANCESTOR_CLOSE));

  // Reference-counted modal scroll lock blocks background wheel while keeping
  // scrollable content inside the topmost modal layer interactive.
  const wy_style bg_scroll_style = abs_style(260.0f, 20.0f, 120.0f, 80.0f);
  const wy_component bg_scroll = create(WY_TYPE_SCROLL_AREA, root, &bg_scroll_style);
  wy_style tall_content = {};
  wy_style_init(&tall_content, sizeof(tall_content));
  tall_content.width.kind = WY_LENGTH_PERCENT;
  tall_content.width.value = 100.0f;
  tall_content.height.kind = WY_LENGTH_PX;
  tall_content.height.value = 300.0f;
  tall_content.flex_shrink = 0.0f;
  create(WY_TYPE_CONTAINER, bg_scroll, &tall_content);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(GetF64ForTest(ctx, bg_scroll, WY_PROP_OFFSET) < 0.01);

  wy_component content_m1 = 0;
  const wy_component modal1 = create_popup(root, 150.0f, 90.0f, &content_m1);
  const wy_style inner_scroll_style = abs_style(0.0f, 0.0f, 120.0f, 60.0f);
  const wy_component inner_scroll = create(WY_TYPE_SCROLL_AREA, content_m1, &inner_scroll_style);
  create(WY_TYPE_CONTAINER, inner_scroll, &tall_content);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal1, WY_PROP_MODAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal1, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal1, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(QueryOverlayLayer(ctx, modal1, &layer));
  WY_TEST_CHECK_EQ(layer.scroll_lock_depth, 1u);
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_SCROLL_LOCK) != 0);
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_TOP_SCROLL_LOCK) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, 320.0f, 60.0f, 0.0f, 50.0f, 0), WY_OK);
  WY_TEST_CHECK(GetF64ForTest(ctx, bg_scroll, WY_PROP_OFFSET) < 0.01);
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, 60.0f, 30.0f, 0.0f, 50.0f, 0), WY_OK);
  WY_TEST_CHECK(GetF64ForTest(ctx, inner_scroll, WY_PROP_OFFSET) > 1.0);

  wy_component content_m2 = 0;
  const wy_component modal2 = create_popup(root, 100.0f, 50.0f, &content_m2);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal2, WY_PROP_MODAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(QueryOverlayLayer(ctx, modal2, &layer2));
  WY_TEST_CHECK_EQ(layer2.scroll_lock_depth, 2u);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal2, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(QueryOverlayLayer(ctx, modal1, &layer));
  WY_TEST_CHECK_EQ(layer.scroll_lock_depth, 1u);
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, 320.0f, 60.0f, 0.0f, 50.0f, 0), WY_OK);
  WY_TEST_CHECK(GetF64ForTest(ctx, bg_scroll, WY_PROP_OFFSET) < 0.01);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, modal1, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(wenyi::OverlayScrollLockDepth(ctx), 0u);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, 320.0f, 60.0f, 0.0f, 50.0f, 0), WY_OK);
  WY_TEST_CHECK(GetF64ForTest(ctx, bg_scroll, WY_PROP_OFFSET) > 1.0);

  // Destroying a subtree removes its modal layer and releases the scroll lock.
  const wy_style destroy_parent_style = abs_style(180.0f, 260.0f, 140.0f, 60.0f);
  const wy_component destroy_parent = create(WY_TYPE_CONTAINER, root, &destroy_parent_style);
  wy_component content_d = 0;
  const wy_component destroy_modal = create_popup(destroy_parent, 100.0f, 40.0f, &content_d);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, destroy_modal, WY_PROP_MODAL, 1), WY_OK);
  wenyi::FocusNode(ctx, 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, destroy_modal, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wenyi::OverlayScrollLockDepth(ctx), 1u);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, destroy_parent), WY_OK);
  WY_TEST_CHECK_EQ(wenyi::OverlayScrollLockDepth(ctx), 0u);
  WY_TEST_CHECK_EQ(ctx->focused, 0u);

  // Overlay diagnostics snapshot is bounded, includes mechanism state and
  // honors strict redaction; the debug-control transport exposes the category.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_OVERLAY_RTL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, popup1, WY_PROP_ARROW_SIZE, 6.0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup1, WY_PROP_RETURN_FOCUS_FALLBACK, bg), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup1, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_OVERLAY_INERT), 0);
  wy_component content_inert = 0;
  const wy_component inert_modal = create_popup(root, 80.0f, 40.0f, &content_inert);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, inert_modal, WY_PROP_MODAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, inert_modal, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_OVERLAY_INERT), 1);
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup1, &layer));
  WY_TEST_CHECK((layer.flags & WY_OVERLAY_LAYER_FLAG_INERT) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, inert_modal, WY_ACTION_HIDE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup1, WY_PROP_OVERLAY_INERT), 0);
  wy_buffer* snapshot = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_OVERLAY, 0, &snapshot), WY_OK);
  const std::string overlay_json = ReadDiagnosticBuffer(snapshot);
  WY_TEST_CHECK(overlay_json.find("\"category\":\"overlay\"") != std::string::npos);
  WY_TEST_CHECK(overlay_json.find("\"layer_count\":1") != std::string::npos);
  WY_TEST_CHECK(overlay_json.find("\"scroll_lock_depth\":0") != std::string::npos);
  WY_TEST_CHECK(overlay_json.find("\"dismiss_policy\":") != std::string::npos);
  WY_TEST_CHECK(overlay_json.find("\"placement\":") != std::string::npos);
  WY_TEST_CHECK(overlay_json.find("\"return_focus\":") != std::string::npos);
  WY_TEST_CHECK(overlay_json.find("\"topmost\":") != std::string::npos);
  wy_buffer* strict_snapshot = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_OVERLAY,
                                            WY_DIAG_SNAPSHOT_STRICT_REDACTION, &strict_snapshot),
                   WY_OK);
  const std::string strict_overlay_json = ReadDiagnosticBuffer(strict_snapshot);
  WY_TEST_CHECK(strict_overlay_json.find("\"debug_name\":\"[redacted]\"") != std::string::npos);
  const char* command =
      "{\"schema\":\"wenyi.debug.command\",\"schema_version\":1,\"id\":7,"
      "\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"overlay\"}";
  wy_buffer* command_response = nullptr;
  WY_TEST_CHECK_EQ(
      wy_context_debug_command_json(ctx, command, static_cast<uint32_t>(std::strlen(command)),
                                    &command_response),
      WY_OK);
  const std::string response_json = ReadDiagnosticBuffer(command_response);
  WY_TEST_CHECK(response_json.find("\"ok\":true") != std::string::npos);
  WY_TEST_CHECK(response_json.find("\"category\":\"overlay\"") != std::string::npos);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup1, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, bg_subscription), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, probe1_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, probe2_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, probe4_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, probe3_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, probe_inner_sub), WY_OK);
  wy_context_destroy(ctx);
}

wy_style OverlayTestAbsStyle(float x, float y, float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  SetStyleBox(&style, x, y, w, h);
  return style;
}

wy_style OverlayTestBoxStyle(float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

wy_component OverlayTestCreate(wy_context* ctx, uint32_t type, wy_component parent,
                               const wy_style* style) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  desc.style = style;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

wy_component OverlayTestCreatePopup(wy_context* ctx, wy_component parent, float w, float h,
                                    wy_component* content_out) {
  const wy_component popup = OverlayTestCreate(ctx, WY_TYPE_POPUP, parent, nullptr);
  const wy_style content_style = OverlayTestBoxStyle(w, h);
  const wy_component content = OverlayTestCreate(ctx, WY_TYPE_CONTAINER, popup, &content_style);
  if (content_out != nullptr) {
    *content_out = content;
  }
  return popup;
}

void TestCoreOverlayDestroyFocusRestore() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 360;
  config.height = 260;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_button = [&](wy_component parent, float x, float y, float w, float h) {
    const wy_style style = OverlayTestAbsStyle(x, y, w, h);
    return OverlayTestCreate(ctx, WY_TYPE_BUTTON, parent, &style);
  };
  auto make_popup_button = [&](wy_component content) {
    return make_button(content, 0.0f, 0.0f, 80.0f, 22.0f);
  };

  // Explicit return focus on a focused trapping Popup restores on destroy.
  const wy_component ret1 = make_button(root, 20.0f, 200.0f, 70.0f, 24.0f);
  wy_component content1 = 0;
  const wy_component popup1 = OverlayTestCreatePopup(ctx, root, 90.0f, 30.0f, &content1);
  const wy_component child1 = make_popup_button(content1);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup1, WY_PROP_RETURN_FOCUS, ret1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup1, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, ret1, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup1, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, child1);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, popup1), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, ret1);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, ret1, WY_PROP_FOCUSED), 1);

  // Fallback return focus restores when no explicit or captured target exists.
  const wy_component fallback = make_button(root, 110.0f, 200.0f, 70.0f, 24.0f);
  wy_component content2 = 0;
  const wy_component popup2 = OverlayTestCreatePopup(ctx, root, 90.0f, 30.0f, &content2);
  const wy_component child2 = make_popup_button(content2);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup2, WY_PROP_RETURN_FOCUS_FALLBACK, fallback),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  wenyi::FocusNode(ctx, 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, child2);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, popup2), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, fallback);

  // Auto-captured focus restores for a focused non-trapping Popup on destroy.
  const wy_component bg = make_button(root, 200.0f, 200.0f, 70.0f, 24.0f);
  wy_component content3 = 0;
  const wy_component popup3 = OverlayTestCreatePopup(ctx, root, 90.0f, 30.0f, &content3);
  const wy_component child3 = make_popup_button(content3);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bg, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup3, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, child3, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, child3);
  wy_value return_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, popup3, WY_PROP_RETURN_FOCUS, &return_value), WY_OK);
  WY_TEST_CHECK_EQ(return_value.kind, static_cast<uint32_t>(WY_VALUE_HANDLE));
  WY_TEST_CHECK_EQ(return_value.handle, bg);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, popup3), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, bg);

  // Auto-captured focus also restores when the destroyed layer was trapping.
  wy_component content4 = 0;
  const wy_component popup4 = OverlayTestCreatePopup(ctx, root, 90.0f, 30.0f, &content4);
  const wy_component child4 = make_popup_button(content4);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup4, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bg, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup4, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, child4);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, popup4), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, bg);

  // No valid restore candidate clears focus when the focused subtree is gone.
  wy_component content5 = 0;
  const wy_component popup5 = OverlayTestCreatePopup(ctx, root, 90.0f, 30.0f, &content5);
  const wy_component child5 = make_popup_button(content5);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup5, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  wenyi::FocusNode(ctx, 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup5, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, child5);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, popup5), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, 0u);
  wy_context_destroy(ctx);
}

void TestCoreTriggerCleanupAndFocusFallback() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 360;
  config.height = 260;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_button = [&](float x, float y, float w, float h) {
    const wy_style style = OverlayTestAbsStyle(x, y, w, h);
    return OverlayTestCreate(ctx, WY_TYPE_BUTTON, root, &style);
  };

  // Overlay destroy clears the reverse binding, clears expanded, and restores
  // focus through the captured trigger fallback.
  const wy_component trigger_overlay = make_button(20.0f, 20.0f, 80.0f, 24.0f);
  wy_component content = 0;
  const wy_component popup = OverlayTestCreatePopup(ctx, root, 100.0f, 40.0f, &content);
  const wy_style child_style = OverlayTestBoxStyle(80.0f, 22.0f);
  const wy_component child = OverlayTestCreate(ctx, WY_TYPE_BUTTON, content, &child_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup, WY_PROP_TRIGGER, trigger_overlay), WY_OK);
  wenyi::ComponentData* popup_data = wenyi::DataFor(ctx, popup);
  wenyi::ComponentData* trigger_data = wenyi::DataFor(ctx, trigger_overlay);
  WY_TEST_CHECK(popup_data != nullptr && popup_data->trigger == trigger_overlay);
  WY_TEST_CHECK(trigger_data != nullptr && trigger_data->trigger_overlay == popup);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, trigger_overlay, WY_ACTION_ACTIVATE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, child);
  popup_data = wenyi::DataFor(ctx, popup);
  trigger_data = wenyi::DataFor(ctx, trigger_overlay);
  WY_TEST_CHECK(popup_data != nullptr && popup_data->return_focus == 0 &&
                popup_data->captured_return_focus == trigger_overlay);
  WY_TEST_CHECK(trigger_data != nullptr && trigger_data->trigger_overlay == popup);
  const wenyi::Node* trigger_node = wenyi::FindNode(ctx, trigger_overlay);
  WY_TEST_CHECK(trigger_node != nullptr && (trigger_node->a11y_flags & WY_A11Y_EXPANDED) != 0);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, popup), WY_OK);
  trigger_data = wenyi::DataFor(ctx, trigger_overlay);
  trigger_node = wenyi::FindNode(ctx, trigger_overlay);
  WY_TEST_CHECK(trigger_data != nullptr && trigger_data->trigger_overlay == 0);
  WY_TEST_CHECK(trigger_node != nullptr && (trigger_node->a11y_flags & WY_A11Y_EXPANDED) == 0);
  WY_TEST_CHECK_EQ(ctx->focused, trigger_overlay);

  // Trigger destroy while open closes the overlay with reason 9 and leaves no
  // hanging overlay trigger handle.
  const wy_component trigger_open = make_button(120.0f, 20.0f, 80.0f, 24.0f);
  wy_component content2 = 0;
  const wy_component popup2 = OverlayTestCreatePopup(ctx, root, 100.0f, 40.0f, &content2);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup2, WY_PROP_TRIGGER, trigger_open), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, trigger_open, WY_ACTION_ACTIVATE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, trigger_open), WY_OK);
  popup_data = wenyi::DataFor(ctx, popup2);
  WY_TEST_CHECK(popup_data != nullptr && popup_data->trigger == 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_LAST_DISMISS_REASON),
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_TRIGGER_DESTROYED));

  // Trigger destroy while closed detaches without closing or dangling.
  const wy_component trigger_closed = make_button(220.0f, 20.0f, 80.0f, 24.0f);
  wy_component content3 = 0;
  const wy_component popup3 = OverlayTestCreatePopup(ctx, root, 100.0f, 40.0f, &content3);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup3, WY_PROP_TRIGGER, trigger_closed), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, trigger_closed), WY_OK);
  popup_data = wenyi::DataFor(ctx, popup3);
  WY_TEST_CHECK(popup_data != nullptr && popup_data->trigger == 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup3, WY_PROP_OPEN), 0);
  wy_context_destroy(ctx);
}

void TestCoreOverlayPointerReleaseAndScrollLock() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_button = [&](wy_component parent, float x, float y, float w, float h) {
    const wy_style style = OverlayTestAbsStyle(x, y, w, h);
    return OverlayTestCreate(ctx, WY_TYPE_BUTTON, parent, &style);
  };

  // B2: press inside a modal layer, release outside. No background dispatch,
  // no activation, and all core press/drag state is released.
  wy_component content = 0;
  const wy_component modal = OverlayTestCreatePopup(ctx, root, 200.0f, 180.0f, &content);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_MODAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_CLOSE_ON_BACKDROP, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  const wy_component button = make_button(content, 10.0f, 10.0f, 90.0f, 24.0f);
  OverlayEventProbe button_probe;
  wy_subscription button_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, button, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, ObserveOverlayEvent, &button_probe, &button_sub),
      WY_OK);
  wy_value point_args[2] = {wy_value_f64(40.0f), wy_value_f64(40.0f)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_OPEN_AT, point_args, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect modal_rect = wy_node_get_layout(ctx, modal);
  WY_TEST_CHECK(modal_rect.x > 10.0f && modal_rect.y > 10.0f);
  const float inside_x = modal_rect.x + 20.0f;
  const float inside_y = modal_rect.y + 20.0f;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, inside_x, inside_y, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 620.0f, 460.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 620.0f, 460.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(button_probe.activated, 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, button, WY_PROP_PRESSED), 0);
  WY_TEST_CHECK_EQ(ctx->app.components->pressed_component, 0u);
  WY_TEST_CHECK_EQ(ctx->app.components->pressed_node, 0u);
  WY_TEST_CHECK_EQ(ctx->app.components->pressed_pointer_id, -1);

  // B2: pressing inside a Range and releasing outside clears dragging/range state.
  const wy_style range_style = OverlayTestAbsStyle(10.0f, 50.0f, 160.0f, 24.0f);
  const wy_component range = OverlayTestCreate(ctx, WY_TYPE_RANGE, content, &range_style);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect range_rect = wy_node_get_layout(ctx, range);
  const float range_x = range_rect.x + range_rect.w * 0.5f;
  const float range_y = range_rect.y + range_rect.h * 0.5f;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, range_x, range_y, 1),
                   WY_OK);
  wenyi::ComponentData* range_data = wenyi::DataFor(ctx, range);
  WY_TEST_CHECK(range_data != nullptr && range_data->dragging);
  WY_TEST_CHECK(ctx->app.components->range_component != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 620.0f, 460.0f, 1), WY_OK);
  range_data = wenyi::DataFor(ctx, range);
  WY_TEST_CHECK(range_data != nullptr && !range_data->dragging);
  WY_TEST_CHECK_EQ(ctx->app.components->range_component, 0u);
  WY_TEST_CHECK_EQ(ctx->app.components->range_pointer_id, -1);

  // B2: press an internal scrollbar thumb inside the modal, release outside.
  const wy_style scroll_style = OverlayTestAbsStyle(10.0f, 90.0f, 120.0f, 60.0f);
  const wy_component scroll = OverlayTestCreate(ctx, WY_TYPE_SCROLL_AREA, content, &scroll_style);
  wy_style tall = {};
  wy_style_init(&tall, sizeof(tall));
  tall.width.kind = WY_LENGTH_PERCENT;
  tall.width.value = 100.0f;
  tall.height.kind = WY_LENGTH_PX;
  tall.height.value = 300.0f;
  tall.flex_shrink = 0.0f;
  OverlayTestCreate(ctx, WY_TYPE_CONTAINER, scroll, &tall);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wenyi::ComponentData* scroll_data = wenyi::DataFor(ctx, scroll);
  WY_TEST_CHECK(scroll_data != nullptr && scroll_data->scrollbar_thumb_node != 0);
  if (scroll_data != nullptr && scroll_data->scrollbar_thumb_node != 0) {
    const wenyi::Node* thumb = wenyi::FindNode(ctx, scroll_data->scrollbar_thumb_node);
    WY_TEST_CHECK(thumb != nullptr);
    if (thumb != nullptr) {
      const float thumb_x = thumb->layout.x + thumb->layout.w * 0.5f;
      const float thumb_y = thumb->layout.y + thumb->layout.h * 0.5f;
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, thumb_x, thumb_y, 1),
                       WY_OK);
      WY_TEST_CHECK(ctx->app.components->scrollbar_component == scroll);
      // Force a cancel target outside the modal layer; the barrier must still
      // run core scrollbar cleanup instead of leaving drag state stuck.
      ctx->hover_node = root;
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_CANCEL, 620.0f, 460.0f, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(ctx->app.components->scrollbar_component, 0u);
      WY_TEST_CHECK_EQ(GetI64ForTest(ctx, scroll, WY_PROP_OFFSET), 0);

      // Releasing a scrollbar drag outside the modal also runs cleanup.
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, thumb_x, thumb_y, 1),
                       WY_OK);
      WY_TEST_CHECK(ctx->app.components->scrollbar_component == scroll);
      WY_TEST_CHECK_EQ(
          wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, thumb_x, thumb_y + 12.0f, 1),
          WY_OK);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 620.0f, 460.0f, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(ctx->app.components->scrollbar_component, 0u);
      scroll_data = wenyi::DataFor(ctx, scroll);
      WY_TEST_CHECK(scroll_data != nullptr && !scroll_data->scrollbar_pressed);
    }
  }

  // B2: dragging a scrollable inside the modal and releasing outside clears
  // the active scroll gesture state.
  const wy_rect scroll_rect = wy_node_get_layout(ctx, scroll);
  const float scroll_x = scroll_rect.x + 30.0f;
  const float scroll_press_y = scroll_rect.y + 45.0f;
  const float scroll_move_y = scroll_rect.y + 10.0f;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, scroll_x,
                                                scroll_press_y, 1, WY_POINTER_TYPE_TOUCH, 9, 1.0f),
                   WY_OK);
  WY_TEST_CHECK(ctx->app.components->scroll_component == scroll);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_MOVE, scroll_x, scroll_move_y,
                                                1, WY_POINTER_TYPE_TOUCH, 9, 1.0f),
                   WY_OK);
  WY_TEST_CHECK(ctx->app.components->scroll_active);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, 620.0f, 460.0f, 1,
                                                WY_POINTER_TYPE_TOUCH, 9, 1.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(ctx->app.components->scroll_component, 0u);
  WY_TEST_CHECK(!ctx->app.components->scroll_active);

  // B2: a pointer cancel outside the modal clears pressed button state.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, inside_x, inside_y, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, button, WY_PROP_PRESSED), 1);
  ctx->hover_node = root;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_CANCEL, 620.0f, 460.0f, 1),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, button, WY_PROP_PRESSED), 0);
  WY_TEST_CHECK_EQ(ctx->app.components->pressed_component, 0u);
  WY_TEST_CHECK_EQ(ctx->app.components->pressed_pointer_id, -1);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  // M7: a scroll-lock-only non-modal/non-trapping Popup blocks background
  // touch scrolling and scrollbar dragging while preserving internal scrolling.
  const wy_style bg_scroll_style = OverlayTestAbsStyle(260.0f, 40.0f, 220.0f, 120.0f);
  const wy_component bg_scroll =
      OverlayTestCreate(ctx, WY_TYPE_SCROLL_AREA, root, &bg_scroll_style);
  OverlayTestCreate(ctx, WY_TYPE_CONTAINER, bg_scroll, &tall);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_component lock_content = 0;
  const wy_component lock_popup = OverlayTestCreatePopup(ctx, root, 100.0f, 50.0f, &lock_content);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, lock_popup, WY_PROP_SCROLL_LOCK, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, lock_popup, WY_PROP_CLOSE_ON_BACKDROP, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, lock_popup, WY_PROP_CLOSE_ON_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, lock_popup, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_rect bg_scroll_rect = wy_node_get_layout(ctx, bg_scroll);
  const float drag_x = bg_scroll_rect.x + 40.0f;
  const float drag_y = bg_scroll_rect.y + 40.0f;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, drag_x, drag_y, 1,
                                                WY_POINTER_TYPE_TOUCH, 7, 1.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_MOVE, drag_x, drag_y - 50.0f,
                                                1, WY_POINTER_TYPE_TOUCH, 7, 1.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, drag_x, drag_y - 50.0f, 1,
                                                WY_POINTER_TYPE_TOUCH, 7, 1.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetF64ForTest(ctx, bg_scroll, WY_PROP_OFFSET), 0.0);
  WY_TEST_CHECK_EQ(ctx->app.components->scroll_component, 0u);
  wenyi::ComponentData* bg_scroll_data = wenyi::DataFor(ctx, bg_scroll);
  WY_TEST_CHECK(bg_scroll_data != nullptr && bg_scroll_data->scrollbar_thumb_node != 0);
  if (bg_scroll_data != nullptr && bg_scroll_data->scrollbar_thumb_node != 0) {
    const wenyi::Node* thumb = wenyi::FindNode(ctx, bg_scroll_data->scrollbar_thumb_node);
    WY_TEST_CHECK(thumb != nullptr);
    if (thumb != nullptr) {
      const float tx = thumb->layout.x + thumb->layout.w * 0.5f;
      const float ty = thumb->layout.y + thumb->layout.h * 0.5f;
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, tx, ty, 1), WY_OK);
      WY_TEST_CHECK_EQ(ctx->app.components->scrollbar_component, 0u);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, tx, ty + 40.0f, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, tx, ty + 40.0f, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(GetF64ForTest(ctx, bg_scroll, WY_PROP_OFFSET), 0.0);
    }
  }
  // Wheel remains blocked on the locked background and works inside the layer.
  WY_TEST_CHECK_EQ(wy_context_inject_wheel(ctx, drag_x, drag_y, 0.0f, 50.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetF64ForTest(ctx, bg_scroll, WY_PROP_OFFSET), 0.0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, lock_popup, WY_ACTION_HIDE, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, button_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCoreOverlayInertBarriers() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 420;
  config.height = 280;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_style bg_style = OverlayTestAbsStyle(20.0f, 20.0f, 100.0f, 30.0f);
  const wy_component bg = OverlayTestCreate(ctx, WY_TYPE_BUTTON, root, &bg_style);
  OverlayEventProbe bg_probe;
  wy_subscription activation_sub = 0;
  wy_subscription raw_key_sub = 0;
  wy_subscription raw_enter_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, bg, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, ObserveOverlayEvent, &bg_probe, &activation_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, bg, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_KEY),
                                          WY_COMPONENT_EVENT_KEY_DOWN, ObserveOverlayEvent,
                                          &bg_probe, &raw_key_sub),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, bg, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_POINTER),
                             WY_COMPONENT_EVENT_POINTER_ENTER, ObserveOverlayEvent, &bg_probe,
                             &raw_enter_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(
      wy_node_on_event(ctx, bg, WY_EVENT_MASK(WY_EVENT_KEY_DOWN), CountNodeKeyEvent, &bg_probe),
      WY_OK);

  // Text-only Modal type 20 (title/message internal labels, no focusable child).
  const wy_style modal_style = OverlayTestAbsStyle(140.0f, 60.0f, 180.0f, 100.0f);
  const wy_component modal = OverlayTestCreate(ctx, WY_TYPE_MODAL, root, &modal_style);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, modal, WY_PROP_TITLE, "Text only", 9), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, modal, WY_PROP_MESSAGE, "No actions", 10), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bg, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, modal);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, bg, WY_PROP_FOCUSED), 0);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
  WY_TEST_CHECK_EQ(bg_probe.raw_key_down, 0);
  WY_TEST_CHECK_EQ(bg_probe.node_key_down, 0);
  WY_TEST_CHECK_EQ(bg_probe.activated, 0);

  // Defense in depth: a stale background focus target must not receive raw key
  // dispatch/default handling while a trapping layer is open.
  ctx->focused = bg;
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_SPACE, 0), WY_OK);
  WY_TEST_CHECK_EQ(bg_probe.raw_key_down, 0);
  WY_TEST_CHECK_EQ(bg_probe.node_key_down, 0);
  WY_TEST_CHECK_EQ(bg_probe.activated, 0);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, modal);
  WY_TEST_CHECK_EQ(bg_probe.raw_key_down, 0);
  WY_TEST_CHECK_EQ(bg_probe.node_key_down, 0);
  ctx->focused = bg;

  // A11y actions on inert background controls are ignored.
  WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, bg, WY_A11Y_ACTION_ACTIVATE, 0.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_a11y_action(ctx, bg, WY_A11Y_ACTION_FOCUS, 0.0f), WY_OK);
  WY_TEST_CHECK_EQ(bg_probe.activated, 0);
  WY_TEST_CHECK_EQ(ctx->focused, bg);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, modal);

  // Injected/replay pointer enter uses the filtered hover target.
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_ENTER, 60.0f, 35.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ctx->hover_node, 0u);
  WY_TEST_CHECK_EQ(bg_probe.raw_pointer_enter, 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, bg, WY_PROP_HOVERED), 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  // Once the barrier closes the same injected enter reaches the background.
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_ENTER, 60.0f, 35.0f, 0), WY_OK);
  WY_TEST_CHECK_EQ(ctx->hover_node, bg);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, bg, WY_PROP_HOVERED), 1);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, activation_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, raw_key_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, raw_enter_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCoreOverlayTimerVetoOneShot() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  // Notification timeout emits one dismiss request while vetoed, not one per tick.
  const wy_style notification_style = OverlayTestAbsStyle(80.0f, 30.0f, 160.0f, 48.0f);
  const wy_component notification =
      OverlayTestCreate(ctx, WY_TYPE_NOTIFICATION, root, &notification_style);
  OverlayEventProbe notification_probe;
  notification_probe.veto = true;
  wy_subscription notification_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, notification, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                             ObserveOverlayEvent, &notification_probe, &notification_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DURATION_MS, 10), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, notification, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  for (int frame = 0; frame < 4; ++frame) {
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.05), WY_OK);
  }
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, notification, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(notification_probe.dismiss_requested, 1);
  WY_TEST_CHECK_EQ(notification_probe.dismissed, 0);
  WY_TEST_CHECK_EQ(notification_probe.closed, 0);
  // Extending duration_ms while open re-arms the one-shot timeout latch.
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, notification, WY_PROP_DURATION_MS, 20), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.03), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, notification, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(notification_probe.dismiss_requested, 2);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.03), WY_OK);
  WY_TEST_CHECK_EQ(notification_probe.dismiss_requested, 2);

  // Tooltip anchor-leave auto-hide emits one request while vetoed, not per frame.
  const wy_style anchor_style = OverlayTestAbsStyle(30.0f, 180.0f, 80.0f, 24.0f);
  const wy_component anchor = OverlayTestCreate(ctx, WY_TYPE_BUTTON, root, &anchor_style);
  const wy_component tooltip = OverlayTestCreate(ctx, WY_TYPE_TOOLTIP, root, nullptr);
  OverlayEventProbe tooltip_probe;
  tooltip_probe.veto = true;
  wy_subscription tooltip_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, tooltip, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE), 0,
                             ObserveOverlayEvent, &tooltip_probe, &tooltip_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, "Hint", 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  for (int frame = 0; frame < 4; ++frame) {
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  }
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, tooltip, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(tooltip_probe.dismiss_requested, 1);
  WY_TEST_CHECK_EQ(tooltip_probe.dismissed, 0);
  WY_TEST_CHECK_EQ(tooltip_probe.closed, 0);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, notification_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, tooltip_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCoreOverlaySharedContextMenuAndMatchWidth() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 420;
  config.height = 320;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);

  // ContextMenu opens above a Popup by default, uses the shared property/action
  // surface, and its outside-pointer dismissal is vetoable and consumed.
  wy_component popup_content = 0;
  const wy_component popup = OverlayTestCreatePopup(ctx, root, 90.0f, 30.0f, &popup_content);
  const wy_style popup_button_style = OverlayTestAbsStyle(0.0f, 0.0f, 70.0f, 22.0f);
  OverlayTestCreate(ctx, WY_TYPE_BUTTON, popup_content, &popup_button_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_BACKDROP, 1), WY_OK);
  wy_value point_args[2] = {wy_value_f64(40.0f), wy_value_f64(40.0f)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_OPEN_AT, point_args, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);

  const wy_component menu = OverlayTestCreate(ctx, WY_TYPE_CONTEXT_MENU, root, nullptr);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, menu, WY_PROP_OVERLAY_Z, 85), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_CLOSE_ON_FOCUS_LOSS, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_SCROLL_LOCK, 1), WY_OK);
  wy_value z_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, menu, WY_PROP_OVERLAY_Z, &z_value), WY_OK);
  WY_TEST_CHECK_EQ(z_value.i64, 85);
  wy_value bool_value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, menu, WY_PROP_CLOSE_ON_FOCUS_LOSS, &bool_value), WY_OK);
  WY_TEST_CHECK_EQ(bool_value.u64, 1u);
  WY_TEST_CHECK_EQ(wy_component_get(ctx, menu, WY_PROP_SCROLL_LOCK, &bool_value), WY_OK);
  WY_TEST_CHECK_EQ(bool_value.u64, 1u);
  // Clear scroll/focus-loss policy for the ordering and veto assertions below.
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_SCROLL_LOCK, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, menu, WY_PROP_CLOSE_ON_FOCUS_LOSS, 0), WY_OK);
  OverlayEventProbe menu_probe;
  wy_subscription menu_sub = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, menu, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                          0, ObserveOverlayEvent, &menu_probe, &menu_sub),
                   WY_OK);
  wy_value menu_point[2] = {wy_value_f64(120.0f), wy_value_f64(90.0f)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, menu, WY_ACTION_OPEN_AT, menu_point, 2, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_overlay_layer menu_layer = {};
  WY_TEST_CHECK(QueryOverlayLayer(ctx, menu, &menu_layer));
  wy_overlay_layer popup_layer = {};
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup, &popup_layer));
  WY_TEST_CHECK_EQ(menu_layer.rank, 1);
  WY_TEST_CHECK_EQ(menu_layer.z_index, 85);
  WY_TEST_CHECK((menu_layer.flags & WY_OVERLAY_LAYER_FLAG_OPEN) != 0);
  WY_TEST_CHECK((menu_layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
  WY_TEST_CHECK((menu_layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_ESCAPE) != 0);
  WY_TEST_CHECK((menu_layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_OUTSIDE_POINTER) != 0);
  WY_TEST_CHECK((menu_layer.dismiss_policy & WY_OVERLAY_DISMISS_POLICY_ANCESTOR_CLOSE) != 0);
  WY_TEST_CHECK_EQ(popup_layer.rank, 0);
  WY_TEST_CHECK((popup_layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) == 0);

  menu_probe.veto = true;
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 400.0f, 300.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 400.0f, 300.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, menu, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(menu_probe.dismiss_requested, 1);
  WY_TEST_CHECK_EQ(menu_probe.request_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_OUTSIDE_POINTER));
  WY_TEST_CHECK(QueryOverlayLayer(ctx, menu, &menu_layer));
  WY_TEST_CHECK_EQ(menu_layer.rank, 1);
  menu_probe.veto = false;
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, menu, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_OPEN), 1);
  WY_TEST_CHECK_EQ(menu_probe.dismiss_reason,
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ESCAPE));
  WY_TEST_CHECK(QueryOverlayLayer(ctx, popup, &popup_layer));
  WY_TEST_CHECK_EQ(popup_layer.rank, 0);
  WY_TEST_CHECK((popup_layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, menu_sub), WY_OK);

  // Match-anchor-width uses the transformed anchor extent consistently for
  // layout width and the reported placement solution.
  wy_style scaled_anchor_style = OverlayTestAbsStyle(120.0f, 100.0f, 80.0f, 30.0f);
  scaled_anchor_style.transform[0] = 2.0f;
  const wy_component scaled_anchor =
      OverlayTestCreate(ctx, WY_TYPE_BUTTON, root, &scaled_anchor_style);
  wy_component scaled_content = 0;
  const wy_component scaled_popup =
      OverlayTestCreatePopup(ctx, root, 100.0f, 40.0f, &scaled_content);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, scaled_popup, WY_PROP_ANCHOR, scaled_anchor),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_set_i64(ctx, scaled_popup, WY_PROP_PLACEMENT, WY_POPUP_PLACEMENT_BOTTOM_START),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scaled_popup, WY_PROP_MATCH_ANCHOR_WIDTH, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scaled_popup, WY_ACTION_SHOW, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  wy_overlay_placement scaled_placement = {};
  WY_TEST_CHECK(QueryOverlayPlacement(ctx, scaled_popup, &scaled_placement));
  WY_TEST_CHECK((scaled_placement.flags & WY_OVERLAY_PLACEMENT_FLAG_MATCH_WIDTH) != 0);
  WY_TEST_CHECK(std::fabs(scaled_placement.anchor_rect.w - 160.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(scaled_placement.rect.w - 160.0f) < 0.1f);
  WY_TEST_CHECK(std::fabs(wy_node_get_layout(ctx, scaled_popup).w - scaled_placement.rect.w) <
                0.1f);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, scaled_popup, WY_ACTION_HIDE, nullptr, 0, nullptr),
                   WY_OK);

  // Explicit style changes while match width is active are preserved when the
  // mode is later disabled, both around a commit and before the next commit.
  const wy_style anchor2_style = OverlayTestAbsStyle(40.0f, 220.0f, 80.0f, 30.0f);
  const wy_component anchor2 = OverlayTestCreate(ctx, WY_TYPE_BUTTON, root, &anchor2_style);
  wy_component content2 = 0;
  const wy_component popup2 = OverlayTestCreatePopup(ctx, root, 100.0f, 40.0f, &content2);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup2, WY_PROP_ANCHOR, anchor2), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_MATCH_ANCHOR_WIDTH, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(std::fabs(wy_node_get_layout(ctx, popup2).w - 80.0f) < 0.1f);
  const wy_style explicit_width = OverlayTestBoxStyle(150.0f, 40.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, popup2, &explicit_width), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(std::fabs(wy_node_get_layout(ctx, popup2).w - 80.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_MATCH_ANCHOR_WIDTH, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(std::fabs(wy_node_get_layout(ctx, popup2).w - 150.0f) < 0.1f);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_HIDE, nullptr, 0, nullptr), WY_OK);

  wy_component content3 = 0;
  const wy_component popup3 = OverlayTestCreatePopup(ctx, root, 100.0f, 40.0f, &content3);
  WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup3, WY_PROP_ANCHOR, anchor2), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup3, WY_PROP_MATCH_ANCHOR_WIDTH, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup3, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  const wy_style explicit_width3 = OverlayTestBoxStyle(140.0f, 40.0f);
  WY_TEST_CHECK_EQ(wy_component_set_style(ctx, popup3, &explicit_width3), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup3, WY_PROP_MATCH_ANCHOR_WIDTH, 0), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK(std::fabs(wy_node_get_layout(ctx, popup3).w - 140.0f) < 0.1f);
  wy_context_destroy(ctx);
}

void TestCoreOverlayPolicyLayoutAndDiagnostics() {
  const auto make_context = []() {
    wy_config config = {};
    wy_config_init(&config);
    config.width = 420;
    config.height = 320;
    config.headless = 1;
    config.renderer = WY_RENDERER_SOFTWARE;
    return wy_context_create(&config);
  };

  // N2: WY_ACTION_DISMISS_REASON accepts only public reasons 1..5.
  {
    wy_context* ctx = make_context();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      wy_component content = 0;
      const wy_component popup = OverlayTestCreatePopup(ctx, root, 80.0f, 30.0f, &content);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      const int64_t invalid_reasons[] = {-1, 0, 6, 7, 8, 9};
      for (int64_t reason : invalid_reasons) {
        wy_value argument = wy_value_i64(reason);
        WY_TEST_CHECK_EQ(
            wy_component_invoke(ctx, popup, WY_ACTION_DISMISS_REASON, &argument, 1, nullptr),
            WY_ERR_INVALID_ARGUMENT);
        WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_OPEN), 1);
      }
      wy_value valid = wy_value_i64(WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS);
      WY_TEST_CHECK_EQ(
          wy_component_invoke(ctx, popup, WY_ACTION_DISMISS_REASON, &valid, 1, nullptr), WY_OK);
      WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_OPEN), 0);
      WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_LAST_DISMISS_REASON),
                       static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS));
      wy_context_destroy(ctx);
    }
  }

  // N3: cyclic match-anchor-width reflow exhausts the bounded retry and still
  // finalizes a valid layout with layout events emitted.
  {
    wy_context* ctx = make_context();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      wy_component content_a = 0;
      wy_component content_b = 0;
      const wy_component popup_a = OverlayTestCreatePopup(ctx, root, 40.0f, 30.0f, &content_a);
      const wy_component popup_b = OverlayTestCreatePopup(ctx, root, 80.0f, 30.0f, &content_b);
      WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup_a, WY_PROP_ANCHOR, popup_b), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, popup_b, WY_PROP_ANCHOR, popup_a), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_a, WY_PROP_MATCH_ANCHOR_WIDTH, 1), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup_b, WY_PROP_MATCH_ANCHOR_WIDTH, 1), WY_OK);
      OverlayEventProbe layout_probe;
      wy_subscription layout_sub = 0;
      WY_TEST_CHECK_EQ(
          wy_component_subscribe(ctx, popup_a, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE),
                                 WY_EVENT_LAYOUT_CHANGED, ObserveOverlayEvent, &layout_probe,
                                 &layout_sub),
          WY_OK);
      wy_scale_info scale_before = {};
      scale_before.struct_size = sizeof(scale_before);
      WY_TEST_CHECK_EQ(wy_context_get_scale_info(ctx, &scale_before), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup_a, WY_ACTION_SHOW, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup_b, WY_ACTION_SHOW, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK(ctx->layout_valid);
      WY_TEST_CHECK(!ctx->app.components->overlay_relayout_requested);
      wy_scale_info scale_after = {};
      scale_after.struct_size = sizeof(scale_after);
      WY_TEST_CHECK_EQ(wy_context_get_scale_info(ctx, &scale_after), WY_OK);
      WY_TEST_CHECK(scale_after.layout_passes > scale_before.layout_passes);
      WY_TEST_CHECK(scale_after.layout_passes <= scale_before.layout_passes + 4);
      WY_TEST_CHECK(layout_probe.layout_changed > 0);
      const wy_component cycle_popups[] = {popup_a, popup_b};
      wy_rect committed_layouts[2] = {};
      for (int index = 0; index < 2; ++index) {
        const wy_component popup = cycle_popups[index];
        const wy_rect layout = wy_node_get_layout(ctx, popup);
        committed_layouts[index] = layout;
        const wenyi::Node* node = wenyi::FindNode(ctx, popup);
        WY_TEST_CHECK(node != nullptr);
        if (node != nullptr) {
          WY_TEST_CHECK(node->style.width.kind == WY_LENGTH_PX);
          WY_TEST_CHECK(std::fabs(layout.w - node->style.width.value) < 0.1f);
        }
        wy_overlay_placement placement = {};
        WY_TEST_CHECK(QueryOverlayPlacement(ctx, popup, &placement));
        WY_TEST_CHECK(std::fabs(placement.rect.w - layout.w) < 0.1f);
      }
      // A following commit preserves the same consistent layout and style state.
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK(ctx->layout_valid);
      for (int index = 0; index < 2; ++index) {
        const wy_component popup = cycle_popups[index];
        const wy_rect layout = wy_node_get_layout(ctx, popup);
        WY_TEST_CHECK(std::fabs(layout.w - committed_layouts[index].w) < 0.1f);
        wy_overlay_placement placement = {};
        WY_TEST_CHECK(QueryOverlayPlacement(ctx, popup, &placement));
        WY_TEST_CHECK(std::fabs(placement.rect.w - layout.w) < 0.1f);
      }
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, layout_sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // N4: Modal Escape/backdrop keeps the canceled contract and reason storage.
  {
    wy_context* ctx = make_context();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      const wy_style modal_style = OverlayTestAbsStyle(120.0f, 80.0f, 160.0f, 90.0f);
      const wy_component modal = OverlayTestCreate(ctx, WY_TYPE_MODAL, root, &modal_style);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, modal, WY_PROP_CLOSE_ON_BACKDROP, 1), WY_OK);
      OverlayEventProbe probe;
      wy_subscription sub = 0;
      WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, modal,
                                              WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_LIFECYCLE) |
                                                  WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                                              0, ObserveOverlayEvent, &probe, &sub),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
      WY_TEST_CHECK_EQ(GetI64ForTest(ctx, modal, WY_PROP_OPEN), 0);
      WY_TEST_CHECK_EQ(probe.dismiss_requested, 1);
      WY_TEST_CHECK_EQ(probe.request_reason,
                       static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ESCAPE));
      WY_TEST_CHECK_EQ(probe.canceled, 1);
      WY_TEST_CHECK_EQ(probe.dismissed, 0);
      WY_TEST_CHECK_EQ(probe.closed, 1);
      WY_TEST_CHECK_EQ(GetI64ForTest(ctx, modal, WY_PROP_LAST_DISMISS_REASON),
                       static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ESCAPE));
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, modal, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 10.0f, 10.0f, 1),
                       WY_OK);
      WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 10.0f, 10.0f, 1), WY_OK);
      WY_TEST_CHECK_EQ(GetI64ForTest(ctx, modal, WY_PROP_OPEN), 0);
      WY_TEST_CHECK_EQ(probe.dismiss_requested, 2);
      WY_TEST_CHECK_EQ(probe.request_reason,
                       static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_OUTSIDE_POINTER));
      WY_TEST_CHECK_EQ(probe.canceled, 2);
      WY_TEST_CHECK_EQ(probe.dismissed, 0);
      WY_TEST_CHECK_EQ(probe.closed, 2);
      WY_TEST_CHECK_EQ(GetI64ForTest(ctx, modal, WY_PROP_LAST_DISMISS_REASON),
                       static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_OUTSIDE_POINTER));
      WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, sub), WY_OK);
      wy_context_destroy(ctx);
    }
  }

  // N1/NIT: topmost flag matches the diagnostic snapshot topmost layer even for
  // non-interactive overlay types; OverlayLayerInfo rejects non-overlay nodes.
  {
    wy_context* ctx = make_context();
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      const wy_component root = wy_context_root(ctx);
      wy_component popup_content = 0;
      const wy_component popup = OverlayTestCreatePopup(ctx, root, 80.0f, 30.0f, &popup_content);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
      const wy_style anchor_style = OverlayTestAbsStyle(40.0f, 40.0f, 60.0f, 24.0f);
      const wy_component anchor = OverlayTestCreate(ctx, WY_TYPE_BUTTON, root, &anchor_style);
      const wy_component tooltip = OverlayTestCreate(ctx, WY_TYPE_TOOLTIP, root, nullptr);
      WY_TEST_CHECK_EQ(wy_component_set_handle(ctx, tooltip, WY_PROP_ANCHOR, anchor), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_str(ctx, tooltip, WY_PROP_TEXT, "Top", 3), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, tooltip, WY_PROP_OVERLAY_Z, 500), WY_OK);
      WY_TEST_CHECK_EQ(wy_component_invoke(ctx, tooltip, WY_ACTION_SHOW, nullptr, 0, nullptr),
                       WY_OK);
      WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
      wy_overlay_layer tooltip_layer = {};
      WY_TEST_CHECK(QueryOverlayLayer(ctx, tooltip, &tooltip_layer));
      WY_TEST_CHECK((tooltip_layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) != 0);
      WY_TEST_CHECK_EQ(tooltip_layer.z_index, 500);
      wy_overlay_layer popup_layer = {};
      WY_TEST_CHECK(QueryOverlayLayer(ctx, popup, &popup_layer));
      WY_TEST_CHECK((popup_layer.flags & WY_OVERLAY_LAYER_FLAG_TOPMOST) == 0);
      wy_buffer* snapshot = nullptr;
      WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_OVERLAY, 0, &snapshot), WY_OK);
      const std::string overlay_json = ReadDiagnosticBuffer(snapshot);
      const std::string needle = "\"topmost\":" + std::to_string(tooltip);
      WY_TEST_CHECK(overlay_json.find(needle) != std::string::npos);

      const wy_style button_style = OverlayTestAbsStyle(200.0f, 40.0f, 60.0f, 24.0f);
      const wy_component button = OverlayTestCreate(ctx, WY_TYPE_BUTTON, root, &button_style);
      wy_overlay_layer rejected = {};
      WY_TEST_CHECK(!wenyi::OverlayLayerInfo(ctx, button, &rejected));
      wy_context_destroy(ctx);
    }
  }
}

void TestCoreOverlayStaleFocusRouting() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 420;
  config.height = 320;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  const wy_style bg_style = OverlayTestAbsStyle(20.0f, 20.0f, 100.0f, 30.0f);
  const wy_component bg = OverlayTestCreate(ctx, WY_TYPE_BUTTON, root, &bg_style);
  OverlayEventProbe bg_probe;
  wy_subscription activation_sub = 0;
  wy_subscription key_sub = 0;
  wy_subscription text_sub = 0;
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, bg, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                             WY_EVENT_ACTIVATED, ObserveOverlayEvent, &bg_probe, &activation_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_subscribe(ctx, bg, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_KEY),
                             WY_COMPONENT_EVENT_KEY_DOWN, ObserveOverlayEvent, &bg_probe, &key_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_subscribe(ctx, bg, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_INPUT_TEXT),
                                          0, ObserveOverlayEvent, &bg_probe, &text_sub),
                   WY_OK);

  wy_component popup_content = 0;
  const wy_component popup = OverlayTestCreatePopup(ctx, root, 140.0f, 60.0f, &popup_content);
  const wy_style child1_style = OverlayTestAbsStyle(0.0f, 0.0f, 110.0f, 22.0f);
  const wy_style child2_style = OverlayTestAbsStyle(0.0f, 26.0f, 110.0f, 22.0f);
  const wy_component child1 = OverlayTestCreate(ctx, WY_TYPE_BUTTON, popup_content, &child1_style);
  const wy_component child2 = OverlayTestCreate(ctx, WY_TYPE_BUTTON, popup_content, &child2_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);

  // Supported sequence: open a non-trapping Popup with background focus, then
  // enable focus_trap while open. Focus moves into the layer and Escape closes
  // according to close_on_escape.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bg, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, bg);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup, WY_PROP_FOCUS_TRAP, 1), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, child1);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_LAST_DISMISS_REASON),
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ESCAPE));
  WY_TEST_CHECK_EQ(bg_probe.raw_key_down, 0);
  WY_TEST_CHECK_EQ(bg_probe.activated, 0);

  // Stale background focus under an already trapping layer: Escape still
  // closes the top layer without dispatching raw background keys.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, child1);
  ctx->focused = bg;
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(bg_probe.raw_key_down, 0);

  // Stale background focus + Tab moves focus into/within the trap.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, child1);
  ctx->focused = bg;
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, child1);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, child2, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, child2);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, child1);
  WY_TEST_CHECK_EQ(bg_probe.raw_key_down, 0);

  // Raw text/IME events must not dispatch to a stale inert background focus.
  ctx->focused = bg;
  const char* candidates[] = {"abc"};
  WY_TEST_CHECK_EQ(wy_context_inject_text(ctx, "abc", 3), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text_editing(ctx, "a", 1, 0, 0, 0, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_text_candidates(ctx, candidates, 1, 0), WY_OK);
  WY_TEST_CHECK_EQ(bg_probe.raw_text_input, 0);
  WY_TEST_CHECK_EQ(bg_probe.raw_text_editing, 0);
  WY_TEST_CHECK_EQ(bg_probe.raw_text_candidates, 0);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup, WY_PROP_OPEN), 0);

  // Enabling modal while open also moves focus into the new trapping layer.
  wy_component popup2_content = 0;
  const wy_component popup2 = OverlayTestCreatePopup(ctx, root, 110.0f, 40.0f, &popup2_content);
  const wy_style child3_style = OverlayTestAbsStyle(0.0f, 0.0f, 90.0f, 22.0f);
  const wy_component child3 = OverlayTestCreate(ctx, WY_TYPE_BUTTON, popup2_content, &child3_style);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_CLOSE_ON_ESCAPE, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, bg, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, popup2, WY_ACTION_SHOW, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0);
  WY_TEST_CHECK_EQ(ctx->focused, bg);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, popup2, WY_PROP_MODAL, 1), WY_OK);
  WY_TEST_CHECK_EQ(ctx->focused, child3);
  WY_TEST_CHECK_EQ(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_OPEN), 0);
  WY_TEST_CHECK_EQ(GetI64ForTest(ctx, popup2, WY_PROP_LAST_DISMISS_REASON),
                   static_cast<int64_t>(WY_OVERLAY_DISMISS_REASON_ESCAPE));

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, activation_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, key_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, text_sub), WY_OK);
  wy_context_destroy(ctx);
}

void TestCoreCompositeFocusAndSelection() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 420;
  config.height = 280;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto make_style = [](bool hidden) {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    style.width.kind = WY_LENGTH_PX;
    style.width.value = 80.0f;
    style.height.kind = WY_LENGTH_PX;
    style.height.value = 24.0f;
    if (hidden) {
      style.display = WY_DISPLAY_NONE;
    }
    return style;
  };
  auto make_item = [&](wy_component parent, const char* label, bool hidden = false) {
    const wy_style style = make_style(hidden);
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_BUTTON;
    desc.parent = parent;
    desc.style = &style;
    wy_component item = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &item), WY_OK);
    WY_TEST_CHECK_EQ(wy_component_set_str(ctx, item, WY_PROP_LABEL, label,
                                          static_cast<uint32_t>(std::strlen(label))),
                     WY_OK);
    return item;
  };
  auto send_key = [&](wy_node focused, int32_t key, uint32_t modifiers, double timestamp) {
    wenyi::DebugEvent event;
    event.type = WY_EVENT_KEY_DOWN;
    event.key = key;
    event.modifiers = modifiers;
    event.timestamp = timestamp;
    return wenyi::CompositeHandleKeyEvent(ctx, event, focused);
  };
  auto active_index = [&](wy_component scope) { return wenyi::CompositeActiveIndex(ctx, scope); };

  const wy_component scope = OverlayTestCreate(ctx, WY_TYPE_FOCUS_SCOPE, root, nullptr);
  const wy_component alpha = make_item(scope, "Alpha");
  const wy_component beta = make_item(scope, "Beta");
  const wy_component alpine = make_item(scope, "Alpine");
  const wy_component gamma = make_item(scope, "Gamma", true);
  WY_TEST_CHECK(alpha != 0 && alpine != 0);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_ORIENTATION,
                                        WY_COMPOSITE_ORIENTATION_HORIZONTAL),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_LOOP, 0), WY_OK);
  wenyi::FocusNode(ctx, alpha);
  wenyi::ComponentData* scope_data = wenyi::DataFor(ctx, scope);
  WY_TEST_CHECK(scope_data != nullptr);
  if (scope_data == nullptr) {
    wy_context_destroy(ctx);
    return;
  }
  WY_TEST_CHECK_EQ(active_index(scope), 0);

  // Orientation fall-through, clamp, and RTL horizontal mapping.
  WY_TEST_CHECK(!send_key(ctx->focused, WY_KEY_UP, 0, 0.0));
  WY_TEST_CHECK_EQ(active_index(scope), 0);
  WY_TEST_CHECK(send_key(ctx->focused, WY_KEY_LEFT, 0, 0.0));
  WY_TEST_CHECK_EQ(active_index(scope), 0);
  WY_TEST_CHECK(send_key(ctx->focused, WY_KEY_RIGHT, 0, 0.0));
  WY_TEST_CHECK_EQ(active_index(scope), 1);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_RTL, 1), WY_OK);
  WY_TEST_CHECK(send_key(ctx->focused, WY_KEY_RIGHT, 0, 0.0));
  WY_TEST_CHECK_EQ(active_index(scope), 0);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, scope, WY_PROP_COMPOSITE_RTL, 0), WY_OK);

  // Typeahead timestamp timeout: without the >500 ms reset the final 'p' would
  // continue the buffered "al" prefix and jump to Alpine.
  wenyi::FocusNode(ctx, alpha);
  scope_data = wenyi::DataFor(ctx, scope);
  WY_TEST_CHECK(scope_data != nullptr);
  scope_data->composite_typeahead_text.clear();
  scope_data->composite_typeahead_timestamp = 0.0;
  WY_TEST_CHECK(send_key(ctx->focused, 'a', 0, 10.0));
  WY_TEST_CHECK_EQ(active_index(scope), 2);
  WY_TEST_CHECK(send_key(ctx->focused, 'l', 0, 10.2));
  WY_TEST_CHECK_EQ(active_index(scope), 0);
  WY_TEST_CHECK(send_key(ctx->focused, 'p', 0, 11.0));
  WY_TEST_CHECK_EQ(active_index(scope), 0);
  // Spaces on a focused Button fall through to standard activation, not typeahead.
  WY_TEST_CHECK(!send_key(ctx->focused, WY_KEY_SPACE, 0, 11.1));

  // Selection key anchor and destroy/subtree cleanup leave no stale handles.
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, scope, WY_PROP_COMPOSITE_SELECTION_MODE,
                                        WY_COMPOSITE_SELECTION_RANGE),
                   WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SELECT_ALL, nullptr, 0, nullptr), WY_OK);
  scope_data = wenyi::DataFor(ctx, scope);
  WY_TEST_CHECK(scope_data != nullptr);
  WY_TEST_CHECK(std::find(scope_data->composite_selected_keys.begin(),
                          scope_data->composite_selected_keys.end(),
                          0u) == scope_data->composite_selected_keys.end());
  WY_TEST_CHECK_EQ(scope_data->composite_selected_keys.size(), 3u);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, beta), WY_OK);
  scope_data = wenyi::DataFor(ctx, scope);
  WY_TEST_CHECK(scope_data != nullptr);
  WY_TEST_CHECK(std::find(scope_data->composite_items.begin(), scope_data->composite_items.end(),
                          beta) == scope_data->composite_items.end());
  WY_TEST_CHECK_EQ(active_index(scope), 0);
  WY_TEST_CHECK_EQ(scope_data->composite_selected_keys.size(), 2u);

  const wy_component container = OverlayTestCreate(ctx, WY_TYPE_CONTAINER, scope, nullptr);
  const wy_component nested0 = make_item(container, "Nested0");
  const wy_component nested1 = make_item(container, "Nested1");
  wy_value key_arg = wy_value_u64(7001);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, nested0, WY_PROP_COMPOSITE_ITEM_KEY, &key_arg), WY_OK);
  key_arg = wy_value_u64(7002);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, nested1, WY_PROP_COMPOSITE_ITEM_KEY, &key_arg), WY_OK);
  WY_TEST_CHECK_EQ(active_index(scope), 0);
  wy_value active_arg = wy_value_i64(3);
  WY_TEST_CHECK_EQ(
      wy_component_invoke(ctx, scope, WY_ACTION_COMPOSITE_SET_ACTIVE, &active_arg, 1, nullptr),
      WY_OK);
  WY_TEST_CHECK_EQ(active_index(scope), 3);
  scope_data = wenyi::DataFor(ctx, scope);
  WY_TEST_CHECK(scope_data != nullptr);
  WY_TEST_CHECK_EQ(scope_data->composite_active_key, 7001u);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, container), WY_OK);
  scope_data = wenyi::DataFor(ctx, scope);
  WY_TEST_CHECK(scope_data != nullptr);
  WY_TEST_CHECK(std::find(scope_data->composite_items.begin(), scope_data->composite_items.end(),
                          nested0) == scope_data->composite_items.end());
  WY_TEST_CHECK(std::find(scope_data->composite_items.begin(), scope_data->composite_items.end(),
                          nested1) == scope_data->composite_items.end());
  WY_TEST_CHECK(scope_data->composite_active_key != 0u);
  WY_TEST_CHECK_EQ(scope_data->composite_selected_keys.size(), 2u);
  WY_TEST_CHECK_EQ(active_index(scope), 1);

  (void)gamma;
  wy_context_destroy(ctx);
}

#include "test_text_layout.inc"

}  // namespace

int main() {
  TestConfigAndStyleDefaults();
  TestTreeAndCommit();
  TestCanvasShapeDamageBounds();
  TestBoxModelLayout();
  TestRowLayout();
  TestPercentAndContentBox();
  TestFlexGrow();
  TestJustifyAndStretch();
  TestShrinkAndLimits();
  TestFlexNoShrinkSibling();
  TestAlignSelfIntrinsicWidth();
  TestMinWidth();
  TestDisplayNone();
  TestSdl3DialogFilterPattern();
  TestAbsoluteLayout();
  TestRelativeOffset();
  TestSoftwareCapture();
  TestSoftwareCaptureReuse();
  TestSoftwareCaptureTileBufferReuse();
  TestSoftwareRoundedClipCapture();
  TestSoftwareCaptureHeldBufferOrdering();
  TestSoftwareDebugOverlayCaptureReuse();
  TestSnapshotZOrderAndReuse();
  TestSoftwareCanvasCapture();
  TestCanvasRecording();
  TestConfigValidation();
  TestResourceValidation();
  TestStyleValidation();
  TestRoundedRectCapture();
  TestCanvasGradient();
  TestCanvasClip();
  TestCanvasTransformAndOpacity();
  TestCanvasImageAndBlend();
  TestImageNode();
  TestNodeOpacityTransformAndShadow();
  TestCanvasDashAndBlur();
  TestCanvasEllipseAndSaveRestore();
  TestRadialGradientAndNinePatch();
  TestTextCapture();
  TestUnicodeFontFallback();
  TestAntialiasDefault();
  TestContentScale();
  TestContextResizeAndLetterbox();
  TestRetainedSettersInvalidateOnlyWhatChanged();
  TestDebugEventsAndFlags();
  TestPointerInjectionEx();
  TestEventHookReentrancy();
  TestDebugArtifacts();
  TestTextIntrinsicLayout();
  TestDefaultButtonVisualDefaults();
  TestFontResources();
  TestFontContentSharing();
  TestTextInputCaretAndSelection();
  TestInputCaretBlink();
  TestListInitialMaterialization();
  TestListRowTemplates();
  TestInputHorizontalScroll();
  TestTextAreaVerticalScrollAndSelection();
  TestCoreScrollableAndTextAreaRegressions();
  TestCoreModalViewportCentering();
  TestCoreOverlayPlacement();
  TestCoreRangePointerInteraction();
  TestCoreFocusStatePrecedence();
  TestCoreTransformedSubtreeGeometry();
  TestCoreScrollAreaWheelAndThumbDrag();
  TestCoreContainerExplicitDisplay();
  TestCoreProgressBarAxisGeometry();
  TestCorePaintOnlyProgressLayout();
  TestCoreCleanForceCommitReuse();
  TestCorePurePixelResizeRebuildsSnapshot();
  TestCoreDirtyFallbackAndDamageCoalescing();
  TestCoreUnifiedScrollbarDefaults();
  TestCoreHorizontalScrollArea();
  TestCoreAnimationKeepsWindowFrameRequestsAlive();
  TestCorePresenceIdleAndPaintOnlyFrames();
  TestCoreFocusedInputPresenceCaretFrameNeed();
  TestCoreSlotA11yCleanupAndReentrancy();
  TestOverlayPlacementMath();
  TestCoreOverlayLayerMechanism();
  TestCoreOverlayDestroyFocusRestore();
  TestCoreTriggerCleanupAndFocusFallback();
  TestCoreOverlayPointerReleaseAndScrollLock();
  TestCoreOverlayInertBarriers();
  TestCoreOverlayTimerVetoOneShot();
  TestCoreOverlaySharedContextMenuAndMatchWidth();
  TestCoreOverlayPolicyLayoutAndDiagnostics();
  TestCoreOverlayStaleFocusRouting();
  TestCoreCompositeFocusAndSelection();
  TestMobileRootInsetsAndFocusedEditorReveal();
  TestCoreScrollPaintOnlyAndTouchFling();
  TestChoiceIndicatorVisuals();
  RunTextLayoutTests();
  TestAccessibilityDump();
  TestTileSparseCoverage();
  TestAmbientShadowDamage();
  TestTileDamageAndCache();
  TestSoftwareCommandDamage();
  TestCppWrapper();
  if (wenyi_test::Failures() != 0) {
    return 1;
  }
  return 0;
}
