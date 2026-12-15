// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// End-to-end inspector flow: one wenyi context hosts the JSON-lines server and
// a PipeClient drives it. The same client is used by the live GUI frontend. The
// optional window step launches examples/inspector against this context so the
// GUI window and its render path are covered, not only the protocol.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "inspector_client.h"
#include "wenyi/wenyi.h"

namespace {

void Pump(void* user) { wy_context_poll_events(static_cast<wy_context*>(user)); }

bool Send(wy_context* ctx, wenyi::inspector::PipeClient& client, const std::string& command,
          std::string* response) {
  response->clear();
  return client.Request(command, response, 2000, &Pump, ctx);
}

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

std::string TempPath(const char* suffix) {
  char directory[MAX_PATH] = {};
  const DWORD length = GetTempPathA(MAX_PATH, directory);
  if (length == 0 || length >= MAX_PATH) {
    return std::string();
  }
  char name[128] = {};
  std::snprintf(name, sizeof(name), "wenyi-inspector-%lu-%s",
                static_cast<unsigned long>(GetCurrentProcessId()), suffix);
  return std::string(directory) + name;
}

bool BmpHasContent(const std::string& path, size_t* size_out) {
  FILE* file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    return false;
  }
  std::fseek(file, 0, SEEK_END);
  const long length = std::ftell(file);
  std::fseek(file, 0, SEEK_SET);
  unsigned char header[54] = {};
  const size_t read = std::fread(header, 1, sizeof(header), file);
  bool content = false;
  if (read == sizeof(header) && header[0] == 'B' && header[1] == 'M' && length > 54) {
    const size_t offset = static_cast<size_t>(header[10]) | (static_cast<size_t>(header[11]) << 8) |
                          (static_cast<size_t>(header[12]) << 16) |
                          (static_cast<size_t>(header[13]) << 24);
    if (offset < static_cast<size_t>(length)) {
      std::fseek(file, static_cast<long>(offset), SEEK_SET);
      size_t non_zero = 0;
      int value = 0;
      while ((value = std::fgetc(file)) != EOF && non_zero < 64) {
        if (value != 0) {
          ++non_zero;
        }
      }
      content = non_zero > 0;
    }
  }
  std::fclose(file);
  if (size_out != nullptr) {
    *size_out = length > 0 ? static_cast<size_t>(length) : 0;
  }
  return content;
}

// Runs the GUI frontend in --smoke mode against this context. Returns 0 on a
// rendered window, 77 when the host has no display or the GUI is not built.
int RunGuiSmoke(wy_context* ctx, const std::string& pipe_name, const std::string& bmp_path,
                const char* graphical_view, size_t* bmp_bytes) {
#if defined(WY_INSPECTOR_GUI_PATH)
  const char* executable = WY_INSPECTOR_GUI_PATH;
  if (GetFileAttributesA(executable) == INVALID_FILE_ATTRIBUTES) {
    return 77;
  }
  DeleteFileA(bmp_path.c_str());
  std::string command = "\"" + std::string(executable) + "\" --pipe \"" + pipe_name +
                        "\" --smoke \"" + bmp_path + "\" --graphical-view " +
                        graphical_view;
  STARTUPINFOA startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process = {};
  if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                      &startup, &process)) {
    std::fprintf(stderr, "inspector gui launch failed: %lu\n",
                 static_cast<unsigned long>(GetLastError()));
    return 1;
  }
  const DWORD deadline = GetTickCount() + 20000;
  DWORD wait = WAIT_TIMEOUT;
  while (GetTickCount() < deadline) {
    wy_context_poll_events(ctx);
    wait = WaitForSingleObject(process.hProcess, 10);
    if (wait == WAIT_OBJECT_0) {
      break;
    }
    Sleep(5);
  }
  DWORD exit_code = 1;
  if (wait != WAIT_OBJECT_0) {
    TerminateProcess(process.hProcess, 1);
    WaitForSingleObject(process.hProcess, 1000);
  }
  GetExitCodeProcess(process.hProcess, &exit_code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (exit_code == 77) {
    return 77;
  }
  if (exit_code != 0) {
    std::fprintf(stderr, "inspector gui exited with %lu\n", static_cast<unsigned long>(exit_code));
    return 1;
  }
  if (!BmpHasContent(bmp_path, bmp_bytes)) {
    std::fprintf(stderr, "inspector gui did not write a non-blank capture\n");
    return 1;
  }
  return 0;
#else
  (void)ctx;
  (void)pipe_name;
  (void)bmp_path;
  (void)graphical_view;
  (void)bmp_bytes;
  return 77;
#endif
}

