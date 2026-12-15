// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Local stdio MCP server for the optional wenyi bridge. It is a frontend over
// the versioned diagnostics JSON command protocol; MCP protocol and server
// state live only in this tool and never in a wenyi C ABI.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "catalog.h"
#include "transport.h"

namespace wenyi::mcp {

struct ServerOptions {
  McpMode mode = McpMode::kObserve;
  std::filesystem::path artifact_root;
  std::filesystem::path audit_path;
  std::filesystem::path schema_dir;
  std::filesystem::path takeover_file;
  std::string actor = "stdio-client";
  std::string session_id;
  bool strict_redaction = false;
  uint32_t request_timeout_ms = 10000;
  uint32_t max_wait_ms = 5000;
  size_t max_message_bytes = 1u * 1024u * 1024u;
  size_t max_response_bytes = 4u * 1024u * 1024u;
  uint32_t max_requests_per_second = 120;
};

// Runs the MCP stdio loop. Returns 0 on clean EOF, 4 for transport/audit
// startup failure and 1 for an internal startup failure.
int RunMcpServer(const ServerOptions& options,
                 std::unique_ptr<DebugTransport> transport);

}  // namespace wenyi::mcp
