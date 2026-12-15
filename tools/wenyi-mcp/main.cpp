// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// wenyi-mcp: optional local stdio MCP bridge over the versioned diagnostics
// JSON command protocol. It is external tooling: no MCP symbol, state or
// transport is part of any wenyi C ABI.
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

#include "catalog.h"
#include "server.h"
#include "transport.h"

namespace {

constexpr int kExitOk = 0;
constexpr int kExitUsage = 2;
constexpr int kExitIo = 4;

struct Options {
  bool stdio = false;
  bool session = false;
  std::string attach;
  std::string mode = "observe";
  std::string artifact_root;
  std::string audit;
  std::string schema_dir;
  std::string takeover_file;
  std::string actor = "stdio-client";
  std::string session_id;
  bool strict_redaction = false;
  uint32_t request_timeout_ms = 10000;
  uint32_t max_wait_ms = 5000;
  uint32_t max_message_bytes = 1024u * 1024u;
  uint32_t max_response_bytes = 4u * 1024u * 1024u;
  uint32_t max_requests_per_second = 120;
};

uint64_t ProcessId() {
#if defined(_WIN32)
  return static_cast<uint64_t>(_getpid());
#else
  return static_cast<uint64_t>(getpid());
#endif
}

std::string DefaultSchemaDir() {
#ifdef WY_MCP_SCHEMA_DIR
  return WY_MCP_SCHEMA_DIR;
#else
  return "schemas";
#endif
}

bool ParseUInt(std::string_view text, uint32_t minimum, uint32_t maximum,
               uint32_t* out) {
  if (text.empty()) {
    return false;
  }
  uint32_t value = 0;
  const char* begin = text.data();
  const char* end = begin + text.size();
  const std::from_chars_result result = std::from_chars(begin, end, value);
  if (result.ec != std::errc() || result.ptr != end || value < minimum ||
      value > maximum) {
    return false;
  }
  *out = value;
  return true;
}

void PrintUsage() {
  std::printf(
      "usage: wenyi-mcp --stdio --mode observe|control|admin\n"
      "                 (--session | --attach PIPE)\n"
      "                 [--artifact-root DIR] [--audit FILE]\n"
      "                 [--schema-dir DIR] [--takeover-file FILE]\n"
      "                 [--actor NAME] [--session-id ID] [--strict-redaction]\n"
      "                 [--request-timeout-ms N] [--max-wait-ms N]\n"
      "                 [--max-message-bytes N] [--max-response-bytes N]\n"
      "                 [--max-requests-per-second N]\n"
      "\n"
      "The official optional wenyi MCP bridge. It speaks JSON-RPC 2.0 over\n"
      "local stdio only and forwards the versioned diagnostics JSON command\n"
      "protocol. --session creates a deterministic headless fixture;\n"
      "--attach connects to an already opt-in WENYI_INSPECTOR_PIPE target.\n"
      "Observe is read-only. Control adds semantic automation, debug control,\n"
      "input/replay and waits. Admin adds capture/bundle/recording artifact\n"
      "writes under --artifact-root. Control/admin operations are audited.\n"
      "Usage: see manual/diagnostics.md.\n");
}

bool ParseOptions(int argc, char** argv, Options* options) {
  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    const auto next = [&]() -> std::string {
      if (index + 1 >= argc) {
        return {};
      }
      return argv[++index];
    };
    if (argument == "--stdio") {
      options->stdio = true;
    } else if (argument == "--session") {
      options->session = true;
    } else if (argument == "--attach") {
      options->attach = next();
      if (options->attach.empty()) {
        return false;
      }
    } else if (argument == "--mode") {
      options->mode = next();
      if (options->mode.empty()) {
        return false;
      }
    } else if (argument == "--artifact-root") {
      options->artifact_root = next();
      if (options->artifact_root.empty()) {
        return false;
      }
    } else if (argument == "--audit") {
      options->audit = next();
      if (options->audit.empty()) {
        return false;
      }
    } else if (argument == "--schema-dir") {
      options->schema_dir = next();
      if (options->schema_dir.empty()) {
        return false;
      }
    } else if (argument == "--takeover-file") {
      options->takeover_file = next();
      if (options->takeover_file.empty()) {
        return false;
      }
    } else if (argument == "--actor") {
      options->actor = next();
      if (options->actor.empty()) {
        return false;
      }
    } else if (argument == "--session-id") {
      options->session_id = next();
      if (options->session_id.empty()) {
        return false;
      }
    } else if (argument == "--strict-redaction") {
      options->strict_redaction = true;
    } else if (argument == "--request-timeout-ms") {
      if (!ParseUInt(next(), 1, 120000, &options->request_timeout_ms)) {
        return false;
      }
    } else if (argument == "--max-wait-ms") {
      if (!ParseUInt(next(), 0, 120000, &options->max_wait_ms)) {
        return false;
      }
    } else if (argument == "--max-message-bytes") {
      if (!ParseUInt(next(), 128, 16u * 1024u * 1024u,
                     &options->max_message_bytes)) {
        return false;
      }
    } else if (argument == "--max-response-bytes") {
      if (!ParseUInt(next(), 256, 64u * 1024u * 1024u,
                     &options->max_response_bytes)) {
        return false;
      }
    } else if (argument == "--max-requests-per-second") {
      if (!ParseUInt(next(), 1, 100000, &options->max_requests_per_second)) {
        return false;
      }
    } else if (argument == "--help" || argument == "-h") {
      PrintUsage();
      std::exit(kExitOk);
    } else if (argument == "--version") {
      std::printf("wenyi-mcp %s\n", "0.1.0");
      std::exit(kExitOk);
    } else {
      return false;
    }
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  Options options;
  if (!ParseOptions(argc, argv, &options)) {
    PrintUsage();
    return kExitUsage;
  }
  if (!options.stdio) {
    std::fprintf(stderr, "wenyi-mcp: --stdio is required (local opt-in)\n");
    return kExitUsage;
  }
  if (options.session == !options.attach.empty()) {
    std::fprintf(stderr,
                 "wenyi-mcp: provide exactly one of --session or --attach\n");
    return kExitUsage;
  }
  wenyi::mcp::McpMode mode = wenyi::mcp::McpMode::kObserve;
  if (!wenyi::mcp::ParseMode(options.mode, &mode)) {
    std::fprintf(stderr, "wenyi-mcp: unknown mode: %s\n", options.mode.c_str());
    return kExitUsage;
  }
#if defined(_WIN32)
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  if (options.session_id.empty()) {
    options.session_id = "stdio-" + std::to_string(ProcessId());
  }
  std::error_code error;
  std::filesystem::path artifact_root = options.artifact_root.empty()
                                            ? std::filesystem::temp_directory_path(error) /
                                                  ("wenyi-mcp-" +
                                                   std::to_string(ProcessId()))
                                            : std::filesystem::path(options.artifact_root);
  if (error) {
    std::fprintf(stderr, "wenyi-mcp: cannot resolve artifact root\n");
    return kExitIo;
  }
  std::filesystem::path audit_path =
      options.audit.empty() ? artifact_root / "audit.jsonl"
                            : std::filesystem::path(options.audit);
  std::filesystem::path schema_dir = options.schema_dir.empty()
                                          ? std::filesystem::path(DefaultSchemaDir())
                                          : std::filesystem::path(options.schema_dir);
  std::filesystem::path takeover_file =
      options.takeover_file.empty() ? std::filesystem::path()
                                    : std::filesystem::path(options.takeover_file);

  wenyi::mcp::ServerOptions server_options;
  server_options.mode = mode;
  server_options.artifact_root = artifact_root;
  server_options.audit_path = audit_path;
  server_options.schema_dir = schema_dir;
  server_options.takeover_file = takeover_file;
  server_options.actor = options.actor;
  server_options.session_id = options.session_id;
  server_options.strict_redaction = options.strict_redaction;
  server_options.request_timeout_ms = options.request_timeout_ms;
  server_options.max_wait_ms = options.max_wait_ms;
  server_options.max_message_bytes = options.max_message_bytes;
  server_options.max_response_bytes = options.max_response_bytes;
  server_options.max_requests_per_second = options.max_requests_per_second;

  std::unique_ptr<wenyi::mcp::DebugTransport> transport;
  if (options.session) {
    transport = wenyi::mcp::MakeSessionTransport();
  } else {
    transport = wenyi::mcp::MakePipeTransport(options.attach,
                                              options.request_timeout_ms);
  }
  return wenyi::mcp::RunMcpServer(server_options, std::move(transport));
}
