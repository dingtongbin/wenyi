// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace wenyi::inspector {

// Normalizes a pipe name. A bare name becomes \\.\pipe\<name>; a fully
// qualified name is returned unchanged. The target-side value "1" is resolved
// to a process id by the target and cannot be resolved by a client.
std::string PipePath(std::string_view name);

// Invoked while the client waits for a response. A test that hosts the target
// context in the same process uses it to service the inspector server.
using TickFn = void (*)(void* user);

// Blocking client for the JSON-lines inspector protocol. It owns exactly one
// named-pipe handle, never creates a thread, and never buffers more than one
// response line at a time.
class PipeClient {
 public:
  PipeClient() = default;
  ~PipeClient();
  PipeClient(const PipeClient&) = delete;
  PipeClient& operator=(const PipeClient&) = delete;

  // Connects with retries until timeout_ms elapses.
  bool Connect(std::string_view name, uint32_t timeout_ms);
  void Close();
  bool connected() const { return handle_ != nullptr; }

  // Sends one command line; a trailing newline is added when missing.
  bool SendLine(std::string_view command);

  // Waits for one response line. `tick` may be null.
  bool ReadLine(std::string* line, uint32_t timeout_ms, TickFn tick = nullptr,
                void* user = nullptr);

  // Convenience: SendLine followed by ReadLine under one timeout.
  bool Request(std::string_view command, std::string* response, uint32_t timeout_ms,
               TickFn tick = nullptr, void* user = nullptr);

 private:
  bool TakeLine(std::string* line);

  void* handle_ = nullptr;
  std::string pending_;
};

}  // namespace wenyi::inspector
