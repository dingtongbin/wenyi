// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "test_harness.h"
#include "wenyi/wenyi.h"

namespace {

wy_context* CreateWithColorSpace(int32_t color_space, wy_status expected) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 32;
  config.height = 24;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.output_color_space = color_space;
  wy_context* ctx = nullptr;
  const wy_status status = wy_context_create_ex(&config, &ctx);
  WY_TEST_CHECK_EQ(status, expected);
  return ctx;
}

}  // namespace

int main() {
  wy_config config = {};
  wy_config_init(&config);
  WY_TEST_CHECK_EQ(config.output_color_space, WY_OUTPUT_COLOR_SPACE_AUTO);

  {
    wy_context* ctx = CreateWithColorSpace(99, WY_ERR_INVALID_ARGUMENT);
    WY_TEST_CHECK(ctx == nullptr);
  }

  {
    wy_context* ctx = CreateWithColorSpace(WY_OUTPUT_COLOR_SPACE_SDR_SRGB, WY_OK);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      wy_info info = {};
      WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
      WY_TEST_CHECK_EQ(info.output_color_space, WY_OUTPUT_COLOR_SPACE_SDR_SRGB);
      WY_TEST_CHECK_EQ(info.hdr, 0);
      WY_TEST_CHECK_EQ(info.capabilities & WY_RENDER_CAP_HDR10, 0u);
      wy_context_destroy(ctx);
    }
  }

  const int32_t requested[] = {
      WY_OUTPUT_COLOR_SPACE_DISPLAY_P3,
      WY_OUTPUT_COLOR_SPACE_HDR10_PQ,
      WY_OUTPUT_COLOR_SPACE_HDR10_HLG,
  };
  for (int32_t space : requested) {
    wy_context* ctx = CreateWithColorSpace(space, WY_OK);
    WY_TEST_CHECK(ctx != nullptr);
    if (ctx != nullptr) {
      wy_info info = {};
      WY_TEST_CHECK(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK);
      WY_TEST_CHECK_EQ(info.output_color_space, space);
      // No surface is attached in a headless context, so HDR is not active.
      WY_TEST_CHECK_EQ(info.hdr, 0);
      WY_TEST_CHECK_EQ(info.capabilities & WY_RENDER_CAP_HDR10, 0u);
      wy_context_destroy(ctx);
    }
  }

  return wenyi_test::Failures() == 0 ? 0 : 1;
}