bool BmpHasColorInRegion(const std::string& path, uint8_t r, uint8_t g, uint8_t b,
                         int32_t y_min, int32_t y_max) {
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) {
    return false;
  }
  const std::string bytes((std::istreambuf_iterator<char>(file)),
                          std::istreambuf_iterator<char>());
  if (bytes.size() < 54 || bytes[0] != 'B' || bytes[1] != 'M') {
    return false;
  }
  auto u16 = [&](size_t offset) {
    return static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset])) |
           (static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + 1])) << 8);
  };
  auto u32 = [&](size_t offset) {
    return static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset])) |
           (static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + 1])) << 8) |
           (static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + 2])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + 3])) << 24);
  };
  const uint32_t pixel_offset = u32(10);
  const int32_t width = static_cast<int32_t>(u32(18));
  const int32_t height = static_cast<int32_t>(u32(22));
  const uint32_t bpp = u16(28);
  if (width <= 0 || height <= 0 || bpp != 32 ||
      pixel_offset + static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4u >
          bytes.size()) {
    return false;
  }
  const int32_t y0 = std::max(0, y_min);
  const int32_t y1 = std::min(height - 1, y_max);
  for (int32_t y = y0; y <= y1; ++y) {
    const uint32_t row = static_cast<uint32_t>(height - 1 - y);
    for (int32_t x = 0; x < width; ++x) {
      const size_t at = pixel_offset + (static_cast<size_t>(row) * width + x) * 4u;
      if (static_cast<unsigned char>(bytes[at + 2]) == r &&
          static_cast<unsigned char>(bytes[at + 1]) == g &&
          static_cast<unsigned char>(bytes[at]) == b) {
        return true;
      }
    }
  }
  return false;
}

bool BmpFingerprint(const std::string& path, uint64_t* hash_out, size_t* size_out) {
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) {
    return false;
  }
  const std::string bytes((std::istreambuf_iterator<char>(file)),
                          std::istreambuf_iterator<char>());
  if (bytes.empty()) {
    return false;
  }
  uint64_t hash = UINT64_C(1469598103934665603);
  for (unsigned char byte : bytes) {
    hash ^= byte;
    hash *= UINT64_C(1099511628211);
  }
  if (hash_out != nullptr) {
    *hash_out = hash;
  }
  if (size_out != nullptr) {
    *size_out = bytes.size();
  }
  return true;
}

// Runs the terminal inspector with a script against this context. It exercises
// the same view/control commands a human uses without requiring a terminal.
int RunConsoleSmoke(wy_context* ctx, const std::string& pipe_name,
                    const std::string& script_path) {
#if defined(WY_INSPECTOR_CONSOLE_PATH)
  const char* executable = WY_INSPECTOR_CONSOLE_PATH;
  if (GetFileAttributesA(executable) == INVALID_FILE_ATTRIBUTES) {
    return 77;
  }
  std::string command = "\"" + std::string(executable) + "\" --pipe \"" + pipe_name +
                        "\" --script \"" + script_path + "\"";
  STARTUPINFOA startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process = {};
  if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                      &startup, &process)) {
    std::fprintf(stderr, "inspector console launch failed: %lu\n",
                 static_cast<unsigned long>(GetLastError()));
    return 1;
  }
  const DWORD deadline = GetTickCount() + 20000;
  DWORD wait = WAIT_TIMEOUT;
  while (GetTickCount() < deadline) {
    wy_context_poll_events(ctx);
    wait = WaitForSingleObject(process.hProcess, 5);
    if (wait == WAIT_OBJECT_0) {
      break;
    }
  }
  DWORD exit_code = 1;
  if (wait != WAIT_OBJECT_0) {
    TerminateProcess(process.hProcess, 1);
    WaitForSingleObject(process.hProcess, 1000);
  }
  GetExitCodeProcess(process.hProcess, &exit_code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (exit_code == 77) {
    return 77;
  }
  if (exit_code != 0) {
    std::fprintf(stderr, "inspector console exited with %lu\n",
                 static_cast<unsigned long>(exit_code));
    return 1;
  }
  return 0;
#else
  (void)ctx;
  (void)pipe_name;
  (void)script_path;
  return 77;
#endif
}

}  // namespace

