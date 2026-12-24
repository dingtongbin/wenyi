// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace wenyi {
namespace {

#if defined(_WIN32)
constexpr size_t kMaxCommand = 64 * 1024;
constexpr size_t kPipeBuffer = 4 * 1024 * 1024;

std::string Trim(std::string_view text) {
  size_t first = 0;
  while (first < text.size() &&
         (text[first] == ' ' || text[first] == '\t' || text[first] == '\r')) {
    ++first;
  }
  size_t last = text.size();
  while (last > first &&
         (text[last - 1] == ' ' || text[last - 1] == '\t' || text[last - 1] == '\r')) {
    --last;
  }
  return std::string(text.substr(first, last - first));
}

void ResetConnection(wy_context* ctx) {
  if (ctx->inspector_pipe != nullptr) {
    DisconnectNamedPipe(static_cast<HANDLE>(ctx->inspector_pipe));
  }
  ctx->inspector_connected = false;
  ctx->inspector_pending.clear();
}

void WriteResponse(wy_context* ctx, std::string payload) {
  if (!ctx->inspector_connected || ctx->inspector_pipe == nullptr) {
    return;
  }
  if (payload.empty() || payload.back() != '\n') {
    payload.push_back('\n');
  }
  HANDLE pipe = static_cast<HANDLE>(ctx->inspector_pipe);
  size_t offset = 0;
  while (offset < payload.size()) {
    const DWORD chunk = static_cast<DWORD>(std::min<size_t>(payload.size() - offset, 1024 * 1024));
    DWORD written = 0;
    if (!WriteFile(pipe, payload.data() + offset, chunk, &written, nullptr) || written == 0) {
      ResetConnection(ctx);
      return;
    }
    offset += written;
  }
}

std::string StatsJson(wy_context* ctx) {
  char buffer[512] = {};
  std::snprintf(buffer, sizeof(buffer),
                "{\"frame\":%llu,\"layout_us\":%u,\"paint_us\":%u,\"raster_us\":%u,"
                "\"draw_calls\":%u,\"tiles\":%u,\"tiles_rasterized\":%u,\"dirty_rects\":%u}",
                static_cast<unsigned long long>(ctx->stats.frame_index), ctx->stats.layout_us,
                ctx->stats.paint_us, ctx->stats.raster_us, ctx->stats.draw_calls,
                ctx->stats.tile_count, ctx->stats.tile_rasterized, ctx->stats.dirty_rects);
  return buffer;
}

bool ParseOverlayFlags(const std::string& text, uint32_t* out) {
  if (text.empty()) {
    return false;
  }
  char* end = nullptr;
  const unsigned long value = std::strtoul(text.c_str(), &end, 10);
  constexpr unsigned long kMask =
      WY_DEBUG_LAYOUT | WY_DEBUG_PAINT | WY_DEBUG_TILES | WY_DEBUG_EVENTS | WY_DEBUG_OVERDRAW;
  if (end == nullptr || *end != '\0' || value > kMask) {
    return false;
  }
  *out = static_cast<uint32_t>(value);
  return true;
}

void HandleCommand(wy_context* ctx, const std::string& raw) {
  const std::string command = Trim(raw);
  if (command.empty()) {
    return;
  }
  if (command[0] == '{') {
    // Versioned W5B protocol: the same command handler used by the AI CLI and
    // in-process tests. A malformed command still yields one JSON response.
    WriteResponse(ctx, wenyi::DebugCommandJson(ctx, command));
    return;
  }
  if (command == "tree") {
    WriteResponse(ctx, DumpTree(ctx));
  } else if (command == "display") {
    WriteResponse(ctx, DumpDisplayList(ctx));
  } else if (command == "events") {
    WriteResponse(ctx, DumpEvents(ctx));
  } else if (command == "stats") {
    WriteResponse(ctx, StatsJson(ctx));
  } else if (command == "ping") {
    char buffer[128] = {};
    std::snprintf(buffer, sizeof(buffer), "{\"ok\":true,\"protocol\":1,\"pid\":%lu}",
                  static_cast<unsigned long>(GetCurrentProcessId()));
    WriteResponse(ctx, buffer);
  } else if (command == "overlay" || command.rfind("overlay ", 0) == 0) {
    const std::string value = command.size() > 8 ? Trim(command.substr(8)) : std::string();
    uint32_t flags = wy_context_get_debug_flags(ctx);
    uint64_t frame = ctx->stats.frame_index;
    if (!value.empty()) {
      if (!ParseOverlayFlags(value, &flags)) {
        WriteResponse(ctx, "{\"ok\":false,\"error\":\"invalid overlay flags\"}");
        return;
      }
      wy_context_set_debug_flags(ctx, flags);
      frame = wy_context_commit(ctx, WY_COMMIT_FORCE);
    }
    char buffer[128] = {};
    std::snprintf(buffer, sizeof(buffer), "{\"ok\":true,\"flags\":%u,\"frame\":%llu}", flags,
                  static_cast<unsigned long long>(frame));
    WriteResponse(ctx, buffer);
  } else if (command.rfind("capture ", 0) == 0) {
    const std::string path = Trim(command.substr(8));
    const wy_status status =
        path.empty() ? WY_ERR_INVALID_ARGUMENT : wy_context_capture_bmp(ctx, path.c_str());
    WriteResponse(ctx, status == WY_OK ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"capture\"}");
  } else if (command == "quit") {
    WriteResponse(ctx, "{\"ok\":true}");
  } else {
    WriteResponse(ctx, "{\"ok\":false,\"error\":\"unknown command\"}");
  }
}
#endif

}  // namespace

