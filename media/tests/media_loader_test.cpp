// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Default media-core discovery test: no WENYI_MEDIA_CORE override is set and
// the test-only fixture is copied next to this executable under the platform
// default library name. Verifies executable-directory discovery on Windows and
// POSIX (and the bare-soname path used on Android/macOS/non-Windows loaders).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

void UnsetCoreOverride() {
#if defined(_WIN32)
  _putenv_s("WENYI_MEDIA_CORE", "");
#else
  unsetenv("WENYI_MEDIA_CORE");
#endif
}

wy_context* MakeContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_style AbsoluteStyle(float x, float y, float w, float h) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

std::string GetString(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_STR));
  if (value.str.data == nullptr || value.str.len == 0) {
    return std::string();
  }
  return std::string(value.str.data, value.str.len);
}

bool GetBool(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_BOOL));
  return value.u64 != 0;
}

int64_t GetI64(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  WY_TEST_CHECK(value.kind == WY_VALUE_I64 || value.kind == WY_VALUE_U64);
  return value.kind == WY_VALUE_I64 ? value.i64 : static_cast<int64_t>(value.u64);
}

}  // namespace

int main() {
  UnsetCoreOverride();
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    std::fprintf(stderr, "media loader tests: context create failed\n");
    return 1;
  }
  const wy_style style = AbsoluteStyle(0.0f, 0.0f, 320.0f, 200.0f);
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_MEDIA_VIEW;
  desc.parent = wy_context_root(ctx);
  desc.style = &style;
  wy_component view = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &view), WY_OK);
  WY_TEST_CHECK(view != 0);
  if (view != 0) {
    WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_MEDIA_BACKEND_AVAILABLE), true);
    WY_TEST_CHECK(GetString(ctx, view, WY_PROP_MEDIA_BACKEND_NAME) == "wenyi-media-test-core");
    WY_TEST_CHECK_EQ(wy_component_media_set_source(ctx, view, "test:video", 10), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PAUSED);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_DURATION_MS), 4000);
    WY_TEST_CHECK_EQ(wy_component_media_play(ctx, view), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_STATE), WY_MEDIA_STATE_PLAYING);
    WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.1), WY_OK);
    WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MEDIA_POSITION_MS), 100);
    WY_TEST_CHECK_EQ(wy_component_destroy(ctx, view), WY_OK);
  }
  wy_context_destroy(ctx);
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "media loader tests failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf("media loader tests ok: default library discovery and playback\n");
  return 0;
}
