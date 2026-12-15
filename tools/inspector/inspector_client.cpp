// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "inspector_client.h"

#include <algorithm>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace wenyi::inspector {
namespace {

constexpr size_t kMaxPending = 1024 * 1024;

}  // namespace

std::string PipePath(std::string_view name) {
  constexpr std::string_view kPrefix = "\\\\.\\pipe\\";
  if (name.size() >= kPrefix.size() && name.compare(0, kPrefix.size(), kPrefix) == 0) {
    return std::string(name);
  }
  return std::string(kPrefix) + std::string(name);
}

PipeClient::~PipeClient() { Close(); }

void PipeClient::Close() {
#if defined(_WIN32)
  if (handle_ != nullptr) {
    CloseHandle(static_cast<HANDLE>(handle_));
  }
#endif
  handle_ = nullptr;
  pending_.clear();
}

bool PipeClient::Connect(std::string_view name, uint32_t timeout_ms) {
#if defined(_WIN32)
  if (handle_ != nullptr) {
    return true;
  }
  if (name.empty()) {
    return false;
  }
  const std::string path = PipePath(name);
  const ULONGLONG deadline = GetTickCount64() + timeout_ms;
  for (;;) {
    HANDLE pipe = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                              0, nullptr);
    if (pipe != INVALID_HANDLE_VALUE) {
      handle_ = pipe;
      pending_.clear();
      return true;
    }
    const DWORD error = GetLastError();
    if (error != ERROR_PIPE_BUSY && error != ERROR_FILE_NOT_FOUND) {
      return false;
    }
    if (GetTickCount64() >= deadline) {
      return false;
    }
    Sleep(5);
  }
#else
  (void)name;
  (void)timeout_ms;
  return false;
#endif
}

bool PipeClient::SendLine(std::string_view command) {
#if defined(_WIN32)
  if (handle_ == nullptr || command.empty()) {
    return false;
  }
  std::string line(command);
  if (line.back() != '\n') {
    line.push_back('\n');
  }
  HANDLE pipe = static_cast<HANDLE>(handle_);
  size_t offset = 0;
  while (offset < line.size()) {
    const DWORD chunk = static_cast<DWORD>(std::min<size_t>(line.size() - offset, 64 * 1024));
    DWORD written = 0;
    if (!WriteFile(pipe, line.data() + offset, chunk, &written, nullptr) || written == 0) {
      Close();
      return false;
    }
    offset += written;
  }
  return true;
#else
  (void)command;
  return false;
#endif
}

bool PipeClient::TakeLine(std::string* line) {
  const size_t newline = pending_.find('\n');
  if (newline == std::string::npos) {
    return false;
  }
  std::string value = pending_.substr(0, newline);
  pending_.erase(0, newline + 1);
  if (!value.empty() && value.back() == '\r') {
    value.pop_back();
  }
  if (line != nullptr) {
    *line = std::move(value);
  }
  return true;
}

bool PipeClient::ReadLine(std::string* line, uint32_t timeout_ms, TickFn tick, void* user) {
#if defined(_WIN32)
  if (handle_ == nullptr) {
    return false;
  }
  if (TakeLine(line)) {
    return true;
  }
  HANDLE pipe = static_cast<HANDLE>(handle_);
  const ULONGLONG deadline = GetTickCount64() + timeout_ms;
  for (;;) {
    if (tick != nullptr) {
      tick(user);
    }
    if (handle_ == nullptr) {
      return false;
    }
    DWORD available = 0;
    if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
      Close();
      return false;
    }
    if (available > 0) {
      char buffer[4096];
      const DWORD to_read = std::min<DWORD>(available, static_cast<DWORD>(sizeof(buffer)));
      DWORD bytes = 0;
      if (!ReadFile(pipe, buffer, to_read, &bytes, nullptr)) {
        Close();
        return false;
      }
      pending_.append(buffer, bytes);
      if (pending_.size() > kMaxPending) {
        Close();
        return false;
      }
      if (TakeLine(line)) {
        return true;
      }
    }
    if (GetTickCount64() >= deadline) {
      return false;
    }
    Sleep(2);
  }
#else
  (void)line;
  (void)timeout_ms;
  (void)tick;
  (void)user;
  return false;
#endif
}

bool PipeClient::Request(std::string_view command, std::string* response, uint32_t timeout_ms,
                         TickFn tick, void* user) {
  if (!SendLine(command)) {
    return false;
  }
  return ReadLine(response, timeout_ms, tick, user);
}

}  // namespace wenyi::inspector