int main() {
#if !defined(_WIN32)
  return 77;
#else
  char name[128] = {};
  std::snprintf(name, sizeof(name), "wenyi-inspector-flow-%lu",
                static_cast<unsigned long>(GetCurrentProcessId()));
  _putenv_s("WENYI_INSPECTOR_PIPE", name);

  wy_config config = {};
  wy_config_init(&config);
  config.width = 360;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  _putenv_s("WENYI_INSPECTOR_PIPE", "");
  if (ctx == nullptr) {
    std::fprintf(stderr, "inspector flow: context creation failed\n");
    return 1;
  }

  wy_style root_style = {};
  wy_style_init(&root_style);
  root_style.background = wy_color{8, 20, 40, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style);
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 180.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 80.0f;
  box_style.background = wy_color{210, 70, 40, 255};
  const wy_node box = wy_box_create(ctx, wy_context_root(ctx), &box_style);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 16.0f;
  text_style.color = wy_color{250, 250, 250, 255};
  const char kMarker[] = "inspector-flow-node";
  wy_text_create(ctx, box, kMarker, sizeof(kMarker) - 1, &text_style);
  wy_context_commit(ctx, WY_COMMIT_FORCE);

  wenyi::inspector::PipeClient client;
  if (!client.Connect(name, 3000)) {
    std::fprintf(stderr, "inspector flow: client connect failed\n");
    wy_context_destroy(ctx);
    return 1;
  }

  bool ok = true;
  auto expect = [&](bool condition, const char* label, const std::string& response) {
    if (!condition) {
      ok = false;
      std::fprintf(stderr, "inspector flow: %s failed: %s\n", label, response.c_str());
    }
  };

  std::string response;
  ok = Send(ctx, client, "ping", &response) && ok;
  expect(Has(response, "\"protocol\":1"), "ping protocol", response);
  expect(Has(response, (std::string("\"pid\":") + std::to_string(GetCurrentProcessId())).c_str()),
         "ping pid", response);

  ok = Send(ctx, client, "tree", &response) && ok;
  expect(Has(response, "\"nodes\""), "tree nodes", response);
  expect(Has(response, kMarker), "tree marker", response);

  ok = Send(ctx, client, "display", &response) && ok;
  expect(Has(response, "\"commands\""), "display commands", response);

  ok = Send(ctx, client, "stats", &response) && ok;
  expect(Has(response, "\"frame\""), "stats frame", response);

  ok = Send(ctx, client, "overlay 5", &response) && ok;
  expect(Has(response, "\"flags\":5"), "overlay set", response);
  expect(wy_context_get_debug_flags(ctx) == (WY_DEBUG_LAYOUT | WY_DEBUG_TILES), "overlay applied",
         response);
  ok = Send(ctx, client, "overlay", &response) && ok;
  expect(Has(response, "\"flags\":5"), "overlay query", response);
  ok = Send(ctx, client, "overlay 0", &response) && ok;
  expect(Has(response, "\"flags\":0"), "overlay clear", response);
  expect(wy_context_get_debug_flags(ctx) == 0, "overlay cleared", response);
  ok = Send(ctx, client, "overlay 99", &response) && ok;
  expect(Has(response, "\"ok\":false"), "overlay rejects unknown bits", response);

  const std::string capture_path = TempPath("target.bmp");
  DeleteFileA(capture_path.c_str());
  ok = Send(ctx, client, "capture " + capture_path, &response) && ok;
  expect(Has(response, "\"ok\":true"), "capture command", response);
  size_t capture_bytes = 0;
  expect(BmpHasContent(capture_path, &capture_bytes), "capture bmp content",
         std::to_string(capture_bytes));
  DeleteFileA(capture_path.c_str());

  ok = Send(ctx, client, "bogus", &response) && ok;
  expect(Has(response, "\"ok\":false"), "unknown command", response);

  // W5B versioned JSONL control protocol over the same pipe.
  ok = Send(ctx, client, "{\"id\":1,\"command\":\"debug.state\"}", &response) && ok;
  expect(Has(response, "\"schema\":\"wenyi.debug.response\""), "debug state schema", response);
  expect(Has(response, "\"paused\":false"), "debug state running", response);
  ok = Send(ctx, client, "{\"id\":2,\"command\":\"snapshot\",\"kind\":\"core\","
                         "\"category\":\"scene\"}",
            &response) &&
       ok;
  expect(Has(response, "\"schema\":\"wenyi.core.snapshot\""), "json snapshot", response);
  expect(Has(response, kMarker), "json snapshot marker", response);
  ok = Send(ctx, client, "{\"id\":3,\"command\":\"debug.pause\"}", &response) && ok;
  expect(Has(response, "\"paused\":true"), "json pause", response);
  ok = Send(ctx, client, "{\"id\":4,\"command\":\"debug.step\",\"kind\":\"frame\"}", &response) &&
       ok;
  expect(Has(response, "\"stepped\":true"), "json step frame", response);
  ok = Send(ctx, client, "{\"id\":5,\"command\":\"debug.resume\"}", &response) && ok;
  expect(Has(response, "\"paused\":false"), "json resume", response);
  ok = Send(ctx, client, "{\"id\":6,\"command\":\"stack\",\"max_frames\":4}", &response) && ok;
  expect(Has(response, "\"schema\":\"wenyi.stack\""), "json stack", response);
  ok = Send(ctx, client, "{\"id\":7,\"command\":\"missing\"}", &response) && ok;
  expect(Has(response, "\"ok\":false"), "json unknown command", response);
  ok = Send(ctx, client, "{bad json", &response) && ok;
  expect(Has(response, "\"ok\":false"), "json malformed command", response);

  ok = Send(ctx, client, "quit", &response) && ok;
  expect(Has(response, "\"ok\":true"), "quit command", response);

  client.Close();
  // Let the server observe the disconnect before another client connects.
  for (int index = 0; index < 40; ++index) {
    wy_context_poll_events(ctx);
    Sleep(5);
  }

  const std::string console_script = TempPath("console.txt");
  const std::string console_capture = TempPath("console.bmp");
  DeleteFileA(console_capture.c_str());
  {
    std::ofstream script(console_script, std::ios::binary | std::ios::trunc);
    script << "tree\nstate\nbp add state 273\nwatch add count state 273 1 5\n";
    script << "pause\nstep frame\nresume\ncapture " << console_capture << "\nquit\n";
  }
  const int console_result = RunConsoleSmoke(ctx, name, console_script);
  if (console_result == 1) {
    ok = false;
  }
  size_t console_bytes = 0;
  if (console_result == 0 && !BmpHasContent(console_capture, &console_bytes)) {
    std::fprintf(stderr, "inspector console did not write a non-blank capture\n");
    ok = false;
  }
  DeleteFileA(console_capture.c_str());
  DeleteFileA(console_script.c_str());

  // Let the server observe the console client disconnect before reconnecting.
  for (int index = 0; index < 40; ++index) {
    wy_context_poll_events(ctx);
    Sleep(5);
  }

  const char* graph_modes[] = {"boxes", "tree", "overdraw"};
  uint64_t graph_hashes[3] = {};
  size_t graph_sizes[3] = {};
  int gui_result = 0;
  for (size_t mode_index = 0; mode_index < 3; ++mode_index) {
    const std::string gui_bmp =
        TempPath((std::string("gui-") + graph_modes[mode_index] + ".bmp").c_str());
    const int result = RunGuiSmoke(ctx, name, gui_bmp, graph_modes[mode_index],
                                   &graph_sizes[mode_index]);
    if (result == 1) {
      ok = false;
    } else if (result == 77) {
      gui_result = 77;
    }
    if (result == 0) {
      if (!BmpFingerprint(gui_bmp, &graph_hashes[mode_index], &graph_sizes[mode_index])) {
        std::fprintf(stderr, "inspector gui %s capture fingerprint failed\n",
                     graph_modes[mode_index]);
        ok = false;
      }
      bool view_rendered = false;
      if (mode_index == 0) {
        view_rendered = BmpHasColorInRegion(gui_bmp, 93, 173, 255, 64, 300);
      } else if (mode_index == 1) {
        view_rendered = BmpHasColorInRegion(gui_bmp, 126, 217, 87, 64, 300) &&
                        BmpHasColorInRegion(gui_bmp, 255, 179, 71, 64, 300);
      } else {
        view_rendered = BmpHasColorInRegion(gui_bmp, 36, 150, 120, 64, 300) ||
                        BmpHasColorInRegion(gui_bmp, 196, 188, 62, 64, 300);
      }
      if (!view_rendered) {
        std::fprintf(stderr, "inspector gui %s graphical view pixels missing\n",
                     graph_modes[mode_index]);
        ok = false;
      }
    }
    DeleteFileA(gui_bmp.c_str());
    for (int index = 0; index < 40; ++index) {
      wy_context_poll_events(ctx);
      Sleep(5);
    }
  }
  if (gui_result != 77) {
    if (graph_hashes[0] == graph_hashes[1] || graph_hashes[0] == graph_hashes[2] ||
        graph_hashes[1] == graph_hashes[2]) {
      std::fprintf(stderr, "inspector gui graphical views are not distinct\n");
      ok = false;
    }
  }

  wy_context_destroy(ctx);
  if (!ok) {
    return 1;
  }
  if (gui_result == 77) {
    std::printf(
        "inspector flow ok: protocol=1 capture=%zu bytes console=%s gui=skipped\n",
        capture_bytes, console_result == 0 ? "rendered" : "skipped");
  } else {
    std::printf(
        "inspector flow ok: protocol=1 capture=%zu bytes console=%s bmp=%zu bytes "
        "gui=rendered views=boxes,tree,overdraw bmp=%zu,%zu,%zu bytes\n",
        capture_bytes, console_result == 0 ? "rendered" : "skipped", console_bytes,
        graph_sizes[0], graph_sizes[1], graph_sizes[2]);
  }
  std::fflush(stdout);
  return 0;
#endif
}
