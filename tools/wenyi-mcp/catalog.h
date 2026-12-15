// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Versioned tool and resource catalog for the optional MCP frontend. Every
// tool maps to one existing diagnostics JSON command; no tool calls a private
// core API or invents a second data source.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "json.h"

namespace wenyi::mcp {

enum class McpMode : uint32_t {
  kObserve = 0,
  kControl = 1,
  kAdmin = 2,
};

bool ParseMode(std::string_view text, McpMode* out);
const char* ModeName(McpMode mode);
bool ModeAllows(McpMode server_mode, McpMode required_mode);

struct ToolSpec {
  std::string name;
  std::string title;
  std::string description;
  McpMode required_mode = McpMode::kObserve;
  bool read_only = true;
  bool destructive = false;
  bool idempotent = true;
  std::string command;
  std::string schema_ref;
  JsonValue input_schema;
};

const std::vector<ToolSpec>& Tools();
const ToolSpec* FindTool(std::string_view name);

struct ResourceSpec {
  std::string uri;
  std::string name;
  std::string title;
  std::string description;
  std::string schema_ref;
};

const std::vector<std::string>& CoreCategories();
const std::vector<std::string>& RuntimeCategories();
bool IsCoreCategory(std::string_view name);
bool IsRuntimeCategory(std::string_view name);

const std::vector<std::string>& SchemaFiles();
bool IsSchemaFile(std::string_view name);

// Sorted by URI for deterministic list output.
const std::vector<ResourceSpec>& StaticResources();
const std::vector<ResourceSpec>& ResourceTemplates();

std::string SchemaRefForSnapshot(std::string_view kind);
std::string SchemaRefForTool(const ToolSpec& tool, std::string_view kind);

}  // namespace wenyi::mcp