void InspectorInitialize(wy_context* ctx) {
  if (ctx == nullptr) {
    return;
  }
#if defined(_WIN32)
  const char* configured = std::getenv("WENYI_INSPECTOR_PIPE");
  if (configured == nullptr || configured[0] == '\0') {
    return;
  }
  std::string name = configured;
  if (name == "1") {
    name = "\\\\.\\pipe\\wenyi-inspector-" + std::to_string(GetCurrentProcessId());
  } else if (name.rfind("\\\\.\\pipe\\", 0) != 0) {
    name = "\\\\.\\pipe\\" + name;
  }
  HANDLE pipe = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                 PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT, 1, kPipeBuffer,
                                 kPipeBuffer, 0, nullptr);
  if (pipe == INVALID_HANDLE_VALUE) {
    return;
  }
  ctx->inspector_pipe = pipe;
  ctx->inspector_name = name;
  ctx->app.inspector_active = true;
#else
  (void)ctx;
#endif
}

void InspectorTick(wy_context* ctx) {
#if defined(_WIN32)
  if (ctx == nullptr || ctx->inspector_pipe == nullptr || ctx->inspector_servicing) {
    return;
  }
  // Command handlers may intentionally drive one commit/pump (step frame,
  // overlay). The guard keeps those calls from recursively servicing the same
  // transport on the same thread.
  struct ServicingScope {
    wy_context* ctx;
    ~ServicingScope() { ctx->inspector_servicing = false; }
  } servicing_scope{ctx};
  ctx->inspector_servicing = true;
  HANDLE pipe = static_cast<HANDLE>(ctx->inspector_pipe);
  if (!ctx->inspector_connected) {
    if (ConnectNamedPipe(pipe, nullptr) != 0) {
      ctx->inspector_connected = true;
    } else {
      const DWORD error = GetLastError();
      if (error == ERROR_PIPE_CONNECTED) {
        ctx->inspector_connected = true;
      } else {
        return;
      }
    }
  }
  DWORD available = 0;
  if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
    ResetConnection(ctx);
    return;
  }
  if (available > 0) {
    char buffer[4096];
    const DWORD to_read =
        static_cast<DWORD>(std::min<DWORD>(available, static_cast<DWORD>(sizeof(buffer))));
    DWORD bytes = 0;
    if (!ReadFile(pipe, buffer, to_read, &bytes, nullptr)) {
      const DWORD error = GetLastError();
      if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED ||
          error == ERROR_NO_DATA) {
        ResetConnection(ctx);
      }
      return;
    }
    try {
      ctx->inspector_pending.append(buffer, bytes);
    } catch (...) {
      ResetConnection(ctx);
      return;
    }
  }
  while (true) {
    const size_t newline = ctx->inspector_pending.find('\n');
    if (newline == std::string::npos) {
      break;
    }
    std::string line = ctx->inspector_pending.substr(0, newline);
    ctx->inspector_pending.erase(0, newline + 1);
    if (line.size() > kMaxCommand) {
      WriteResponse(ctx, "{\"ok\":false,\"error\":\"line too long\"}");
      continue;
    }
    HandleCommand(ctx, line);
    if (!ctx->inspector_connected) {
      return;
    }
  }
  if (ctx->inspector_pending.size() > kMaxCommand) {
    ctx->inspector_pending.clear();
    WriteResponse(ctx, "{\"ok\":false,\"error\":\"line too long\"}");
  }
#else
  (void)ctx;
#endif
}

void InspectorShutdown(wy_context* ctx) {
#if defined(_WIN32)
  if (ctx == nullptr || ctx->inspector_pipe == nullptr) {
    return;
  }
  HANDLE pipe = static_cast<HANDLE>(ctx->inspector_pipe);
  DisconnectNamedPipe(pipe);
  CloseHandle(pipe);
  ctx->inspector_pipe = nullptr;
  ctx->inspector_connected = false;
  ctx->app.inspector_active = false;
#else
  (void)ctx;
#endif
}

}  // namespace wenyi
