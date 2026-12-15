// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Transport boundary for the optional MCP frontend. The bridge speaks the
// versioned diagnostics JSON command protocol either to a deterministic
// in-process session fixture or to an opt-in named-pipe inspector target.
// No transport state or symbol enters a wenyi C ABI.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace wenyi::mcp {

class DebugTransport {
 public:
  virtual ~DebugTransport() = default;
  DebugTransport(const DebugTransport&) = delete;
  DebugTransport& operator=(const DebugTransport&) = delete;

  // Opens the transport on the worker thread. The session fixture is created
  // on this thread because wy_context commands are owner-thread only.
  virtual bool Open(std::string* error) = 0;
  virtual void Close() = 0;
  virtual bool Execute(const std::string& command_json, uint32_t timeout_ms,
                       std::string* response, std::string* error) = 0;
  virtual const char* kind() const = 0;

 protected:
  DebugTransport() = default;
};

std::unique_ptr<DebugTransport> MakeSessionTransport();
std::unique_ptr<DebugTransport> MakePipeTransport(std::string pipe_name,
                                                  uint32_t connect_timeout_ms);

}  // namespace wenyi::mcp
