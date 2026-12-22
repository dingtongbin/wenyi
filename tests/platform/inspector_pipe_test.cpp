// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Live JSON-lines inspector transport test. The context opens a Windows named
// pipe when WENYI_INSPECTOR_PIPE is set; this test connects, sends commands and
// verifies the responses on the UI thread.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "wenyi/wenyi.h"

namespace {

bool PumpCommand(wy_context* ctx, HANDLE pipe, const char* command, std::string* response) {
  DWORD written = 0;
  if (!WriteFile(pipe, command, static_cast<DWORD>(std::strlen(command)), &written, nullptr)) {
    return false;
  }
  const DWORD deadline = GetTickCount() + 2000;
  while (GetTickCount() < deadline) {
    wy_context_poll_events(ctx);
    DWORD available = 0;
    if (PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) != 0 && available > 0) {
      char buffer[4096];
      DWORD bytes = 0;
      const DWORD to_read =
          available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
      if (!ReadFile(pipe, buffer, to_read, &bytes, nullptr)) {
        return false;
      }
      response->append(buffer, bytes);
      if (response->find('\n') != std::string::npos) {
        return true;
      }
    }
    Sleep(5);
  }
  return false;
}

}  // namespace

int main() {
#if !defined(_WIN32)
  return 77;
#else
  char name[128] = {};
  std::snprintf(name, sizeof(name), "wenyi-inspector-test-%lu",
                static_cast<unsigned long>(GetCurrentProcessId()));
  _putenv_s("WENYI_INSPECTOR_PIPE", name);

  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    _putenv_s("WENYI_INSPECTOR_PIPE", "");
    return 1;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 20, 40, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 64.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 32.0f;
  box_style.background = wy_color{220, 60, 40, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);
  wy_context_commit(ctx, WY_COMMIT_FORCE);

  const std::string path = std::string("\\\\.\\pipe\\") + name;
  HANDLE pipe = INVALID_HANDLE_VALUE;
  for (int attempt = 0; attempt < 100 && pipe == INVALID_HANDLE_VALUE; ++attempt) {
    pipe = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
                       nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
      Sleep(10);
    }
  }
  if (pipe == INVALID_HANDLE_VALUE) {
    std::fprintf(stderr, "inspector pipe connect failed: %lu\n",
                 static_cast<unsigned long>(GetLastError()));
    wy_context_destroy(ctx);
    _putenv_s("WENYI_INSPECTOR_PIPE", "");
    return 1;
  }

  std::string tree;
  std::string stats;
  std::string quit;
  bool ok = PumpCommand(ctx, pipe, "tree\n", &tree) && tree.find("\"nodes\"") != std::string::npos;
  ok = ok && PumpCommand(ctx, pipe, "stats\n", &stats) &&
       stats.find("\"frame\"") != std::string::npos;
  ok = ok && PumpCommand(ctx, pipe, "quit\n", &quit) &&
       quit.find("\"ok\":true") != std::string::npos;

  CloseHandle(pipe);
  wy_context_destroy(ctx);
  _putenv_s("WENYI_INSPECTOR_PIPE", "");
  if (!ok) {
    std::fprintf(stderr, "inspector pipe failed: tree=%s stats=%s quit=%s\n", tree.c_str(),
                 stats.c_str(), quit.c_str());
    return 1;
  }
  std::printf("inspector pipe ok: tree_bytes=%zu stats=%s", tree.size(), stats.c_str());
  return 0;
#endif
}
