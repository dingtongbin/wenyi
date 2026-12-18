// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Shared-library regression smoke: a GPU context must be able to close and the
// host process must exit normally. On Windows a DLL must not run SDL GPU
// teardown from a CRT atexit handler during DLL_PROCESS_DETACH while the loader
// lock is held; Go and other non-CRT hosts exit through ExitProcess and would
// otherwise fail-fast after App.Close.
#include <cstdio>

#include "wenyi/wenyi.h"

int main() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 160;
  config.height = 120;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  wy_context* ctx = nullptr;
  const wy_status status = wy_context_create_ex(&config, &ctx);
  if (status != WY_OK || ctx == nullptr) {
    // No GPU adapter in this environment: keep the test opt-in/skippable.
    return 77;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_context_destroy(ctx);
  std::printf("shared GPU context created, committed and destroyed cleanly\n");
  return 0;
}
