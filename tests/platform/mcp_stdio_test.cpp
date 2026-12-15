// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// W6 optional MCP bridge stdio tests. This target drives the external
// wenyi-mcp executable over local stdio and named-pipe transport, checks
// mode/permission/audit/redaction/bounds behavior, verifies parity with the
// AI CLI and human inspector over the same diagnostics protocol, and asserts
// that MCP stays outside every wenyi C ABI.
#include "mcp_test_support.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

using mcp_test::Check;
using mcp_test::ChildProcess;
using mcp_test::DecodeToolCall;
using mcp_test::JsonValue;
using mcp_test::McpClient;
using mcp_test::RpcErrorCode;
using mcp_test::RpcErrorDataCode;

std::vector<std::string> CollectFiles(const std::filesystem::path& root,
                                      const std::vector<std::string>& suffixes) {
  std::vector<std::string> files;
  std::error_code error;
  if (!std::filesystem::exists(root, error)) {
    return files;
  }
  for (const auto& entry :
       std::filesystem::recursive_directory_iterator(root, error)) {
    if (error) {
      break;
    }
    if (!entry.is_regular_file()) {
      continue;
    }
    const std::string text = mcp_test::LowerAscii(entry.path().string());
    for (const std::string& suffix : suffixes) {
      if (text.size() >= suffix.size() &&
          text.compare(text.size() - suffix.size(), suffix.size(), suffix) ==
              0) {
        files.push_back(entry.path().generic_string());
        break;
      }
    }
  }
  return files;
}

const JsonValue* FindToolSpec(const JsonValue& list_response,
                              const std::string& name) {
  const JsonValue* result = list_response.Find("result");
  if (result == nullptr) {
    return nullptr;
  }
  const JsonValue* tools = result->Find("tools");
  if (tools == nullptr || !tools->IsArray()) {
    return nullptr;
  }
  for (const JsonValue& tool : tools->array) {
    std::string tool_name;
    if (mcp_test::GetString(tool, "name", &tool_name) && tool_name == name) {
      return &tool;
    }
  }
  return nullptr;
}

const JsonValue* FindResourceEnvelope(
    const std::vector<std::pair<std::string, JsonValue>>& envelopes,
    const std::string& uri) {
  for (const auto& entry : envelopes) {
    if (entry.first == uri) {
      return &entry.second;
    }
  }
  return nullptr;
}

bool AuditHasRecord(const std::vector<JsonValue>& records,
                    const std::string& tool, const std::string& status,
                    int request_id) {
  for (const JsonValue& record : records) {
    std::string actual_tool;
    std::string actual_status;
    if (!mcp_test::GetString(record, "tool", &actual_tool) ||
        actual_tool != tool) {
      continue;
    }
    if (!mcp_test::GetString(record, "status", &actual_status) ||
        actual_status != status) {
      continue;
    }
    const JsonValue* id = record.Find("request_id");
    if (id == nullptr || !id->IsNumber()) {
      continue;
    }
    int64_t actual_id = 0;
    if (mcp_test::GetInt64(record, "request_id", &actual_id) &&
        actual_id == request_id) {
      return true;
    }
  }
  return false;
}

int CountAuditRecords(const std::vector<JsonValue>& records,
                      const std::string& tool, const std::string& status,
                      int request_id) {
  int count = 0;
  for (const JsonValue& record : records) {
    std::string actual_tool;
    std::string actual_status;
    if (!mcp_test::GetString(record, "tool", &actual_tool) ||
        actual_tool != tool) {
      continue;
    }
    if (!mcp_test::GetString(record, "status", &actual_status) ||
        actual_status != status) {
      continue;
    }
    int64_t actual_id = 0;
    if (mcp_test::GetInt64(record, "request_id", &actual_id) &&
        actual_id == request_id) {
      ++count;
    }
  }
  return count;
}

void CheckAuditBasics(const std::vector<JsonValue>& records,
                      const std::string& actor, const std::string& session,
                      const std::string& mode) {
  int64_t expected_seq = 1;
  for (const JsonValue& record : records) {
    std::string schema;
    int64_t version = 0;
    int64_t seq = 0;
    std::string time;
    std::string actual_actor;
    std::string actual_session;
    std::string actual_mode;
    std::string tool;
    std::string required;
    std::string status;
    Check(mcp_test::GetString(record, "schema", &schema) &&
              schema == "wenyi.mcp.audit",
          "audit schema");
    Check(mcp_test::GetInt64(record, "schema_version", &version) &&
              version == 1,
          "audit schema_version");
    Check(mcp_test::GetInt64(record, "seq", &seq) && seq == expected_seq,
          "audit seq increases");
    expected_seq = seq + 1;
    Check(mcp_test::GetString(record, "time_utc", &time) && !time.empty() &&
              time.back() == 'Z',
          "audit time_utc");
    Check(mcp_test::GetString(record, "actor", &actual_actor) &&
              actual_actor == actor,
          "audit actor");
    Check(mcp_test::GetString(record, "session", &actual_session) &&
              actual_session == session,
          "audit session");
    Check(mcp_test::GetString(record, "mode", &actual_mode) &&
              actual_mode == mode,
          "audit mode");
    Check(mcp_test::GetString(record, "tool", &tool) && !tool.empty(),
          "audit tool");
    Check(mcp_test::GetString(record, "required_mode", &required) &&
              !required.empty(),
          "audit required_mode");
    Check(mcp_test::GetString(record, "status", &status) &&
              (status == "ok" || status == "error" || status == "denied" ||
               status == "canceled"),
          "audit status");
    Check(record.Find("params") != nullptr, "audit params present");
  }
}

bool StartObserveClient(McpClient* client, const std::filesystem::path& root,
                        const std::string& audit_name,
                        const std::vector<std::string>& extra_args = {}) {
  std::vector<std::string> args = {
      "--stdio", "--session", "--mode", "observe", "--artifact-root",
      root.string(), "--audit", (root / audit_name).string(), "--actor",
      "mcp-observe-tester", "--session-id", "mcp-observe-session",
      "--max-wait-ms", "1000", "--max-requests-per-second", "100000"};
  args.insert(args.end(), extra_args.begin(), extra_args.end());
  std::string error;
  if (!client->Start(args, &error)) {
    Check(false, "start observe wenyi-mcp: " + error);
    return false;
  }
  return true;
}

void TestStaticBoundary() {
  const std::filesystem::path source = WY_SOURCE_DIR;
  // No MCP token in public C headers, ABI lock or core/runtime source.
  std::vector<std::string> public_and_core;
  for (const std::string& file :
       CollectFiles(source / "include" / "wenyi", {".h", ".hpp"})) {
    public_and_core.push_back(file);
  }
  for (const std::string& file :
       CollectFiles(source / "src" / "core", {".cpp", ".h"})) {
    public_and_core.push_back(file);
  }
  for (const std::string& file :
       CollectFiles(source / "src" / "app", {".cpp", ".h"})) {
    public_and_core.push_back(file);
  }
  for (const std::filesystem::path& file :
       std::vector<std::filesystem::path>{
           source / "abi" / "wenyi.api.lock.json",
           source / "abi" / "wenyi.api.txt"}) {
    std::string text;
    Check(mcp_test::ReadFileString(file, &text), "read ABI artifact " +
                                                     file.filename().string());
    Check(!mcp_test::ContainsTokenNoCase(text, "mcp"),
          "ABI artifact must not mention MCP: " + file.filename().string());
  }
  for (const std::string& file : public_and_core) {
    std::string text;
    Check(mcp_test::ReadFileString(file, &text), "read source " + file);
    Check(!mcp_test::ContainsTokenNoCase(text, "mcp"),
          "no MCP token in public/core source: " + file);
  }

  JsonValue lock;
  std::string lock_text;
  Check(mcp_test::ReadFileString(source / "abi" / "wenyi.api.lock.json",
                                 &lock_text) &&
            mcp_test::ParseDoc(lock_text, &lock),
        "parse ABI lock");
  const JsonValue* c_api = lock.Find("c_api");
  Check(c_api != nullptr && c_api->IsObject(), "ABI lock c_api object");
  if (c_api != nullptr && c_api->IsObject()) {
    auto count_symbols = [&](const char* key, size_t expected) {
      const JsonValue* array = c_api->Find(key);
      Check(array != nullptr && array->IsArray() &&
                array->array.size() == expected,
            std::string("ABI lock ") + key + " count " +
                std::to_string(expected));
    };
    count_symbols("app", 200);
    count_symbols("app_runtime", 123);
    count_symbols("diagnostics", 51);
  }

  // MCP tooling has no network dependency, no private core include and no
  // named-pipe listener of its own (only the opt-in inspector client).
  const std::vector<std::string> forbidden_network = {
      "winsock", "ws2_32", "ws2tcpip", "wsastartup", "af_inet",
      "sock_stream", "sock_dgram", "getaddrinfo", "winhttp", "wininet",
      "internetopen", "curl/", "http://", "https://", "createnamedpipe"};
  for (const std::string& file :
       CollectFiles(source / "tools" / "wenyi-mcp", {".cpp", ".h"})) {
    std::string text;
    Check(mcp_test::ReadFileString(file, &text), "read MCP source " + file);
    for (const std::string& token : forbidden_network) {
      Check(!mcp_test::ContainsNoCase(text, token),
            "MCP source has no network/listener token '" + token + "': " +
                file);
    }
    const std::vector<std::string> private_includes = {
        "../", "src/", "core/", "render/", "adapters/"};
    for (const std::string& line : mcp_test::SplitLines(text)) {
      const std::string trimmed = line;
      if (trimmed.find("#include") == std::string::npos) {
        continue;
      }
      for (const std::string& token : private_includes) {
        if (trimmed.find(token) != std::string::npos) {
          Check(false, "MCP source uses public headers only: " + file + " " +
                           trimmed);
        }
      }
    }
  }

  // CLI is opt-in stdio only.
  const mcp_test::RunResult no_stdio =
      mcp_test::RunProcess(WY_MCP_CLI_PATH, {"--session"});
  Check(no_stdio.started && no_stdio.exited && no_stdio.exit_code == 2,
        "--stdio is required (exit 2)");
  Check(mcp_test::ContainsNoCase(no_stdio.err, "--stdio is required"),
        "missing --stdio message");
  const mcp_test::RunResult help =
      mcp_test::RunProcess(WY_MCP_CLI_PATH, {"--help"});
  Check(help.started && help.exited && help.exit_code == 0,
        "--help exits 0");
  Check(mcp_test::ContainsNoCase(help.out, "local stdio only"),
        "--help documents local stdio only");
  Check(mcp_test::ContainsNoCase(help.out, "not part of any wenyi c abi") ||
            mcp_test::ContainsNoCase(help.out, "manual/diagnostics.md"),
        "--help points to MCP documentation");
  const mcp_test::RunResult bad_mode = mcp_test::RunProcess(
      WY_MCP_CLI_PATH, {"--stdio", "--session", "--mode", "root"});
  Check(bad_mode.started && bad_mode.exited && bad_mode.exit_code == 2,
        "unknown mode exits 2");

  mcp_test::TempDir audit_temp("wenyi-mcp-audit-fail");
  const std::filesystem::path audit_directory = audit_temp.path() / "audit-dir";
  std::error_code directory_error;
  std::filesystem::create_directories(audit_directory, directory_error);
  const mcp_test::RunResult audit_fail = mcp_test::RunProcess(
      WY_MCP_CLI_PATH,
      {"--stdio", "--session", "--artifact-root", audit_temp.path().string(),
       "--audit", audit_directory.string()},
      std::string(), 5000);
  Check(audit_fail.started && audit_fail.exited && audit_fail.exit_code == 4,
        "unopenable audit path fails startup with exit 4");
}

void TestObserveProtocol() {
  mcp_test::TempDir temp("wenyi-mcp-observe");
  const std::filesystem::path root = temp.path();
  McpClient client;
  if (!StartObserveClient(&client, root, "audit.jsonl")) {
    return;
  }

  JsonValue response;
  // Before initialize.
  Check(client.SendRequestWithId(1, "tools/list",
                                 JsonValue::Object({}), &response),
        "pre-init tools/list response");
  Check(RpcErrorCode(response) == -32002 &&
            RpcErrorDataCode(response) == "not_initialized",
        "pre-init request rejected with not_initialized");
  Check(client.SendRequestWithId(2, "resources/list",
                                 JsonValue::Object({}), &response),
        "pre-init resources/list response");
  Check(RpcErrorCode(response) == -32002, "pre-init resources rejected");

  // Malformed JSON and invalid envelopes.
  Check(client.WriteLine("{bad json"), "write malformed JSON");
  Check(client.ReadResponse(&response), "malformed JSON response");
  Check(RpcErrorCode(response) == -32700, "malformed JSON -> -32700");
  Check(response.Find("id") != nullptr && response.Find("id")->IsNull(),
        "parse error id null");
  Check(client.WriteLine("\"unterminated"), "write malformed string");
  Check(client.ReadResponse(&response), "malformed string response");
  Check(RpcErrorCode(response) == -32700, "malformed string -> -32700");
  Check(client.WriteLine("[1,2,3]"), "write JSON array request");
  Check(client.ReadResponse(&response), "array request response");
  Check(RpcErrorCode(response) == -32600, "array request -> -32600");
  Check(client.WriteLine("{\"jsonrpc\":\"1.0\",\"id\":1,\"method\":\"ping\"}"),
        "write bad jsonrpc");
  Check(client.ReadResponse(&response), "bad jsonrpc response");
  Check(RpcErrorCode(response) == -32600, "bad jsonrpc -> -32600");
  {
    std::string invalid_utf8 =
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\",\"params\":{"
        "\"x\":\"";
    invalid_utf8.push_back(static_cast<char>(0xC0));
    invalid_utf8.push_back(static_cast<char>(0xAF));
    invalid_utf8 += "\"}}";
    Check(client.WriteLine(invalid_utf8), "write invalid UTF-8 JSON");
    Check(client.ReadResponse(&response), "invalid UTF-8 response");
    Check(RpcErrorCode(response) == -32700,
          "invalid UTF-8 -> -32700 parse error");
  }
  Check(client.WriteLine(
            "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\",\"x\":1,"
            "\"x\":2}"),
        "write duplicate key JSON");
  Check(client.ReadResponse(&response), "duplicate key response");
  Check(RpcErrorCode(response) == -32700,
        "duplicate key -> -32700 parse error");
  Check(client.WriteLine(
            "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\","
            "\"params\":[]}"),
        "write ping array params");
  Check(client.ReadResponse(&response), "ping array params response");
  Check(RpcErrorCode(response) == 0 && response.Find("result") != nullptr,
        "ping accepts array params");
  // Ensure the array-params behavior above is specifically a ping exception;
  // non-ping methods must reject non-object params.
  Check(client.SendRequestWithId(
            3, "initialize",
            mcp_test::JsonOrNull("[]"), &response),
        "initialize array params response");
  Check(RpcErrorCode(response) == -32602,
        "initialize array params -> -32602");

  // Invalid initialize params.
  Check(client.SendRequestWithId(4, "initialize",
                                 JsonValue::Object({}), &response),
        "initialize missing params response");
  Check(RpcErrorCode(response) == -32602,
        "initialize missing protocolVersion -> -32602");
  Check(client.SendRequestWithId(
            5, "initialize",
            JsonValue::Object({{"protocolVersion", 1}}), &response),
        "initialize wrong protocolVersion type");
  Check(RpcErrorCode(response) == -32602,
        "initialize wrong protocolVersion -> -32602");
  Check(client.SendRequestWithId(
            6, "initialize",
            JsonValue::Object(
                {{"protocolVersion", "2024-11-05"},
                 {"capabilities", JsonValue::Array({})}}),
            &response),
        "initialize wrong capabilities type");
  Check(RpcErrorCode(response) == -32602,
        "initialize wrong capabilities -> -32602");
  Check(client.SendRequestWithId(
            7, "initialize",
            JsonValue::Object(
                {{"protocolVersion", "2024-11-05"},
                 {"capabilities", JsonValue::Object({})},
                 {"clientInfo", JsonValue::Array({})}}),
            &response),
        "initialize wrong clientInfo type");
  Check(RpcErrorCode(response) == -32602,
        "initialize wrong clientInfo -> -32602");

  // Proper initialize and capability negotiation.
  JsonValue init_result;
  {
    JsonValue params = JsonValue::Object(
        {{"protocolVersion", "2024-11-05"},
         {"capabilities", JsonValue::Object({})},
         {"clientInfo",
          JsonValue::Object({{"name", "wenyi-mcp-test"}, {"version", "1.0"}})}});
    Check(client.SendRequestWithId(8, "initialize", params, &response),
          "initialize response");
    const JsonValue* result = response.Find("result");
    Check(result != nullptr && result->IsObject(), "initialize result object");
    if (result != nullptr && result->IsObject()) {
      init_result = *result;
    }
  }
  std::string protocol;
  Check(mcp_test::GetString(init_result, "protocolVersion", &protocol) &&
            protocol == "2024-11-05",
        "initialize negotiates requested supported version");
  const JsonValue* server_info = init_result.Find("serverInfo");
  Check(server_info != nullptr && server_info->IsObject(), "serverInfo object");
  std::string server_name;
  std::string server_version;
  Check(server_info != nullptr &&
            mcp_test::GetString(*server_info, "name", &server_name) &&
            server_name == "wenyi-mcp",
        "serverInfo name");
  Check(server_info != nullptr &&
            mcp_test::GetString(*server_info, "version", &server_version) &&
            !server_version.empty(),
        "serverInfo version");
  const JsonValue* capabilities = init_result.Find("capabilities");
  Check(capabilities != nullptr && capabilities->IsObject(),
        "initialize capabilities object");
  if (capabilities != nullptr && capabilities->IsObject()) {
    const JsonValue* tools_cap = capabilities->Find("tools");
    const JsonValue* resources_cap = capabilities->Find("resources");
    Check(tools_cap != nullptr && tools_cap->IsObject(),
          "capabilities.tools advertised");
    Check(resources_cap != nullptr && resources_cap->IsObject(),
          "capabilities.resources advertised");
    bool list_changed = true;
    Check(tools_cap != nullptr &&
              mcp_test::GetBool(*tools_cap, "listChanged", &list_changed) &&
              !list_changed,
          "tools.listChanged=false");
    bool subscribe = true;
    Check(resources_cap != nullptr &&
              mcp_test::GetBool(*resources_cap, "subscribe", &subscribe) &&
              !subscribe,
          "resources.subscribe=false");
  }
  std::string instructions;
  Check(mcp_test::GetString(init_result, "instructions", &instructions) &&
            mcp_test::ContainsNoCase(instructions, "effective mode: observe") &&
            mcp_test::ContainsNoCase(instructions,
                                     "not part of any wenyi c abi"),
        "initialize instructions advertise mode/ABI boundary");

  Check(client.SendRequestWithId(9, "initialize",
                                 JsonValue::Object({
                                     {"protocolVersion", "2024-11-05"}}),
                                 &response),
        "duplicate initialize response");
  Check(RpcErrorCode(response) == -32600 &&
            RpcErrorDataCode(response) == "already_initialized",
        "duplicate initialize rejected");

  // Server requires initialized notification before normal requests.
  Check(client.SendRequestWithId(10, "tools/list",
                                 JsonValue::Object({}), &response),
        "tools/list before initialized");
  Check(RpcErrorCode(response) == -32002 &&
            RpcErrorDataCode(response) == "not_initialized",
        "tools/list before initialized rejected");
  Check(client.SendNotification("notifications/initialized",
                                JsonValue::Object({})),
        "send initialized notification");
  Check(client.SendRequestWithId(11, "ping", JsonValue::Object({}), &response),
        "ping after initialized");
  Check(RpcErrorCode(response) == 0 && response.Find("result") != nullptr,
        "ping succeeds");

  // tools/list metadata and capability advertisement.
  JsonValue tools_list;
  Check(client.SendRequestWithId(12, "tools/list", JsonValue::Object({}),
                                 &tools_list),
        "tools/list response");
  const JsonValue* tools_result = tools_list.Find("result");
  const JsonValue* tools = tools_result == nullptr
                               ? nullptr
                               : tools_result->Find("tools");
  Check(tools != nullptr && tools->IsArray(), "tools/list tools array");
  const std::vector<std::string> required_tools = {
      "wenyi.snapshot",
      "wenyi.info",
      "wenyi.automation.query",
      "wenyi.automation.invoke",
      "wenyi.debug.state",
      "wenyi.debug.pause",
      "wenyi.debug.resume",
      "wenyi.debug.step",
      "wenyi.breakpoint.add",
      "wenyi.breakpoint.remove",
      "wenyi.breakpoint.clear",
      "wenyi.breakpoint.list",
      "wenyi.watch.add",
      "wenyi.watch.remove",
      "wenyi.watch.clear",
      "wenyi.watch.list",
      "wenyi.wait",
      "wenyi.inject",
      "wenyi.replay.run",
      "wenyi.replay.state",
      "wenyi.diff",
      "wenyi.image.diff",
      "wenyi.capture",
      "wenyi.bundle",
      "wenyi.replay.record.start",
      "wenyi.replay.record.stop",
      "wenyi.stack",
      "wenyi.error.context"};
  Check(tools != nullptr && tools->array.size() >= required_tools.size(),
        "tools/list has all catalog tools");
  for (const std::string& name : required_tools) {
    Check(FindToolSpec(tools_list, name) != nullptr,
          "tools/list contains " + name);
  }
  if (tools != nullptr && tools->IsArray()) {
    for (const JsonValue& tool : tools->array) {
      std::string name;
      std::string title;
      std::string description;
      Check(mcp_test::GetString(tool, "name", &name) && !name.empty(),
            "tool name");
      Check(mcp_test::GetString(tool, "title", &title) && !title.empty(),
            "tool title " + name);
      Check(mcp_test::GetString(tool, "description", &description) &&
                !description.empty(),
            "tool description " + name);
      const JsonValue* schema = tool.Find("inputSchema");
      Check(schema != nullptr && schema->IsObject(), "inputSchema " + name);
      const JsonValue* annotations = tool.Find("annotations");
      Check(annotations != nullptr && annotations->IsObject(),
            "annotations " + name);
      if (annotations != nullptr && annotations->IsObject()) {
        bool open_world = true;
        Check(mcp_test::GetBool(*annotations, "openWorldHint", &open_world) &&
                  !open_world,
              "openWorldHint=false " + name);
      }
      const JsonValue* meta = tool.Find("_meta");
      Check(meta != nullptr && meta->IsObject(), "_meta " + name);
      if (meta != nullptr && meta->IsObject()) {
        std::string required_mode;
        std::string command;
        std::string schema_ref;
        Check(mcp_test::GetString(*meta, "wenyi/requiredMode",
                                  &required_mode) &&
                  (required_mode == "observe" ||
                   required_mode == "control" || required_mode == "admin"),
              "requiredMode " + name);
        Check(mcp_test::GetString(*meta, "wenyi/command", &command) &&
                  !command.empty(),
              "command " + name);
        Check(mcp_test::GetString(*meta, "wenyi/schemaRef", &schema_ref) &&
                  !schema_ref.empty(),
              "schemaRef " + name);
        bool allowed = true;
        Check(mcp_test::GetBool(*meta, "wenyi/allowed", &allowed),
              "allowed flag " + name);
        if (required_mode == "observe") {
          Check(allowed, "observe tool allowed in observe: " + name);
        } else {
          Check(!allowed, "non-observe tool flagged not allowed: " + name);
        }
      }
    }
  }
  const JsonValue* pause_tool = FindToolSpec(tools_list, "wenyi.debug.pause");
  Check(pause_tool != nullptr, "pause tool present");
  if (pause_tool != nullptr) {
    const JsonValue* schema = pause_tool->Find("inputSchema");
    const JsonValue* props = schema == nullptr ? nullptr : schema->Find("properties");
    const JsonValue* pause = props == nullptr ? nullptr : props->Find("pause");
    const JsonValue* pause_props =
        pause == nullptr ? nullptr : pause->Find("properties");
    Check(pause_props != nullptr && pause_props->Find("id") != nullptr,
          "pause schema advertises id");
    Check(pause_props != nullptr && pause_props->Find("target") == nullptr,
          "pause schema does not advertise target");
  }
  const JsonValue* wait_tool = FindToolSpec(tools_list, "wenyi.wait");
  Check(wait_tool != nullptr && wait_tool->Find("inputSchema") != nullptr,
        "wait tool present");

  // resources/list and resources/templates/list.
  JsonValue resources_list;
  Check(client.SendRequestWithId(13, "resources/list", JsonValue::Object({}),
                                 &resources_list),
        "resources/list response");
  const JsonValue* res_result = resources_list.Find("result");
  const JsonValue* resources = res_result == nullptr
                                   ? nullptr
                                   : res_result->Find("resources");
  Check(resources != nullptr && resources->IsArray(),
        "resources/list resources array");
  std::vector<std::string> uris;
  if (resources != nullptr && resources->IsArray()) {
    for (const JsonValue& resource : resources->array) {
      std::string uri;
      std::string name;
      std::string mime;
      Check(mcp_test::GetString(resource, "uri", &uri) && !uri.empty(),
            "resource uri");
      Check(mcp_test::GetString(resource, "name", &name) && !name.empty(),
            "resource name " + uri);
      Check(mcp_test::GetString(resource, "mimeType", &mime) &&
                mime == "application/json",
            "resource mimeType " + uri);
      Check(resource.Find("_meta") != nullptr,
            "resource _meta " + uri);
      uris.push_back(uri);
    }
  }
  const std::vector<std::string> required_uris = {
      "wenyi://session/environment",
      "wenyi://session/capabilities",
      "wenyi://session/inspector",
      "wenyi://session/bundles",
      "wenyi://schemas/index",
      "wenyi://core/scene",
      "wenyi://core/display",
      "wenyi://core/automation",
      "wenyi://runtime/stores",
      "wenyi://runtime/router",
      "wenyi://runtime/tasks"};
  for (const std::string& uri : required_uris) {
    Check(std::find(uris.begin(), uris.end(), uri) != uris.end(),
          "resources/list contains " + uri);
  }
  Check(uris.size() == 39, "resources/list count 39");
  Check(std::is_sorted(uris.begin(), uris.end()),
        "resources/list sorted by URI");
  for (const char* schema_file : {
           "wenyi.core.snapshot.v1.schema.json",
           "wenyi.runtime.snapshot.v1.schema.json",
           "wenyi.automation.v1.schema.json",
           "wenyi.debug.v1.schema.json",
           "wenyi.diff.v1.schema.json",
           "wenyi.bundle.v1.schema.json",
           "wenyi.mcp.v1.schema.json"}) {
    Check(std::find(uris.begin(), uris.end(),
                    "wenyi://schemas/" + std::string(schema_file)) !=
              uris.end(),
          "resources/list contains schema " + std::string(schema_file));
  }

  JsonValue templates_list;
  Check(client.SendRequestWithId(14, "resources/templates/list",
                                 JsonValue::Object({}), &templates_list),
        "resources/templates/list response");
  const JsonValue* templates_result = templates_list.Find("result");
  const JsonValue* templates = templates_result == nullptr
                                   ? nullptr
                                   : templates_result->Find("resourceTemplates");
  Check(templates != nullptr && templates->IsArray() &&
            templates->array.size() == 1,
        "one resource template");
  if (templates != nullptr && templates->IsArray() && !templates->array.empty()) {
    std::string uri_template;
    Check(mcp_test::GetString(templates->array[0], "uriTemplate",
                              &uri_template) &&
              uri_template == "wenyi://session/bundles/{bundle_id}",
          "bundle resource template advertised");
  }

  // Read every advertised static resource and validate envelopes.
  std::vector<std::pair<std::string, JsonValue>> resource_data;
  int next_request_id = 20;
  for (const std::string& uri : uris) {
    JsonValue read_response;
    Check(client.SendRequestWithId(
              next_request_id++, "resources/read",
              JsonValue::Object({{"uri", uri}}), &read_response),
          "resources/read " + uri);
    const JsonValue* result = read_response.Find("result");
    const JsonValue* contents =
        result == nullptr ? nullptr : result->Find("contents");
    bool parsed_envelope = false;
    JsonValue envelope;
    if (contents != nullptr && contents->IsArray() &&
        contents->array.size() == 1) {
      const JsonValue& item = contents->array[0];
      std::string item_uri;
      std::string item_mime;
      std::string text;
      Check(mcp_test::GetString(item, "uri", &item_uri) && item_uri == uri,
            "resource response uri " + uri);
      Check(mcp_test::GetString(item, "mimeType", &item_mime) &&
                item_mime == "application/json",
            "resource response mimeType " + uri);
      Check(mcp_test::GetString(item, "text", &text),
            "resource response text " + uri);
      if (mcp_test::ParseDoc(text, &envelope)) {
        parsed_envelope = true;
      }
    }
    Check(parsed_envelope, "resource envelope parses " + uri);
    if (parsed_envelope) {
      std::string schema;
      int64_t version = 0;
      bool ok = false;
      std::string envelope_uri;
      std::string mode;
      std::string schema_ref;
      Check(mcp_test::GetString(envelope, "schema", &schema) &&
                schema == "wenyi.mcp.resource",
            "resource schema " + uri);
      Check(mcp_test::GetInt64(envelope, "schema_version", &version) &&
                version == 1,
            "resource schema_version " + uri);
      Check(mcp_test::GetBool(envelope, "ok", &ok) && ok,
            "resource ok " + uri);
      Check(mcp_test::GetString(envelope, "uri", &envelope_uri) &&
                envelope_uri == uri,
            "resource envelope uri " + uri);
      Check(mcp_test::GetString(envelope, "mode", &mode) && mode == "observe",
            "resource mode " + uri);
      Check(mcp_test::GetString(envelope, "schema_ref", &schema_ref) &&
                !schema_ref.empty(),
            "resource schema_ref " + uri);
      Check(envelope.Find("data") != nullptr, "resource data " + uri);
      resource_data.emplace_back(uri, envelope);
    }
  }

  const JsonValue* env_envelope =
      FindResourceEnvelope(resource_data, "wenyi://session/environment");
  Check(env_envelope != nullptr, "environment resource read");
  if (env_envelope != nullptr) {
    const JsonValue* data = env_envelope->Find("data");
    std::string schema;
    Check(data != nullptr &&
              mcp_test::GetString(*data, "schema", &schema) &&
              schema == "wenyi.diagnostics.info",
          "environment data schema");
  }
  const JsonValue* cap_envelope =
      FindResourceEnvelope(resource_data, "wenyi://session/capabilities");
  Check(cap_envelope != nullptr, "capabilities resource read");
  if (cap_envelope != nullptr) {
    const JsonValue* data = cap_envelope->Find("data");
    std::string schema;
    std::string mode;
    int64_t version = 0;
    Check(data != nullptr &&
              mcp_test::GetString(*data, "schema", &schema) &&
              schema == "wenyi.mcp.capabilities",
          "capabilities schema");
    Check(data != nullptr &&
              mcp_test::GetInt64(*data, "schema_version", &version) &&
              version == 1,
          "capabilities schema_version 1");
    Check(data != nullptr && mcp_test::GetString(*data, "mode", &mode) &&
              mode == "observe",
          "capabilities effective mode observe");
    const JsonValue* transport =
        data == nullptr ? nullptr : data->Find("transport");
    std::string transport_type;
    bool network = true;
    bool opt_in = false;
    std::string target;
    Check(transport != nullptr &&
              mcp_test::GetString(*transport, "type", &transport_type) &&
              transport_type == "stdio",
          "capabilities transport stdio");
    Check(transport != nullptr &&
              mcp_test::GetBool(*transport, "network", &network) && !network,
          "capabilities network=false");
    Check(transport != nullptr &&
              mcp_test::GetBool(*transport, "opt_in", &opt_in) && opt_in,
          "capabilities opt_in=true");
    Check(transport != nullptr &&
              mcp_test::GetString(*transport, "target", &target) &&
              target == "session",
          "capabilities target session");
    const JsonValue* audit = data == nullptr ? nullptr : data->Find("audit");
    bool audit_enabled = false;
    std::string audit_params;
    Check(audit != nullptr &&
              mcp_test::GetBool(*audit, "enabled", &audit_enabled) &&
              audit_enabled,
          "capabilities audit enabled");
    Check(audit != nullptr &&
              mcp_test::GetString(*audit, "params", &audit_params) &&
              audit_params == "redacted",
          "capabilities audit params redacted");
    const JsonValue* redaction =
        data == nullptr ? nullptr : data->Find("redaction");
    std::string secure_text;
    Check(redaction != nullptr &&
              mcp_test::GetString(*redaction, "secure_text", &secure_text) &&
              secure_text == "[redacted]",
          "capabilities secure_text redaction");
    const JsonValue* limits = data == nullptr ? nullptr : data->Find("limits");
    Check(limits != nullptr && limits->IsObject(), "capabilities limits");
    const JsonValue* takeover =
        data == nullptr ? nullptr : data->Find("takeover");
    bool takeover_active = true;
    Check(takeover != nullptr &&
              mcp_test::GetBool(*takeover, "active", &takeover_active) &&
              !takeover_active,
          "capabilities takeover inactive");
    const JsonValue* cap_tools =
        data == nullptr ? nullptr : data->Find("tools");
    Check(cap_tools != nullptr && cap_tools->IsArray() &&
              cap_tools->array.size() >= required_tools.size(),
          "capabilities tools array");
    const JsonValue* cap_resources =
        data == nullptr ? nullptr : data->Find("resources");
    Check(cap_resources != nullptr && cap_resources->IsArray() &&
              cap_resources->array.size() == uris.size(),
          "capabilities resources array");
    const JsonValue* diagnostics =
        data == nullptr ? nullptr : data->Find("diagnostics");
    std::string diag_schema;
    Check(diagnostics != nullptr &&
              mcp_test::GetString(*diagnostics, "schema", &diag_schema) &&
              diag_schema == "wenyi.diagnostics.info",
          "capabilities embeds diagnostics info");
  }
  const JsonValue* inspector_envelope =
      FindResourceEnvelope(resource_data, "wenyi://session/inspector");
  Check(inspector_envelope != nullptr, "inspector resource read");
  if (inspector_envelope != nullptr) {
    const JsonValue* data = inspector_envelope->Find("data");
    std::string schema;
    Check(data != nullptr &&
              mcp_test::GetString(*data, "schema", &schema) &&
              schema == "wenyi.debug.state",
          "inspector data schema");
  }
  const JsonValue* bundles_envelope =
      FindResourceEnvelope(resource_data, "wenyi://session/bundles");
  Check(bundles_envelope != nullptr, "bundles resource read");
  if (bundles_envelope != nullptr) {
    const JsonValue* data = bundles_envelope->Find("data");
    std::string schema;
    int64_t count = -1;
    Check(data != nullptr &&
              mcp_test::GetString(*data, "schema", &schema) &&
              schema == "wenyi.mcp.bundles",
          "bundles index schema");
    Check(data != nullptr && mcp_test::GetInt64(*data, "count", &count) &&
              count == 0,
          "bundles index initially empty");
  }
  const JsonValue* schema_index_envelope =
      FindResourceEnvelope(resource_data, "wenyi://schemas/index");
  Check(schema_index_envelope != nullptr, "schemas index read");
  if (schema_index_envelope != nullptr) {
    const JsonValue* data = schema_index_envelope->Find("data");
    const JsonValue* items = data == nullptr ? nullptr : data->Find("items");
    Check(items != nullptr && items->IsArray() && items->array.size() == 7,
          "schema index has 7 schemas");
  }
  const JsonValue* core_scene_resource =
      FindResourceEnvelope(resource_data, "wenyi://core/scene");
  const JsonValue* runtime_stores_resource =
      FindResourceEnvelope(resource_data, "wenyi://runtime/stores");
  Check(core_scene_resource != nullptr &&
            core_scene_resource->Find("data") != nullptr,
        "core scene resource data");
  Check(runtime_stores_resource != nullptr &&
            runtime_stores_resource->Find("data") != nullptr,
        "runtime stores resource data");
  const JsonValue* mcp_schema_resource =
      FindResourceEnvelope(resource_data,
                           "wenyi://schemas/wenyi.mcp.v1.schema.json");
  Check(mcp_schema_resource != nullptr, "MCP schema resource read");
  if (mcp_schema_resource != nullptr) {
    const JsonValue* data = mcp_schema_resource->Find("data");
    std::string title;
    Check(data != nullptr && mcp_test::GetString(*data, "title", &title) &&
              mcp_test::ContainsNoCase(title, "mcp"),
          "MCP schema resource content");
  }

  // Observe allows read-only tools.
  auto expect_tool_ok = [&](const std::string& tool, const JsonValue& args,
                            JsonValue* result_out, JsonValue* envelope_out) {
    JsonValue tool_response;
    Check(client.CallTool(tool, args, &tool_response),
          "tool call transport " + tool);
    JsonValue structured;
    bool is_error = true;
    const bool decoded = DecodeToolCall(tool_response, &structured, &is_error);
    Check(decoded, "tool envelope decodes " + tool);
    if (!decoded) {
      std::fprintf(stderr, "  raw response: %s\n",
                   mcp_test::JsonCompact(tool_response).c_str());
      return false;
    }
    Check(!is_error, "tool ok " + tool);
    Check(structured.Find("schema") != nullptr &&
              structured.Find("schema_version") != nullptr,
          "tool schema version " + tool);
    if (result_out != nullptr) {
      if (!mcp_test::ToolResult(structured, result_out)) {
        *result_out = structured;
      }
    }
    if (envelope_out != nullptr) {
      *envelope_out = structured;
    }
    return !is_error;
  };

  JsonValue info_result;
  Check(expect_tool_ok("wenyi.info", JsonValue::Object({}), &info_result,
                       nullptr),
        "observe wenyi.info allowed");
  std::string schema;
  Check(mcp_test::GetString(info_result, "schema", &schema) &&
            schema == "wenyi.diagnostics.info",
        "info result schema");

  JsonValue scene_result;
  Check(expect_tool_ok("wenyi.snapshot",
                       JsonValue::Object(
                           {{"kind", "core"}, {"category", "scene"}}),
                       &scene_result, nullptr),
        "observe snapshot scene allowed");
  Check(mcp_test::GetString(scene_result, "schema", &schema) &&
            schema == "wenyi.core.snapshot",
        "snapshot scene schema");
  if (core_scene_resource != nullptr) {
    Check(mcp_test::JsonEqual(scene_result,
                             *core_scene_resource->Find("data")),
          "snapshot tool matches core scene resource data");
  }
  JsonValue stores_result;
  Check(expect_tool_ok("wenyi.snapshot",
                       JsonValue::Object(
                           {{"kind", "runtime"}, {"category", "stores"}}),
                       &stores_result, nullptr),
        "observe snapshot runtime stores allowed");
  Check(mcp_test::GetString(stores_result, "schema", &schema) &&
            schema == "wenyi.runtime.snapshot",
        "snapshot runtime schema");
  if (runtime_stores_resource != nullptr) {
    Check(mcp_test::JsonEqual(
              stores_result, *runtime_stores_resource->Find("data")),
          "snapshot tool matches runtime stores resource data");
  }
  JsonValue automation_result;
  Check(expect_tool_ok("wenyi.automation.query",
                       JsonValue::Object({{"role", "button"}}),
                       &automation_result, nullptr),
        "observe automation.query allowed");
  Check(mcp_test::ContainsNoCase(mcp_test::JsonCompact(automation_result),
                                 "action.save"),
        "automation.query finds action.save");
  JsonValue state_result;
  Check(expect_tool_ok("wenyi.debug.state", JsonValue::Object({}),
                       &state_result, nullptr),
        "observe debug.state allowed");
  bool paused = true;
  Check(mcp_test::GetBool(state_result, "paused", &paused) && !paused,
        "debug.state initially running");
  JsonValue breakpoints_result;
  Check(expect_tool_ok("wenyi.breakpoint.list", JsonValue::Object({}),
                       &breakpoints_result, nullptr),
        "observe breakpoint.list allowed");
  JsonValue watches_result;
  Check(expect_tool_ok("wenyi.watch.list", JsonValue::Object({}),
                       &watches_result, nullptr),
        "observe watch.list allowed");
  JsonValue replay_state;
  Check(expect_tool_ok("wenyi.replay.state", JsonValue::Object({}),
                       &replay_state, nullptr),
        "observe replay.state allowed");
  JsonValue stack_result;
  Check(expect_tool_ok("wenyi.stack",
                       JsonValue::Object({{"max_frames", 4}}), &stack_result,
                       nullptr),
        "observe stack allowed");
  Check(mcp_test::GetString(stack_result, "schema", &schema) &&
            schema == "wenyi.stack",
        "stack schema");
  JsonValue error_context_result;
  Check(expect_tool_ok("wenyi.error.context", JsonValue::Object({}),
                       &error_context_result, nullptr),
        "observe error.context allowed");
  JsonValue diff_result;
  Check(expect_tool_ok(
            "wenyi.diff",
            JsonValue::Object(
                {{"before", mcp_test::JsonOrNull("{\"a\":1,\"b\":{\"c\":2}}")},
                 {"after", mcp_test::JsonOrNull("{\"a\":2,\"b\":{\"c\":2}}")},
                 {"ignore", JsonValue::Array({"b/**"})}}),
            &diff_result, nullptr),
        "observe diff allowed");
  bool equal = true;
  Check(mcp_test::GetBool(diff_result, "equal", &equal) && !equal,
        "diff reports change even with ignore path");

  // Tiny BMPs under artifact root make image.diff observable in observe mode.
  mcp_test::WriteTinyBmp(root / "observe-before.bmp");
  mcp_test::WriteTinyBmp(root / "observe-after.bmp");
  JsonValue image_diff_result;
  Check(expect_tool_ok(
            "wenyi.image.diff",
            JsonValue::Object({{"before_path", "observe-before.bmp"},
                               {"after_path", "observe-after.bmp"},
                               {"tolerance", 0}}),
            &image_diff_result, nullptr),
        "observe image.diff allowed");
  Check(mcp_test::GetString(image_diff_result, "schema", &schema) &&
            schema == "wenyi.image.diff",
        "image.diff schema");
  Check(mcp_test::GetBool(image_diff_result, "equal", &equal) && equal,
        "identical BMPs compare equal");

  // Observe rejects every control/admin tool explicitly without side effects.
  const std::vector<std::pair<std::string, JsonValue>> denied_tools = {
      {"wenyi.automation.invoke",
       JsonValue::Object({{"automation_id", "greeting.text"},
                          {"action", "set_value"},
                          {"value", "observe-denied-secret"}})},
      {"wenyi.debug.pause", JsonValue::Object({})},
      {"wenyi.debug.resume", JsonValue::Object({})},
      {"wenyi.debug.step", JsonValue::Object({{"kind", "frame"}})},
      {"wenyi.breakpoint.add",
       JsonValue::Object({{"domain", "component"}, {"target", 2}})},
      {"wenyi.breakpoint.remove", JsonValue::Object({{"target", 1}})},
      {"wenyi.breakpoint.clear", JsonValue::Object({})},
      {"wenyi.watch.add",
       JsonValue::Object(
           {{"label", "w"},
            {"condition", mcp_test::JsonOrNull("{\"source\":\"frame\"}")}})},
      {"wenyi.watch.remove", JsonValue::Object({{"target", 1}})},
      {"wenyi.watch.clear", JsonValue::Object({})},
      {"wenyi.wait", JsonValue::Object({{"condition", "settled"}})},
      {"wenyi.inject",
       JsonValue::Object(
           {{"kind", "text"}, {"text", "observe-inject-secret"}})},
      {"wenyi.replay.run",
       JsonValue::Object({{"jsonl", "observe-replay-secret"}})},
      {"wenyi.capture", JsonValue::Object({{"path", "blocked.bmp"}})},
      {"wenyi.bundle", JsonValue::Object({{"path", "blocked-bundle"}})},
      {"wenyi.replay.record.start",
       JsonValue::Object({{"path", "blocked.jsonl"}})},
      {"wenyi.replay.record.stop", JsonValue::Object({})}};
  for (const auto& entry : denied_tools) {
    JsonValue tool_response;
    Check(client.CallTool(entry.first, entry.second, &tool_response),
          "denied tool transport " + entry.first);
    Check(mcp_test::ToolDenied(tool_response, "permission_denied"),
          "observe rejects " + entry.first + " with permission_denied");
    Check(!std::filesystem::exists(root / "blocked.bmp"),
          "observe did not write capture");
    Check(!std::filesystem::exists(root / "blocked-bundle"),
          "observe did not write bundle");
    Check(!std::filesystem::exists(root / "blocked.jsonl"),
          "observe did not write recording");
    JsonValue structured;
    bool is_error = false;
    if (DecodeToolCall(tool_response, &structured, &is_error)) {
      std::string mode;
      std::string required;
      Check(mcp_test::GetString(structured, "mode", &mode) &&
                mode == "observe",
            "denied envelope mode observe " + entry.first);
      Check(mcp_test::GetString(structured, "required_mode", &required) &&
                (required == "control" || required == "admin"),
            "denied envelope required mode " + entry.first);
      const JsonValue* error = structured.Find("error");
      std::string error_mode;
      Check(error != nullptr &&
                mcp_test::GetString(*error, "mode", &error_mode) &&
                error_mode == "observe",
            "denied error mode observe " + entry.first);
    }
  }

  // Unknown methods, unknown tools and invalid params.
  JsonValue method_response;
  Check(client.SendRequestWithId(500, "bogus/method", JsonValue::Object({}),
                                 &method_response),
        "unknown method response");
  Check(RpcErrorCode(method_response) == -32601,
        "unknown method -> -32601");
  Check(client.SendRequestWithId(501, "prompts/list", JsonValue::Object({}),
                                 &method_response),
        "prompts/list unsupported response");
  Check(RpcErrorCode(method_response) == -32601,
        "prompts/list unsupported -> -32601");
  Check(client.SendRequestWithId(502, "tools/list",
                                 mcp_test::JsonOrNull("[]"),
                                 &method_response),
        "tools/list array params response");
  Check(RpcErrorCode(method_response) == -32602,
        "tools/list non-object params -> -32602");
  Check(client.SendRequestWithId(503, "tools/call", JsonValue::Object({}),
                                 &method_response),
        "tools/call missing name response");
  Check(RpcErrorCode(method_response) == -32602,
        "tools/call missing name -> -32602");
  Check(client.SendRequestWithId(
            504, "tools/call",
            JsonValue::Object(
                {{"name", "wenyi.info"}, {"arguments", JsonValue::Array({})}}),
            &method_response),
        "tools/call non-object args response");
  Check(RpcErrorCode(method_response) == -32602,
        "tools/call non-object arguments -> -32602");
  Check(client.SendRequestWithId(
            505, "tools/call",
            JsonValue::Object({{"name", "wenyi.unknown"},
                               {"arguments", JsonValue::Object({})}}),
            &method_response),
        "unknown tool response");
  Check(RpcErrorCode(method_response) == -32602 &&
            RpcErrorDataCode(method_response) == "unknown_tool",
        "unknown tool -> -32602 unknown_tool");
  Check(client.SendRequestWithId(
            506, "resources/read", JsonValue::Object({}), &method_response),
        "resources/read missing uri response");
  Check(RpcErrorCode(method_response) == -32602,
        "resources/read missing uri -> -32602");
  Check(client.SendRequestWithId(
            507, "resources/read",
            JsonValue::Object({{"uri", "wenyi://core/nope"}}),
            &method_response),
        "resources/read unknown resource response");
  Check(RpcErrorCode(method_response) == -32602 &&
            RpcErrorDataCode(method_response) == "unknown_resource",
        "unknown resource -> -32602 unknown_resource");
  Check(client.SendRequestWithId(
            508, "resources/read",
            JsonValue::Object({{"uri", "wenyi://schemas/nope.json"}}),
            &method_response),
        "resources/read unknown schema response");
  Check(RpcErrorCode(method_response) == -32602,
        "unknown schema -> -32602");

  const std::vector<std::pair<std::string, JsonValue>> invalid_observe = {
      {"wenyi.snapshot", JsonValue::Object({})},
      {"wenyi.snapshot", JsonValue::Object({{"category", "nope"}})},
      {"wenyi.snapshot",
       JsonValue::Object({{"kind", "core"},
                          {"category", "scene"},
                          {"extra", 1}})},
      {"wenyi.info", JsonValue::Object({{"unexpected", true}})},
      {"wenyi.automation.query", JsonValue::Object({{"limit", 2000}})},
      {"wenyi.diff", JsonValue::Object({{"before", mcp_test::JsonOrNull("1")}})},
      {"wenyi.image.diff",
       JsonValue::Object({{"before_path", "a.bmp"}})},
      {"wenyi.image.diff",
       JsonValue::Object({{"before_path", "../a.bmp"},
                          {"after_path", "b.bmp"}})},
      {"wenyi.stack", JsonValue::Object({{"max_frames", 0}})},
      {"wenyi.stack", JsonValue::Object({{"max_frames", 1000}})},
      {"wenyi.error.context", JsonValue::Object({{"extra", 1}})}};
  for (const auto& entry : invalid_observe) {
    JsonValue tool_response;
    Check(client.CallTool(entry.first, entry.second, &tool_response),
          "invalid args transport " + entry.first);
    JsonValue structured;
    bool is_error = false;
    Check(DecodeToolCall(tool_response, &structured, &is_error) && is_error,
          "invalid observe args returns tool error " + entry.first);
    const JsonValue* error = structured.Find("error");
    std::string code;
    Check(error != nullptr &&
              mcp_test::GetString(*error, "code", &code) &&
              code == "invalid_arguments",
          "invalid observe args code " + entry.first);
  }

  // Cancellation notification for an unknown request is ignored; server stays
  // healthy. Real in-flight cancellation is tested through the pipe target.
  Check(client.SendNotification(
            "notifications/cancelled",
            JsonValue::Object({{"requestId", 999999},
                               {"reason", "not in flight"}})),
        "cancel unknown request notification");
  Check(client.SendRequestWithId(600, "ping", JsonValue::Object({}), &response),
        "ping after unknown cancellation");
  Check(RpcErrorCode(response) == 0, "server alive after cancellation notice");

  // Audit log records denials, redacts secrets and stays under artifact root.
  const std::filesystem::path audit_path = root / "audit.jsonl";
  Check(std::filesystem::exists(audit_path), "observe audit log created");
  const std::vector<JsonValue> audit_records =
      mcp_test::ReadJsonlFile(audit_path);
  Check(audit_records.size() == denied_tools.size(),
        "observe audit has one record per denied control/admin call");
  CheckAuditBasics(audit_records, "mcp-observe-tester", "mcp-observe-session",
                   "observe");
  std::string audit_text;
  Check(mcp_test::ReadFileString(audit_path, &audit_text),
        "read observe audit log");
  Check(audit_text.find("observe-denied-secret") == std::string::npos,
        "observe audit redacts automation value secret");
  Check(audit_text.find("observe-inject-secret") == std::string::npos,
        "observe audit redacts inject text secret");
  Check(audit_text.find("observe-replay-secret") == std::string::npos,
        "observe audit redacts replay jsonl secret");
  Check(audit_text.find(mcp_test::Utf8ToLowerPath(root)) ==
            std::string::npos,
        "observe audit does not contain artifact root path");
  bool saw_denied = false;
  for (const JsonValue& record : audit_records) {
    std::string status;
    std::string error_code;
    mcp_test::GetString(record, "status", &status);
    mcp_test::GetString(record, "error_code", &error_code);
    if (status == "denied" && error_code == "permission_denied") {
      saw_denied = true;
    }
    const JsonValue* params = record.Find("params");
    Check(params != nullptr, "audit params object");
  }
  Check(saw_denied, "audit records permission_denied denials");

  int exit_code = -1;
  Check(client.CloseClean(&exit_code), "clean EOF shutdown");
  Check(exit_code == 0, "observe server exit code 0");
  Check(!client.IsRunning(), "observe server process exited");
}

void TestControlMode() {
  mcp_test::TempDir temp("wenyi-mcp-control");
  const std::filesystem::path root = temp.path();
  const std::filesystem::path takeover_file = root / "takeover.marker";
  McpClient client;
  const std::vector<std::string> args = {
      "--stdio", "--session", "--mode", "control", "--artifact-root",
      root.string(), "--audit", (root / "audit.jsonl").string(),
      "--takeover-file", takeover_file.string(), "--actor",
      "mcp-control-tester", "--session-id", "mcp-control-session",
      "--max-wait-ms", "1000", "--max-requests-per-second", "100000"};
  std::string start_error;
  Check(client.Start(args, &start_error),
        "start control wenyi-mcp: " + start_error);
  if (!start_error.empty()) {
    return;
  }
  Check(client.Initialize(), "control initialize");

  auto call_ok = [&](const std::string& tool, const JsonValue& args_value,
                     JsonValue* result_out) {
    JsonValue response;
    Check(client.CallTool(tool, args_value, &response),
          "control call transport " + tool);
    JsonValue structured;
    bool is_error = true;
    const bool decoded = DecodeToolCall(response, &structured, &is_error);
    Check(decoded, "control envelope decodes " + tool);
    if (!decoded) {
      std::fprintf(stderr, "  raw response: %s\n",
                   mcp_test::JsonCompact(response).c_str());
      return false;
    }
    Check(!is_error, "control tool ok " + tool);
    std::string mode;
    std::string required;
    Check(mcp_test::GetString(structured, "mode", &mode) && mode == "control",
          "control envelope mode " + tool);
    Check(mcp_test::GetString(structured, "required_mode", &required),
          "control envelope required_mode " + tool);
    if (result_out != nullptr) {
      if (!mcp_test::ToolResult(structured, result_out)) {
        *result_out = structured;
      }
    }
    return !is_error;
  };

  // Observe tools remain available in control mode.
  JsonValue snapshot_result;
  Check(call_ok("wenyi.snapshot",
                JsonValue::Object(
                    {{"kind", "core"}, {"category", "scene"}}),
                &snapshot_result),
        "control snapshot allowed");

  // Automation invoke/query goes through the normal component action path.
  JsonValue invoke_result;
  Check(call_ok("wenyi.automation.invoke",
                JsonValue::Object(
                    {{"automation_id", "greeting.text"},
                     {"action", "set_value"},
                     {"value", "control-updated-secret"}}),
                &invoke_result),
        "control automation.invoke allowed");
  JsonValue query_result;
  Check(call_ok("wenyi.automation.query",
                JsonValue::Object({{"automation_id", "greeting.text"}}),
                &query_result),
        "control automation.query allowed");
  Check(mcp_test::ContainsNoCase(mcp_test::JsonCompact(query_result),
                                 "control-updated-secret"),
        "automation invoke updated component value");

  // Pause/step/resume with schema-correct pause object.
  JsonValue pause_result;
  Check(call_ok("wenyi.debug.pause",
                JsonValue::Object(
                    {{"pause",
                      JsonValue::Object({{"domain", "component"},
                                         {"id", 0},
                                         {"key", 0}})}}),
                &pause_result),
        "control debug.pause allowed");
  bool paused = false;
  Check(mcp_test::GetBool(pause_result, "paused", &paused) && paused,
        "debug.pause reports paused");
  const JsonValue* pause_info = pause_result.Find("pause");
  std::string pause_domain;
  Check(pause_info != nullptr &&
            mcp_test::GetString(*pause_info, "domain", &pause_domain) &&
            pause_domain == "component",
        "debug.pause descriptor domain applied");
  JsonValue step_result;
  Check(call_ok("wenyi.debug.step", JsonValue::Object({{"kind", "frame"}}),
                &step_result),
        "control debug.step allowed");
  bool stepped = false;
  Check(mcp_test::GetBool(step_result, "stepped", &stepped) && stepped,
        "frame step executed");
  JsonValue resume_result;
  Check(call_ok("wenyi.debug.resume", JsonValue::Object({}), &resume_result),
        "control debug.resume allowed");
  paused = true;
  Check(mcp_test::GetBool(resume_result, "paused", &paused) && !paused,
        "debug.resume reports running");

  // Breakpoints and watches.
  JsonValue bp_add_result;
  Check(call_ok("wenyi.breakpoint.add",
                JsonValue::Object(
                    {{"domain", "state"},
                     {"target", 273},
                     {"key", 1},
                     {"condition",
                      JsonValue::Object({{"source", "state"},
                                         {"id", 273},
                                         {"key", 1},
                                         {"op", "eq"},
                                         {"value", 5}})}}),
                &bp_add_result),
        "control breakpoint.add allowed");
  JsonValue bp_list_result;
  Check(call_ok("wenyi.breakpoint.list", JsonValue::Object({}),
                &bp_list_result),
        "control breakpoint.list allowed");
  const JsonValue* bps = bp_list_result.Find("breakpoints");
  Check(bps != nullptr && bps->IsArray() && bps->array.size() == 1,
        "breakpoint list has one");
  JsonValue bp_remove_result;
  Check(call_ok("wenyi.breakpoint.remove",
                JsonValue::Object({{"target", 1}}), &bp_remove_result),
        "control breakpoint.remove allowed");
  Check(call_ok("wenyi.breakpoint.clear", JsonValue::Object({}), nullptr),
        "control breakpoint.clear allowed");
  JsonValue watch_add_result;
  Check(call_ok("wenyi.watch.add",
                JsonValue::Object(
                    {{"label", "count"},
                     {"condition",
                      JsonValue::Object({{"source", "state"},
                                         {"id", 273},
                                         {"key", 1},
                                         {"op", "gt"},
                                         {"value", 5}})}}),
                &watch_add_result),
        "control watch.add allowed");
  Check(call_ok("wenyi.watch.list", JsonValue::Object({}), nullptr),
        "control watch.list allowed");
  Check(call_ok("wenyi.watch.remove", JsonValue::Object({{"target", 1}}),
                nullptr),
        "control watch.remove allowed");
  Check(call_ok("wenyi.watch.clear", JsonValue::Object({}), nullptr),
        "control watch.clear allowed");

  // Wait defaults are bounded by server max_wait_ms.
  JsonValue wait_result;
  Check(call_ok("wenyi.wait",
                JsonValue::Object({{"condition", "settled"}}), &wait_result),
        "control wait default allowed");
  bool satisfied = false;
  Check(mcp_test::GetBool(wait_result, "satisfied", &satisfied) && satisfied,
        "wait settled satisfied");
  Check(call_ok("wenyi.wait",
                JsonValue::Object({{"condition", "settled"},
                                   {"timeout_ms", 1000}}),
                &wait_result),
        "control wait explicit allowed");

  // Input injection kinds.
  const std::vector<std::pair<std::string, JsonValue>> injections = {
      {"wenyi.inject", JsonValue::Object({{"kind", "pointer"},
                                          {"event", "down"},
                                          {"x", 10},
                                          {"y", 10},
                                          {"button", 1}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "pointer"},
                                          {"event", "up"},
                                          {"x", 10},
                                          {"y", 10},
                                          {"button", 1}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "key"},
                                          {"event", "down"},
                                          {"key", 65},
                                          {"modifiers", 0}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "key"},
                                          {"event", "up"},
                                          {"key", 65},
                                          {"modifiers", 0}})},
      {"wenyi.inject", JsonValue::Object(
                           {{"kind", "text"},
                            {"text", "control-inject-secret"}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "text_editing"},
                                          {"text", "control-ime-secret"},
                                          {"selection_start", 1},
                                          {"selection_end", 1},
                                          {"composition_start", 0},
                                          {"composition_end", 2}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "wheel"},
                                          {"x", 10},
                                          {"y", 10},
                                          {"dx", 0},
                                          {"dy", 1}})},
      {"wenyi.inject", JsonValue::Object(
                           {{"kind", "text_candidates"},
                            {"candidates", JsonValue::Array({"one", "two"})},
                            {"selected_candidate", 1}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "file_drop"},
                                          {"text", "drop-secret"},
                                          {"x", 5},
                                          {"y", 6},
                                          {"paths", JsonValue::Array({"drop.txt"})}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "drag"},
                                          {"event", "enter"},
                                          {"x", 8},
                                          {"y", 9}})}};
  for (const auto& injection : injections) {
    JsonValue inject_result;
    Check(call_ok(injection.first, injection.second, &inject_result),
          "control inject " + mcp_test::JsonCompact(injection.second));
    bool accepted = false;
    Check(mcp_test::GetBool(inject_result, "accepted", &accepted) && accepted,
          "inject accepted");
  }

  // Replay inline JSONL and path replay under artifact root.
  const std::string replay_jsonl =
      "{\"record\":\"frame\",\"dt\":0.016}\n"
      "{\"type\":0,\"x\":20,\"y\":20,\"button\":1}\n"
      "{\"type\":1,\"x\":20,\"y\":20,\"button\":1}\n"
      "{\"record\":\"frame\",\"dt\":0.016}\n";
  JsonValue replay_result;
  Check(call_ok("wenyi.replay.run",
                JsonValue::Object({{"jsonl", replay_jsonl}}), &replay_result),
        "control replay inline allowed");
  std::string replay_schema;
  Check(mcp_test::GetString(replay_result, "schema", &replay_schema) &&
            replay_schema == "wenyi.replay.result",
        "replay result schema");
  Check(mcp_test::WriteFileString(root / "control-replay.jsonl",
                                  replay_jsonl),
        "write control replay file");
  Check(call_ok("wenyi.replay.run",
                JsonValue::Object({{"path", "control-replay.jsonl"}}),
                &replay_result),
        "control replay path allowed");
  Check(call_ok("wenyi.replay.state", JsonValue::Object({}), nullptr),
        "control replay.state allowed");
  JsonValue diff_result;
  Check(call_ok("wenyi.diff",
                JsonValue::Object(
                    {{"before", mcp_test::JsonOrNull("{\"a\":1}")},
                     {"after", mcp_test::JsonOrNull("{\"a\":2}")}}),
                &diff_result),
        "control diff allowed");
  Check(call_ok("wenyi.stack", JsonValue::Object({{"max_frames", 4}}),
                nullptr),
        "control stack allowed");
  Check(call_ok("wenyi.error.context", JsonValue::Object({}), nullptr),
        "control error.context allowed");

  // Control mode rejects admin artifact writes.
  const std::vector<std::pair<std::string, JsonValue>> admin_denied = {
      {"wenyi.capture", JsonValue::Object({{"path", "denied.bmp"}})},
      {"wenyi.bundle", JsonValue::Object({{"path", "denied-bundle"}})},
      {"wenyi.replay.record.start",
       JsonValue::Object({{"path", "denied-record.jsonl"}})},
      {"wenyi.replay.record.stop", JsonValue::Object({})}};
  for (const auto& entry : admin_denied) {
    JsonValue response;
    Check(client.CallTool(entry.first, entry.second, &response),
          "admin denied transport " + entry.first);
    Check(mcp_test::ToolDenied(response, "permission_denied"),
          "control rejects admin tool " + entry.first);
  }
  Check(!std::filesystem::exists(root / "denied.bmp"),
        "control did not write capture");
  Check(!std::filesystem::exists(root / "denied-bundle"),
        "control did not write bundle");
  Check(!std::filesystem::exists(root / "denied-record.jsonl"),
        "control did not write recording");

  // Human takeover marker denies control/admin but keeps observe.
  Check(mcp_test::WriteFileString(takeover_file, "human"), "create takeover");
  {
    JsonValue response;
    Check(client.CallTool("wenyi.debug.pause", JsonValue::Object({}),
                          &response),
          "takeover denied transport");
    Check(mcp_test::ToolDenied(response, "human_takeover"),
          "takeover denies control tool");
    JsonValue structured;
    bool is_error = false;
    Check(DecodeToolCall(response, &structured, &is_error) && is_error,
          "takeover envelope decodes");
    Check(call_ok("wenyi.snapshot",
                  JsonValue::Object(
                      {{"kind", "core"}, {"category", "scene"}}),
                  nullptr),
          "takeover still allows observe snapshot");
    JsonValue tools_list;
    Check(client.SendRequest("tools/list", JsonValue::Object({}), &tools_list),
          "takeover tools/list");
    const JsonValue* pause_tool =
        FindToolSpec(tools_list, "wenyi.debug.pause");
    const JsonValue* meta =
        pause_tool == nullptr ? nullptr : pause_tool->Find("_meta");
    bool allowed = true;
    Check(meta != nullptr &&
              mcp_test::GetBool(*meta, "wenyi/allowed", &allowed) && !allowed,
          "takeover sets tool allowed false");
  }
  // Capability resource reflects takeover state.
  {
    JsonValue read_response;
    Check(client.SendRequest(
              "resources/read",
              JsonValue::Object(
                  {{"uri", "wenyi://session/capabilities"}}),
              &read_response),
          "takeover capability read");
    const JsonValue* result = read_response.Find("result");
    const JsonValue* contents =
        result == nullptr ? nullptr : result->Find("contents");
    if (contents != nullptr && contents->IsArray() &&
        !contents->array.empty()) {
      std::string text;
      JsonValue envelope;
      if (mcp_test::GetString(contents->array[0], "text", &text) &&
          mcp_test::ParseDoc(text, &envelope)) {
        const JsonValue* data = envelope.Find("data");
        const JsonValue* takeover =
            data == nullptr ? nullptr : data->Find("takeover");
        bool active = false;
        Check(takeover != nullptr &&
                  mcp_test::GetBool(*takeover, "active", &active) && active,
              "capabilities takeover active=true");
      }
    }
  }
  std::error_code remove_error;
  std::filesystem::remove(takeover_file, remove_error);
  {
    JsonValue resume_result;
    Check(call_ok("wenyi.debug.pause", JsonValue::Object({}), &resume_result),
          "control allowed after takeover removed");
    Check(call_ok("wenyi.debug.resume", JsonValue::Object({}), nullptr),
          "resume after takeover removal");
  }

  // Invalid arguments for control tools.
  const std::vector<std::pair<std::string, JsonValue>> invalid_control = {
      {"wenyi.debug.pause",
       JsonValue::Object(
           {{"pause", JsonValue::Object({{"domain", "bogus"}})}})},
      {"wenyi.debug.pause",
       JsonValue::Object(
           {{"pause", JsonValue::Object({{"unknown", 1}})}})},
      {"wenyi.debug.pause",
       JsonValue::Object(
           {{"pause", JsonValue::Object({{"id", 1}, {"target", 2}})}})},
      {"wenyi.debug.step", JsonValue::Object({{"kind", "bogus"}})},
      {"wenyi.breakpoint.add",
       JsonValue::Object({{"domain", "component"}})},
      {"wenyi.breakpoint.add",
       JsonValue::Object({{"domain", "bogus"}, {"target", 1}})},
      {"wenyi.breakpoint.remove", JsonValue::Object({})},
      {"wenyi.watch.add",
       JsonValue::Object({{"label", "missing-condition"}})},
      {"wenyi.watch.add",
       JsonValue::Object(
           {{"label", ""},
            {"condition", mcp_test::JsonOrNull("{\"source\":\"frame\"}")}})},
      {"wenyi.watch.remove", JsonValue::Object({})},
      {"wenyi.wait",
       JsonValue::Object(
           {{"condition", "settled"}, {"timeout_ms", 999999}})},
      {"wenyi.wait", JsonValue::Object({{"condition", "bogus"}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "bogus"}})},
      {"wenyi.inject", JsonValue::Object({{"kind", "pointer"}})},
      {"wenyi.inject",
       JsonValue::Object({{"kind", "text"}, {"text", 5}})},
      {"wenyi.inject", JsonValue::Object(
                           {{"kind", "file_drop"},
                            {"paths", JsonValue::Array({"../escape.txt"})}})},
      {"wenyi.inject",
       JsonValue::Object({{"kind", "pointer"},
                          {"event", "down"},
                          {"x", mcp_test::JsonOrNull("1e999")},
                          {"y", 1}})},
      {"wenyi.replay.run",
       JsonValue::Object(
           {{"jsonl", "{}"}, {"path", "control-replay.jsonl"}})},
      {"wenyi.replay.run", JsonValue::Object({})},
      {"wenyi.replay.run",
       JsonValue::Object({{"path", "../escape.jsonl"}})},
      {"wenyi.automation.invoke",
       JsonValue::Object({{"automation_id", "greeting.text"}})},
      {"wenyi.automation.invoke",
       JsonValue::Object({{"automation_id", "greeting.text"},
                          {"action", true}})},
      {"wenyi.snapshot",
       JsonValue::Object({{"kind", "other"}, {"category", "scene"}})},
      {"wenyi.diff",
       JsonValue::Object({{"before", mcp_test::JsonOrNull("1")},
                          {"after", mcp_test::JsonOrNull("2")},
                          {"ignore", JsonValue::Array({1})}})}};
  for (const auto& entry : invalid_control) {
    JsonValue response;
    Check(client.CallTool(entry.first, entry.second, &response),
          "invalid control transport " + entry.first);
    JsonValue structured;
    bool is_error = false;
    Check(DecodeToolCall(response, &structured, &is_error) && is_error,
          "invalid control returns tool error " + entry.first + " " +
              mcp_test::JsonCompact(entry.second));
    const JsonValue* error = structured.Find("error");
    std::string code;
    Check(error != nullptr &&
              mcp_test::GetString(*error, "code", &code) &&
              code == "invalid_arguments",
          "invalid control code " + entry.first + " " +
              mcp_test::JsonCompact(entry.second));
  }

  // Audit log covers control calls/denials, redacts secrets and sanitizes
  // paths. Observe-only calls must not add audit records.
  const std::filesystem::path audit_path = root / "audit.jsonl";
  const std::vector<JsonValue> audit_records =
      mcp_test::ReadJsonlFile(audit_path);
  Check(!audit_records.empty(), "control audit log populated");
  CheckAuditBasics(audit_records, "mcp-control-tester", "mcp-control-session",
                   "control");
  std::string audit_text;
  Check(mcp_test::ReadFileString(audit_path, &audit_text),
        "read control audit log");
  for (const char* secret :
       {"control-updated-secret", "control-inject-secret",
        "control-ime-secret", "drop-secret", "\"one\""}) {
    Check(audit_text.find(secret) == std::string::npos,
          "control audit redacts secret '" + std::string(secret) + "'");
  }
  Check(audit_text.find(mcp_test::Utf8ToLowerPath(root)) ==
            std::string::npos,
        "control audit sanitizes artifact root path");
  bool saw_denied_admin = false;
  bool saw_takeover = false;
  bool saw_ok = false;
  for (const JsonValue& record : audit_records) {
    std::string status;
    std::string code;
    std::string tool;
    mcp_test::GetString(record, "status", &status);
    mcp_test::GetString(record, "error_code", &code);
    mcp_test::GetString(record, "tool", &tool);
    if (status == "ok") {
      saw_ok = true;
    }
    if (status == "denied" && code == "permission_denied") {
      saw_denied_admin = true;
    }
    if (status == "denied" && code == "human_takeover") {
      saw_takeover = true;
    }
  }
  Check(saw_ok, "control audit records successful control calls");
  Check(saw_denied_admin, "control audit records admin permission denials");
  Check(saw_takeover, "control audit records human takeover denial");
  Check(!AuditHasRecord(audit_records, "wenyi.snapshot", "ok", 0),
        "observe calls not audited");

  int exit_code = -1;
  Check(client.CloseClean(&exit_code), "control clean EOF shutdown");
  Check(exit_code == 0, "control server exit code 0");
}

void TestAdminArtifacts(const std::filesystem::path& output_root,
                        bool keep_output) {
  mcp_test::TempDir temp("wenyi-mcp-admin");
  std::filesystem::path root;
  if (keep_output) {
    std::error_code error;
    std::filesystem::remove_all(output_root, error);
    std::filesystem::create_directories(output_root, error);
    root = output_root;
  } else {
    root = temp.path();
  }
  McpClient client;
  const std::vector<std::string> args = {
      "--stdio", "--session", "--mode", "admin", "--artifact-root",
      root.string(), "--audit", (root / "audit.jsonl").string(), "--actor",
      "mcp-admin-tester", "--session-id", "mcp-admin-session",
      "--max-wait-ms", "2000", "--max-requests-per-second", "100000"};
  std::string start_error;
  Check(client.Start(args, &start_error),
        "start admin wenyi-mcp: " + start_error);
  if (!start_error.empty()) {
    return;
  }
  Check(client.Initialize(), "admin initialize");

  auto call_tool = [&](const std::string& tool, const JsonValue& args_value,
                       JsonValue* structured_out, bool* is_error_out) {
    JsonValue response;
    Check(client.CallTool(tool, args_value, &response),
          "admin call transport " + tool);
    JsonValue structured;
    bool is_error = true;
    const bool decoded = DecodeToolCall(response, &structured, &is_error);
    Check(decoded, "admin envelope decodes " + tool);
    if (!decoded) {
      std::fprintf(stderr, "  raw response: %s\n",
                   mcp_test::JsonCompact(response).c_str());
      return false;
    }
    if (structured_out != nullptr) {
      *structured_out = structured;
    }
    if (is_error_out != nullptr) {
      *is_error_out = is_error;
    }
    return true;
  };

  // Capture artifacts under artifact root.
  JsonValue capture_envelope;
  bool capture_error = true;
  Check(call_tool("wenyi.capture", JsonValue::Object({{"path", "frames/frame.bmp"}}),
                  &capture_envelope, &capture_error) &&
            !capture_error,
        "admin capture allowed");
  JsonValue capture_result;
  Check(mcp_test::ToolResult(capture_envelope, &capture_result),
        "capture result present");
  Check(mcp_test::FileStartsWith(root / "frames" / "frame.bmp", "BM"),
        "capture BMP written under artifact root");
  int64_t width = 0;
  int64_t height = 0;
  std::string rgba_hash;
  Check(mcp_test::GetInt64(capture_result, "width", &width) && width == 640,
        "capture width 640");
  Check(mcp_test::GetInt64(capture_result, "height", &height) && height == 480,
        "capture height 480");
  Check(mcp_test::GetString(capture_result, "rgba_sha256", &rgba_hash) &&
            rgba_hash.size() == 64,
        "capture rgba sha256");
  std::string capture_path_field;
  Check(mcp_test::GetString(capture_result, "path", &capture_path_field) &&
            capture_path_field == "<artifacts>/frames/frame.bmp",
        "capture response path sanitized");

  Check(call_tool("wenyi.capture", JsonValue::Object({{"path", "frames/frame2.bmp"}}),
                  &capture_envelope, &capture_error) &&
            !capture_error,
        "admin second capture allowed");
  JsonValue second_capture_result;
  Check(mcp_test::ToolResult(capture_envelope, &second_capture_result),
        "second capture result");
  std::string second_hash;
  Check(mcp_test::GetString(second_capture_result, "rgba_sha256", &second_hash) &&
            second_hash == rgba_hash,
        "deterministic capture hash");

  JsonValue image_diff_envelope;
  bool image_diff_error = true;
  Check(call_tool("wenyi.image.diff",
                  JsonValue::Object({{"before_path", "frames/frame.bmp"},
                                     {"after_path", "frames/frame2.bmp"},
                                     {"tolerance", 0}}),
                  &image_diff_envelope, &image_diff_error) &&
            !image_diff_error,
        "admin image.diff allowed");
  JsonValue image_diff_result;
  Check(mcp_test::ToolResult(image_diff_envelope, &image_diff_result),
        "image.diff result");
  bool equal = false;
  Check(mcp_test::GetBool(image_diff_result, "equal", &equal) && equal,
        "captured frames compare equal");

  // Path containment and invalid segment checks.
  const std::vector<std::string> bad_paths = {
      "../escape.bmp",
      "/absolute.bmp",
      "C:/absolute.bmp",
      "a/../../escape.bmp",
      "frames/ok./x.bmp",
      "frames/ok /x.bmp",
      "NUL",
      "frames/COM1",
      "frames/bad:name.bmp",
      "frames/bad*name.bmp",
      "frames/bad|name.bmp"};
  for (const std::string& bad_path : bad_paths) {
    JsonValue envelope;
    bool is_error = false;
    Check(call_tool("wenyi.capture", JsonValue::Object({{"path", bad_path}}),
                    &envelope, &is_error) &&
              is_error,
          "capture rejects unsafe path " + bad_path);
    const JsonValue* error = envelope.Find("error");
    std::string code;
    Check(error != nullptr &&
              mcp_test::GetString(*error, "code", &code) &&
              code == "invalid_arguments",
          "unsafe capture path code " + bad_path);
  }
  Check(!std::filesystem::exists(root.parent_path() / "escape.bmp"),
        "path traversal did not create file outside root");

  // Bundle, commands redaction, recording, replay and bundle resources.
  JsonValue text_inject_response;
  bool inject_error = true;
  Check(call_tool("wenyi.inject",
                  JsonValue::Object({{"kind", "text"},
                                     {"text", "bundle-secret-text"}}),
                  &text_inject_response, &inject_error) &&
            !inject_error,
        "admin inject text allowed");
  JsonValue bundle_envelope;
  bool bundle_error = true;
  Check(call_tool("wenyi.bundle",
                  JsonValue::Object(
                      {{"path", "bundles/first"}, {"capture", true}}),
                  &bundle_envelope, &bundle_error) &&
            !bundle_error,
        "admin bundle allowed");
  std::string bundle_id;
  std::string bundle_uri;
  Check(mcp_test::GetString(bundle_envelope, "bundle_id", &bundle_id) &&
            bundle_id == "bundle-1",
        "bundle id bundle-1");
  Check(mcp_test::GetString(bundle_envelope, "bundle_uri", &bundle_uri) &&
            bundle_uri == "wenyi://session/bundles/bundle-1",
        "bundle uri");
  JsonValue bundle_manifest;
  Check(mcp_test::ToolResult(bundle_envelope, &bundle_manifest),
        "bundle manifest result");
  std::string bundle_schema;
  Check(mcp_test::GetString(bundle_manifest, "schema", &bundle_schema) &&
            bundle_schema == "wenyi.bundle",
        "bundle manifest schema");
  Check(std::filesystem::exists(root / "bundles" / "first" / "bundle.json"),
        "bundle.json written");
  Check(std::filesystem::exists(root / "bundles" / "first" / "hashes.json"),
        "hashes.json written");
  Check(std::filesystem::exists(root / "bundles" / "first" / "snapshots" /
                                "core.scene.json"),
        "bundle scene snapshot written");
  Check(std::filesystem::exists(root / "bundles" / "first" / "snapshots" /
                                "runtime.stores.json"),
        "bundle runtime snapshot written");
  Check(std::filesystem::exists(root / "bundles" / "first" / "captures" /
                                "frame.bmp"),
        "bundle capture written");
  std::string bundle_stores;
  Check(mcp_test::ReadFileString(root / "bundles" / "first" / "snapshots" /
                                     "runtime.stores.json",
                                 &bundle_stores),
        "read bundle runtime stores");
  Check(bundle_stores.find("bound") == std::string::npos,
        "bundle redacts live store string values");
  std::string bundle_commands;
  Check(mcp_test::ReadFileString(root / "bundles" / "first" / "commands.jsonl",
                                 &bundle_commands),
        "read bundle commands");
  Check(bundle_commands.find("bundle-secret-text") == std::string::npos,
        "bundle commands redact input text");
  const JsonValue* redaction = bundle_manifest.Find("redaction");
  std::string store_redaction;
  std::string input_redaction;
  bool recording_included = true;
  Check(redaction != nullptr &&
            mcp_test::GetString(*redaction, "store_values", &store_redaction) &&
            store_redaction == "redacted",
        "bundle manifest store_values redacted");
  Check(redaction != nullptr &&
            mcp_test::GetString(*redaction, "input_text", &input_redaction) &&
            input_redaction == "redacted",
        "bundle manifest input_text redacted");
  Check(redaction != nullptr &&
            mcp_test::GetBool(*redaction, "recording_included",
                              &recording_included) &&
            !recording_included,
        "bundle recording omitted by default");
  bool capture_included = false;
  Check(mcp_test::GetBool(bundle_manifest, "capture_included",
                          &capture_included) &&
            capture_included,
        "bundle capture included");
  const JsonValue* artifacts = bundle_manifest.Find("artifacts");
  Check(artifacts != nullptr && artifacts->IsArray() &&
            !artifacts->array.empty(),
        "bundle artifacts array");

  // Bundle resource index and template read.
  {
    JsonValue read_response;
    Check(client.SendRequest(
              "resources/read",
              JsonValue::Object({{"uri", "wenyi://session/bundles"}}),
              &read_response),
          "read bundle index resource");
    const JsonValue* result = read_response.Find("result");
    const JsonValue* contents =
        result == nullptr ? nullptr : result->Find("contents");
    if (contents != nullptr && contents->IsArray() &&
        !contents->array.empty()) {
      std::string text;
      JsonValue envelope;
      if (mcp_test::GetString(contents->array[0], "text", &text) &&
          mcp_test::ParseDoc(text, &envelope)) {
        const JsonValue* data = envelope.Find("data");
        int64_t count = 0;
        Check(data != nullptr &&
                  mcp_test::GetString(*data, "schema", &bundle_schema) &&
                  bundle_schema == "wenyi.mcp.bundles",
              "bundle index schema");
        Check(data != nullptr && mcp_test::GetInt64(*data, "count", &count) &&
                  count == 1,
              "bundle index count 1");
      }
    }
  }
  {
    JsonValue read_response;
    Check(client.SendRequest(
              "resources/read",
              JsonValue::Object(
                  {{"uri", "wenyi://session/bundles/bundle-1"}}),
              &read_response),
          "read bundle template resource");
    const JsonValue* result = read_response.Find("result");
    const JsonValue* contents =
        result == nullptr ? nullptr : result->Find("contents");
    if (contents != nullptr && contents->IsArray() &&
        !contents->array.empty()) {
      std::string text;
      JsonValue envelope;
      if (mcp_test::GetString(contents->array[0], "text", &text) &&
          mcp_test::ParseDoc(text, &envelope)) {
        std::string schema_ref;
        Check(mcp_test::GetString(envelope, "schema_ref", &schema_ref) &&
                  schema_ref == "wenyi.bundle.v1.schema.json",
              "bundle resource schema_ref");
        const JsonValue* data = envelope.Find("data");
        std::string schema;
        Check(data != nullptr &&
                  mcp_test::GetString(*data, "schema", &schema) &&
                  schema == "wenyi.bundle",
              "bundle resource manifest data");
      }
    }
  }
  {
    JsonValue read_response;
    Check(client.SendRequest(
              "resources/read",
              JsonValue::Object(
                  {{"uri", "wenyi://session/bundles/bundle-99"}}),
              &read_response),
          "unknown bundle template response");
    Check(RpcErrorCode(read_response) == -32602 &&
              RpcErrorDataCode(read_response) == "unknown_resource",
          "unknown bundle resource rejected");
  }

  // Recording start/stop/state and replay of recording under artifact root.
  JsonValue record_start;
  bool record_error = true;
  Check(call_tool("wenyi.replay.record.start",
                  JsonValue::Object({{"path", "recordings/session.jsonl"}}),
                  &record_start, &record_error) &&
            !record_error,
        "admin recording start allowed");
  JsonValue record_state;
  bool record_state_error = true;
  Check(call_tool("wenyi.replay.state", JsonValue::Object({}), &record_state,
                  &record_state_error) &&
            !record_state_error,
        "admin replay.state allowed");
  bool recording = false;
  JsonValue record_state_result;
  Check(mcp_test::ToolResult(record_state, &record_state_result),
        "replay state result");
  Check(mcp_test::GetBool(record_state_result, "active", &recording) &&
            recording,
        "recording active");
  Check(call_tool("wenyi.inject",
                  JsonValue::Object({{"kind", "text"},
                                     {"text", "recorded-text"}}),
                  &text_inject_response, &inject_error) &&
            !inject_error,
        "inject while recording");
  JsonValue record_stop;
  bool record_stop_error = true;
  Check(call_tool("wenyi.replay.record.stop", JsonValue::Object({}),
                  &record_stop, &record_stop_error) &&
            !record_stop_error,
        "admin recording stop allowed");
  Check(std::filesystem::exists(root / "recordings" / "session.jsonl"),
        "recording file written under artifact root");
  std::string recording_text;
  Check(mcp_test::ReadFileString(root / "recordings" / "session.jsonl",
                                 &recording_text) &&
            recording_text.find("\"record\":\"meta\"") != std::string::npos,
        "recording has meta record");
  JsonValue replay_result;
  bool replay_error = true;
  Check(call_tool("wenyi.replay.run",
                  JsonValue::Object({{"path", "recordings/session.jsonl"}}),
                  &replay_result, &replay_error) &&
            !replay_error,
        "replay recorded file allowed");

  // Admin allowed controls too; verify audit redaction and entries.
  const std::filesystem::path audit_path = root / "audit.jsonl";
  const std::vector<JsonValue> audit_records =
      mcp_test::ReadJsonlFile(audit_path);
  Check(!audit_records.empty(), "admin audit populated");
  CheckAuditBasics(audit_records, "mcp-admin-tester", "mcp-admin-session",
                   "admin");
  std::string audit_text;
  Check(mcp_test::ReadFileString(audit_path, &audit_text),
        "read admin audit");
  Check(audit_text.find("bundle-secret-text") == std::string::npos,
        "admin audit redacts bundle inject secret");
  Check(audit_text.find("recorded-text") == std::string::npos,
        "admin audit redacts recorded inject secret");
  Check(audit_text.find(mcp_test::Utf8ToLowerPath(root)) ==
            std::string::npos,
        "admin audit sanitizes artifact root path");
  Check(audit_text.find("rgba_sha256") != std::string::npos ||
            audit_text.find("wenyi.capture") != std::string::npos,
        "admin audit records capture tool");

  int exit_code = -1;
  Check(client.CloseClean(&exit_code), "admin clean EOF shutdown");
  Check(exit_code == 0, "admin server exit code 0");

  if (keep_output) {
    mcp_test::WriteFileString(
        output_root / "summary.json",
        "{\"schema\":\"wenyi.mcp.smoke\",\"schema_version\":1,"
        "\"mode\":\"admin\",\"audit\":\"audit.jsonl\","
        "\"capture\":\"frames/frame.bmp\",\"bundle\":\"bundles/first\","
        "\"recording\":\"recordings/session.jsonl\"}\n");
  }
}

void TestBounds() {
  // Message byte bound.
  {
    mcp_test::TempDir temp("wenyi-mcp-message-bound");
    const std::filesystem::path root = temp.path();
    McpClient client;
    const std::vector<std::string> args = {
        "--stdio", "--session", "--mode", "observe", "--artifact-root",
        root.string(), "--audit", (root / "audit.jsonl").string(),
        "--max-message-bytes", "128", "--max-response-bytes", "4096",
        "--max-requests-per-second", "1000"};
    std::string error;
    Check(client.Start(args, &error), "start message-bound server: " + error);
    if (error.empty()) {
      JsonValue params = JsonValue::Object({{"protocolVersion", "2024-11-05"}});
      JsonValue response;
      Check(client.SendRequestWithId(1, "initialize", params, &response),
            "message-bound initialize");
      Check(RpcErrorCode(response) == 0, "minimal initialize succeeds");
      Check(client.SendNotification("notifications/initialized",
                                    JsonValue::Object({})),
            "message-bound initialized notification");
      const std::string oversized =
          "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\",\"params\":{"
          "\"padding\":\"" + std::string(200, 'x') + "\"}}";
      Check(oversized.size() > 128, "oversized test message exceeds limit");
      Check(client.WriteLine(oversized), "write oversized message");
      Check(client.ReadResponse(&response), "oversized response");
      Check(RpcErrorCode(response) == -32600 &&
                RpcErrorDataCode(response) == "message_too_large",
            "oversized message rejected with message_too_large");
      const JsonValue* error_obj = response.Find("error");
      const JsonValue* data =
          error_obj == nullptr ? nullptr : error_obj->Find("data");
      int64_t limit = 0;
      Check(data != nullptr && mcp_test::GetInt64(*data, "limit_bytes", &limit) &&
                limit == 128,
            "oversized error reports limit");
      Check(client.SendRequestWithId(3, "ping", JsonValue::Object({}),
                                     &response),
            "ping after oversized message");
      Check(RpcErrorCode(response) == 0, "server alive after oversized message");
      int exit_code = -1;
      Check(client.CloseClean(&exit_code), "message-bound clean shutdown");
      Check(exit_code == 0, "message-bound exit 0");
    }
  }

  // Response byte bound. Every response line must stay within the configured
  // response budget, including list and tool-result fallbacks.
  {
    mcp_test::TempDir temp("wenyi-mcp-response-bound");
    const std::filesystem::path root = temp.path();
    constexpr size_t kMaxResponse = 2048;
    McpClient client;
    const std::vector<std::string> args = {
        "--stdio", "--session", "--mode", "observe", "--artifact-root",
        root.string(), "--audit", (root / "audit.jsonl").string(),
        "--max-response-bytes", std::to_string(kMaxResponse),
        "--max-requests-per-second", "1000"};
    std::string error;
    Check(client.Start(args, &error), "start response-bound server: " + error);
    if (error.empty()) {
      JsonValue params = JsonValue::Object(
          {{"protocolVersion", "2025-11-25"},
           {"capabilities", JsonValue::Object({})},
           {"clientInfo",
            JsonValue::Object({{"name", "test"}, {"version", "1"}})}});
      JsonValue response;
      Check(client.SendRequestWithId(1, "initialize", params, &response),
            "response-bound initialize");
      Check(RpcErrorCode(response) == 0,
            "initialize response fits configured response bound");
      Check(client.SendNotification("notifications/initialized",
                                    JsonValue::Object({})),
            "response-bound initialized notification");

      JsonValue list_request = JsonValue::Object(
          {{"jsonrpc", "2.0"},
           {"id", 2},
           {"method", "tools/list"},
           {"params", JsonValue::Object({})}});
      Check(client.process().WriteLine(SerializeJson(list_request)),
            "write oversized tools/list");
      std::string line;
      Check(client.process().ReadLine(&line, 10000),
            "read tools/list bounded response");
      Check(line.size() + 1 <= kMaxResponse,
            "tools/list response line respects max_response_bytes");
      JsonValue list_response;
      Check(mcp_test::ParseDoc(line, &list_response),
            "bounded tools/list response parses");
      Check(RpcErrorCode(list_response) == -32004,
            "oversized tools/list returns response_too_large");

      JsonValue call_request = JsonValue::Object(
          {{"jsonrpc", "2.0"},
           {"id", 3},
           {"method", "tools/call"},
           {"params",
            JsonValue::Object(
                {{"name", "wenyi.snapshot"},
                 {"arguments",
                  JsonValue::Object(
                      {{"kind", "core"}, {"category", "scene"}})}})}});
      Check(client.process().WriteLine(SerializeJson(call_request)),
            "write oversized tool call");
      Check(client.process().ReadLine(&line, 10000),
            "read bounded tool call response");
      Check(line.size() + 1 <= kMaxResponse,
            "tool call response line respects max_response_bytes");
      JsonValue call_response;
      Check(mcp_test::ParseDoc(line, &call_response),
            "bounded tool call response parses");
      bool tool_error_reported = false;
      if (RpcErrorCode(call_response) == -32004) {
        tool_error_reported = true;
      } else {
        JsonValue structured;
        bool is_error = false;
        if (DecodeToolCall(call_response, &structured, &is_error) && is_error) {
          const JsonValue* error_field = structured.Find("error");
          std::string code;
          if (error_field != nullptr &&
              mcp_test::GetString(*error_field, "code", &code) &&
              code == "response_too_large") {
            tool_error_reported = true;
          }
        }
      }
      Check(tool_error_reported,
            "oversized tool result reports response_too_large");

      JsonValue ping_request = JsonValue::Object(
          {{"jsonrpc", "2.0"},
           {"id", 4},
           {"method", "ping"},
           {"params", JsonValue::Object({})}});
      Check(client.process().WriteLine(SerializeJson(ping_request)),
            "write ping after bounds");
      Check(client.process().ReadLine(&line, 10000),
            "read ping after bounds");
      Check(line.size() + 1 <= kMaxResponse,
            "ping response respects max_response_bytes");
      JsonValue ping_response;
      Check(mcp_test::ParseDoc(line, &ping_response), "ping response parses");
      Check(RpcErrorCode(ping_response) == 0, "server alive after size bounds");
      int exit_code = -1;
      Check(client.CloseClean(&exit_code), "response-bound clean shutdown");
      Check(exit_code == 0, "response-bound exit 0");
    }
  }

  // Request rate bound.
  {
    mcp_test::TempDir temp("wenyi-mcp-rate-bound");
    const std::filesystem::path root = temp.path();
    McpClient client;
    const std::vector<std::string> args = {
        "--stdio", "--session", "--mode", "observe", "--artifact-root",
        root.string(), "--audit", (root / "audit.jsonl").string(),
        "--max-requests-per-second", "1", "--max-response-bytes", "4096"};
    std::string error;
    Check(client.Start(args, &error), "start rate-bound server: " + error);
    if (error.empty()) {
      JsonValue params = JsonValue::Object({{"protocolVersion", "2024-11-05"}});
      JsonValue response;
      Check(client.SendRequestWithId(1, "initialize", params, &response),
            "rate-bound initialize");
      Check(RpcErrorCode(response) == 0, "rate-bound initialize ok");
      Check(client.SendNotification("notifications/initialized",
                                    JsonValue::Object({})),
            "rate-bound initialized notification");
      Check(client.SendRequestWithId(2, "ping", JsonValue::Object({}),
                                     &response),
            "first rate-bound request");
      Check(RpcErrorCode(response) == 0, "first request consumes rate token");
      Check(client.SendRequestWithId(3, "ping", JsonValue::Object({}),
                                     &response),
            "second immediate rate-bound request");
      Check(RpcErrorCode(response) == -32001 &&
                RpcErrorDataCode(response) == "rate_limited",
            "second immediate request rate limited");
      const JsonValue* error_obj = response.Find("error");
      const JsonValue* data =
          error_obj == nullptr ? nullptr : error_obj->Find("data");
      int64_t limit = 0;
      Check(data != nullptr &&
                mcp_test::GetInt64(*data, "limit_per_second", &limit) &&
                limit == 1,
            "rate limit data advertises limit");
      Sleep(1100);
      Check(client.SendRequestWithId(4, "ping", JsonValue::Object({}),
                                     &response),
            "third rate-bound request after refill");
      Check(RpcErrorCode(response) == 0, "rate token refills after 1s");
      int exit_code = -1;
      Check(client.CloseClean(&exit_code), "rate-bound clean shutdown");
      Check(exit_code == 0, "rate-bound exit 0");
    }
  }
}

bool AcceptPipe(HANDLE pipe) {
  OVERLAPPED overlapped = {};
  overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (overlapped.hEvent == nullptr) {
    return false;
  }
  bool connected = false;
  const BOOL result = ConnectNamedPipe(pipe, &overlapped);
  if (result) {
    connected = true;
  } else {
    const DWORD error = GetLastError();
    if (error == ERROR_PIPE_CONNECTED) {
      connected = true;
    } else if (error == ERROR_IO_PENDING) {
      if (WaitForSingleObject(overlapped.hEvent, 6000) == WAIT_OBJECT_0) {
        DWORD transferred = 0;
        if (GetOverlappedResult(pipe, &overlapped, &transferred, FALSE)) {
          connected = true;
        } else if (GetLastError() == ERROR_PIPE_CONNECTED) {
          connected = true;
        }
      } else {
        CancelIoEx(pipe, &overlapped);
      }
    }
  }
  CloseHandle(overlapped.hEvent);
  return connected;
}

bool ReadPipeLine(HANDLE pipe, std::string* pending, std::string* line,
                  uint32_t timeout_ms) {
  const uint64_t deadline = GetTickCount64() + timeout_ms;
  for (;;) {
    const size_t newline = pending->find('\n');
    if (newline != std::string::npos) {
      std::string result = pending->substr(0, newline);
      pending->erase(0, newline + 1);
      if (!result.empty() && result.back() == '\r') {
        result.pop_back();
      }
      *line = std::move(result);
      return true;
    }
    DWORD available = 0;
    if (PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) != 0 &&
        available > 0) {
      char buffer[4096];
      DWORD wanted = available;
      if (wanted > sizeof(buffer)) {
        wanted = static_cast<DWORD>(sizeof(buffer));
      }
      DWORD received = 0;
      if (ReadFile(pipe, buffer, wanted, &received, nullptr) && received > 0) {
        pending->append(buffer, received);
      }
      continue;
    }
    if (GetTickCount64() >= deadline) {
      return false;
    }
    Sleep(1);
  }
}

bool WritePipeLine(HANDLE pipe, const std::string& line) {
  const std::string data = line + "\n";
  size_t offset = 0;
  while (offset < data.size()) {
    DWORD written = 0;
    const DWORD chunk = static_cast<DWORD>(
        std::min<size_t>(data.size() - offset, 1024 * 1024));
    if (!WriteFile(pipe, data.data() + offset, chunk, &written, nullptr) ||
        written == 0) {
      return false;
    }
    offset += written;
  }
  return true;
}

void TestCancellationAndPipe() {
  mcp_test::TempDir temp("wenyi-mcp-cancel");
  const std::filesystem::path root = temp.path();
  const std::string pipe_name =
      "wenyi-mcp-test-" + std::to_string(GetCurrentProcessId());
  const std::string pipe_path = "\\\\.\\pipe\\" + pipe_name;
  HANDLE pipe = CreateNamedPipeA(
      pipe_path.c_str(), PIPE_ACCESS_DUPLEX,
      PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 1024 * 1024,
      1024 * 1024, 0, nullptr);
  Check(pipe != INVALID_HANDLE_VALUE, "create fake inspector pipe");
  if (pipe == INVALID_HANDLE_VALUE) {
    return;
  }
  McpClient client;
  const std::vector<std::string> args = {
      "--stdio", "--attach", pipe_name, "--mode", "control", "--artifact-root",
      root.string(), "--audit", (root / "audit.jsonl").string(), "--actor",
      "mcp-cancel-tester", "--session-id", "mcp-cancel-session",
      "--request-timeout-ms", "500", "--max-wait-ms", "500",
      "--max-requests-per-second", "100000"};
  std::string error;
  Check(client.Start(args, &error), "start pipe-attached server: " + error);
  if (!error.empty()) {
    CloseHandle(pipe);
    return;
  }
  Check(AcceptPipe(pipe), "MCP bridge connected to local inspector pipe");
  Check(client.Initialize(), "pipe attach initialize");

  std::string pipe_pending;
  JsonValue response;
  // Request 2: cancel while the worker is blocked waiting for the pipe target.
  const int cancel_id = client.next_id++;
  JsonValue pause_request = JsonValue::Object(
      {{"jsonrpc", "2.0"},
       {"id", cancel_id},
       {"method", "tools/call"},
       {"params",
        JsonValue::Object({{"name", "wenyi.debug.pause"},
                           {"arguments", JsonValue::Object({})}})}});
  Check(client.process().WriteLine(SerializeJson(pause_request)),
        "write cancellable tool request");
  std::string pipe_line;
  bool got_command = ReadPipeLine(pipe, &pipe_pending, &pipe_line, 5000);
  Check(got_command, "pipe target received session lease command");
  if (got_command) {
    JsonValue lease_doc;
    Check(mcp_test::ParseDoc(pipe_line, &lease_doc),
          "pipe session lease command parses");
    std::string command_name;
    Check(mcp_test::GetString(lease_doc, "command", &command_name) &&
              command_name == "debug.session.acquire",
          "pipe first command is framework session acquire");
    const JsonValue* session_id = lease_doc.Find("session_id");
    Check(session_id != nullptr && session_id->IsString() &&
              session_id->string == "mcp-cancel-session",
          "pipe session acquire carries MCP session id");
    Check(WritePipeLine(
              pipe,
              "{\"schema\":\"wenyi.debug.response\",\"schema_version\":1,"
              "\"id\":null,\"ok\":true,\"command\":\"debug.session.acquire\","
              "\"status\":0,\"status_name\":\"ok\",\"result\":{}}"),
          "respond to pipe session acquire");
  }
  got_command = ReadPipeLine(pipe, &pipe_pending, &pipe_line, 5000);
  Check(got_command, "pipe target received diagnostic command");
  JsonValue command_doc;
  if (got_command) {
    Check(mcp_test::ParseDoc(pipe_line, &command_doc),
          "pipe diagnostic command parses");
    std::string command_name;
    Check(mcp_test::GetString(command_doc, "command", &command_name) &&
              command_name == "debug.pause",
          "pipe diagnostic command is debug.pause");
    Check(mcp_test::GetString(command_doc, "schema", &command_name) &&
              command_name == "wenyi.debug.command",
          "pipe diagnostic command schema");
  }
  Check(client.SendNotification(
            "notifications/cancelled",
            JsonValue::Object(
                {{"requestId", cancel_id}, {"reason", "test-cancel"}})),
        "send in-flight cancellation notification");
  // Main loop is still responsive while the worker is blocked on the pipe.
  const int ping_during_id = client.next_id++;
  Check(client.SendRequestWithId(ping_during_id, "ping",
                                 JsonValue::Object({}), &response),
        "ping while worker blocked");
  Check(RpcErrorCode(response) == 0,
        "main loop responds to ping during blocked worker");
  if (got_command) {
    const std::string diagnostic_response =
        "{\"schema\":\"wenyi.debug.response\",\"schema_version\":1,"
        "\"id\":null,\"ok\":true,\"command\":\"debug.pause\","
        "\"status\":0,\"status_name\":\"ok\",\"result\":{\"paused\":true}}\n";
    Check(WritePipeLine(pipe, diagnostic_response),
          "release canceled diagnostic command");
  }
  std::string line;
  bool timed_out = false;
  Check(!client.process().ReadLine(&line, 250, {}, &timed_out) && timed_out,
        "canceled tool emits no JSON-RPC response after worker completes");
  const int ping_after_id = client.next_id++;
  Check(client.SendRequestWithId(ping_after_id, "ping",
                                 JsonValue::Object({}), &response),
        "ping after cancellation");
  Check(RpcErrorCode(response) == 0, "ping after cancellation succeeds");
  const JsonValue* ping_id = response.Find("id");
  int64_t actual_ping_id = 0;
  Check(ping_id != nullptr && ping_id->IsNumber() &&
            mcp_test::GetInt64(response, "id", &actual_ping_id) &&
            actual_ping_id == ping_after_id,
        "no stale canceled response preempts next response");

  // Request timeout on pipe transport becomes a tool error and audit record.
  const int timeout_id = client.next_id++;
  JsonValue resume_request = JsonValue::Object(
      {{"jsonrpc", "2.0"},
       {"id", timeout_id},
       {"method", "tools/call"},
       {"params",
        JsonValue::Object({{"name", "wenyi.debug.resume"},
                           {"arguments", JsonValue::Object({})}})}});
  Check(client.process().WriteLine(SerializeJson(resume_request)),
        "write timed-out tool request");
  got_command = ReadPipeLine(pipe, &pipe_pending, &pipe_line, 5000);
  Check(got_command, "pipe target received timeout diagnostic command");
  Check(client.process().ReadLine(&line, 3000, {}, &timed_out) && !timed_out,
        "timed-out tool returns response");
  JsonValue timeout_response;
  Check(mcp_test::ParseDoc(line, &timeout_response),
        "timed-out tool response parses");
  JsonValue timeout_structured;
  bool timeout_is_error = false;
  Check(DecodeToolCall(timeout_response, &timeout_structured,
                       &timeout_is_error) &&
            timeout_is_error,
        "timed-out tool returns MCP tool error");
  {
    const JsonValue* error_field = timeout_structured.Find("error");
    std::string code;
    Check(error_field != nullptr &&
              mcp_test::GetString(*error_field, "code", &code) &&
              code == "transport_error",
          "pipe timeout maps to transport_error");
  }
  Check(client.SendRequestWithId(client.next_id++, "ping",
                                 JsonValue::Object({}), &response),
        "ping after transport timeout");
  Check(RpcErrorCode(response) == 0, "server alive after transport timeout");

  int exit_code = -1;
  Check(client.CloseClean(&exit_code), "pipe-attached clean shutdown");
  Check(exit_code == 0, "pipe-attached exit 0");
  Check(!client.IsRunning(), "pipe-attached process exited");
  CloseHandle(pipe);

  const std::vector<JsonValue> audit_records =
      mcp_test::ReadJsonlFile(root / "audit.jsonl");
  CheckAuditBasics(audit_records, "mcp-cancel-tester", "mcp-cancel-session",
                   "control");
  Check(CountAuditRecords(audit_records, "wenyi.debug.pause", "canceled",
                          cancel_id) == 1,
        "canceled tool audited exactly once");
  Check(CountAuditRecords(audit_records, "wenyi.debug.resume", "error",
                          timeout_id) == 1,
        "transport error audited exactly once");
  std::string audit_text;
  mcp_test::ReadFileString(root / "audit.jsonl", &audit_text);
  Check(audit_text.find(mcp_test::Utf8ToLowerPath(root)) == std::string::npos,
        "cancellation audit sanitizes root path");
}

struct ParityStep {
  std::string cli_command;
  std::string tool;
  JsonValue tool_args;
  std::string compare_kind = "exact";
};

void AppendParity(JsonValue command, std::string tool, JsonValue args,
                  std::string compare_kind,
                  std::vector<ParityStep>* steps) {
  ParityStep step;
  step.cli_command = mcp_test::JsonCompact(command);
  step.tool = std::move(tool);
  step.tool_args = std::move(args);
  step.compare_kind = std::move(compare_kind);
  steps->push_back(std::move(step));
}

std::string ArtifactPathList(const JsonValue& manifest) {
  const JsonValue* artifacts = manifest.Find("artifacts");
  if (artifacts == nullptr || !artifacts->IsArray()) {
    return {};
  }
  std::string result;
  for (const JsonValue& artifact : artifacts->array) {
    std::string path;
    mcp_test::GetString(artifact, "path", &path);
    result += path;
    result.push_back(';');
  }
  return result;
}

void TestAiCliParity() {
  mcp_test::TempDir ai_temp("wenyi-mcp-ai-parity");
  mcp_test::TempDir mcp_temp("wenyi-mcp-mcp-parity");
  const std::filesystem::path ai_root = ai_temp.path();
  const std::filesystem::path mcp_root = mcp_temp.path();
  const std::string replay_jsonl =
      "{\"record\":\"frame\",\"dt\":0.016}\n"
      "{\"type\":0,\"x\":20,\"y\":20,\"button\":1}\n"
      "{\"type\":1,\"x\":20,\"y\":20,\"button\":1}\n"
      "{\"record\":\"frame\",\"dt\":0.016}\n";
  const JsonValue diff_before =
      mcp_test::JsonOrNull("{\"a\":1,\"b\":{\"c\":2}}");
  const JsonValue diff_after =
      mcp_test::JsonOrNull("{\"a\":9,\"b\":{\"c\":2}}");

  std::vector<ParityStep> steps;
  AppendParity(JsonValue::Object({{"command", "info"}}), "wenyi.info",
               JsonValue::Object({}), "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "snapshot"},
                                  {"kind", "core"},
                                  {"category", "scene"}}),
               "wenyi.snapshot",
               JsonValue::Object({{"kind", "core"}, {"category", "scene"}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "snapshot"},
                                  {"kind", "runtime"},
                                  {"category", "stores"}}),
               "wenyi.snapshot",
               JsonValue::Object({{"kind", "runtime"}, {"category", "stores"}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "automation.query"},
                                  {"role", "button"}}),
               "wenyi.automation.query",
               JsonValue::Object({{"role", "button"}}), "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "automation.query"},
                                  {"automation_id", "greeting.text"}}),
               "wenyi.automation.query",
               JsonValue::Object({{"automation_id", "greeting.text"}}), "exact",
               &steps);
  AppendParity(JsonValue::Object({{"command", "automation.invoke"},
                                  {"automation_id", "greeting.text"},
                                  {"action", "set_value"},
                                  {"value", "parity-text"}}),
               "wenyi.automation.invoke",
               JsonValue::Object({{"automation_id", "greeting.text"},
                                  {"action", "set_value"},
                                  {"value", "parity-text"}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "automation.query"},
                                  {"automation_id", "greeting.text"}}),
               "wenyi.automation.query",
               JsonValue::Object({{"automation_id", "greeting.text"}}), "exact",
               &steps);
  AppendParity(JsonValue::Object({{"command", "debug.state"}}),
               "wenyi.debug.state", JsonValue::Object({}), "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "debug.pause"}}),
               "wenyi.debug.pause", JsonValue::Object({}), "exact", &steps);
  AppendParity(JsonValue::Object(
                   {{"command", "debug.step"}, {"kind", "frame"}}),
               "wenyi.debug.step", JsonValue::Object({{"kind", "frame"}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "debug.resume"}}),
               "wenyi.debug.resume", JsonValue::Object({}), "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "debug.state"}}),
               "wenyi.debug.state", JsonValue::Object({}), "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "debug.breakpoint.add"},
                                  {"domain", "component"},
                                  {"target", 2}}),
               "wenyi.breakpoint.add",
               JsonValue::Object({{"domain", "component"}, {"target", 2}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "debug.breakpoint.list"}}),
               "wenyi.breakpoint.list", JsonValue::Object({}), "exact",
               &steps);
  AppendParity(JsonValue::Object({{"command", "debug.breakpoint.clear"}}),
               "wenyi.breakpoint.clear", JsonValue::Object({}), "exact",
               &steps);
  const JsonValue watch_condition = JsonValue::Object(
      {{"source", "state"}, {"id", 273}, {"key", 1}, {"op", "gt"}, {"value", 5}});
  AppendParity(
      JsonValue::Object({{"command", "debug.watch.add"},
                         {"label", "count"},
                         {"condition", watch_condition}}),
      "wenyi.watch.add",
      JsonValue::Object(
          {{"label", "count"}, {"condition", watch_condition}}),
      "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "debug.watch.list"}}),
               "wenyi.watch.list", JsonValue::Object({}), "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "debug.watch.clear"}}),
               "wenyi.watch.clear", JsonValue::Object({}), "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "input.pointer"},
                                  {"event", "down"},
                                  {"x", 10},
                                  {"y", 10},
                                  {"button", 1}}),
               "wenyi.inject",
               JsonValue::Object({{"kind", "pointer"},
                                  {"event", "down"},
                                  {"x", 10},
                                  {"y", 10},
                                  {"button", 1}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "input.pointer"},
                                  {"event", "up"},
                                  {"x", 10},
                                  {"y", 10},
                                  {"button", 1}}),
               "wenyi.inject",
               JsonValue::Object({{"kind", "pointer"},
                                  {"event", "up"},
                                  {"x", 10},
                                  {"y", 10},
                                  {"button", 1}}),
               "exact", &steps);
  AppendParity(JsonValue::Object(
                   {{"command", "input.text"}, {"text", "parity-input"}}),
               "wenyi.inject",
               JsonValue::Object({{"kind", "text"}, {"text", "parity-input"}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "replay.run"},
                                  {"jsonl", replay_jsonl}}),
               "wenyi.replay.run", JsonValue::Object({{"jsonl", replay_jsonl}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "diff"},
                                  {"before", diff_before},
                                  {"after", diff_after},
                                  {"ignore", JsonValue::Array({"b/**"})}}),
               "wenyi.diff",
               JsonValue::Object({{"before", diff_before},
                                  {"after", diff_after},
                                  {"ignore", JsonValue::Array({"b/**"})}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "wait"},
                                  {"condition", "settled"},
                                  {"timeout_ms", 1000}}),
               "wenyi.wait",
               JsonValue::Object({{"condition", "settled"},
                                  {"timeout_ms", 1000}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "snapshot"},
                                  {"kind", "core"},
                                  {"category", "scene"}}),
               "wenyi.snapshot",
               JsonValue::Object({{"kind", "core"}, {"category", "scene"}}),
               "exact", &steps);
  AppendParity(JsonValue::Object({{"command", "snapshot"},
                                  {"kind", "runtime"},
                                  {"category", "stores"}}),
               "wenyi.snapshot",
               JsonValue::Object({{"kind", "runtime"}, {"category", "stores"}}),
               "exact", &steps);
  AppendParity(JsonValue::Object(
                   {{"command", "capture"},
                    {"path", (ai_root / "parity.bmp").generic_string()}}),
               "wenyi.capture", JsonValue::Object({{"path", "parity.bmp"}}),
               "capture", &steps);
  AppendParity(JsonValue::Object(
                   {{"command", "capture"},
                    {"path", (ai_root / "parity2.bmp").generic_string()}}),
               "wenyi.capture", JsonValue::Object({{"path", "parity2.bmp"}}),
               "capture", &steps);
  AppendParity(JsonValue::Object(
                   {{"command", "image.diff"},
                    {"before_path", (ai_root / "parity.bmp").generic_string()},
                    {"after_path", (ai_root / "parity2.bmp").generic_string()},
                    {"tolerance", 0}}),
               "wenyi.image.diff",
               JsonValue::Object({{"before_path", "parity.bmp"},
                                  {"after_path", "parity2.bmp"},
                                  {"tolerance", 0}}),
               "exact", &steps);
  AppendParity(JsonValue::Object(
                   {{"command", "bundle.write"},
                    {"path", (ai_root / "parity-bundle").generic_string()}}),
               "wenyi.bundle",
               JsonValue::Object(
                   {{"path", "parity-bundle"}, {"capture", true}}),
               "bundle", &steps);

  // Run the AI CLI over a fresh deterministic session.
  std::string script_text;
  for (const ParityStep& step : steps) {
    script_text += step.cli_command;
    script_text.push_back('\n');
  }
  const std::filesystem::path script_path = ai_root / "parity_script.jsonl";
  const std::filesystem::path responses_path = ai_root / "parity_responses.jsonl";
  Check(mcp_test::WriteFileString(script_path, script_text),
        "write parity AI CLI script");
  const mcp_test::RunResult cli_run = mcp_test::RunProcess(
      WY_DEBUG_CLI_PATH,
      {"--session", "--script", script_path.string(), "--out",
       responses_path.string()},
      std::string(), 120000);
  Check(cli_run.started && cli_run.exited && cli_run.exit_code == 0,
        "AI CLI parity script exit 0");
  const std::vector<JsonValue> cli_responses =
      mcp_test::ReadJsonlFile(responses_path);
  Check(cli_responses.size() == steps.size(),
        "AI CLI emitted one response per parity step");

  // Run MCP over an equivalent fresh deterministic session.
  McpClient client;
  const std::vector<std::string> args = {
      "--stdio", "--session", "--mode", "admin", "--artifact-root",
      mcp_root.string(), "--audit", (mcp_root / "audit.jsonl").string(),
      "--actor", "parity-tester", "--session-id", "parity-session",
      "--max-wait-ms", "2000", "--max-requests-per-second", "100000"};
  std::string error;
  Check(client.Start(args, &error), "start parity MCP session: " + error);
  if (!error.empty()) {
    return;
  }
  Check(client.Initialize(), "parity MCP initialize");
  std::vector<JsonValue> mcp_results;
  for (const ParityStep& step : steps) {
    JsonValue response;
    Check(client.CallTool(step.tool, step.tool_args, &response, 10000),
          "parity MCP call " + step.tool);
    JsonValue structured;
    bool is_error = true;
    const bool decoded = DecodeToolCall(response, &structured, &is_error);
    Check(decoded && !is_error,
          "parity MCP result ok " + step.tool + " " +
              mcp_test::JsonCompact(step.tool_args));
    JsonValue result;
    if (decoded && mcp_test::ToolResult(structured, &result)) {
      mcp_results.push_back(std::move(result));
    } else {
      mcp_results.push_back(JsonValue());
    }
  }
  int exit_code = -1;
  Check(client.CloseClean(&exit_code), "parity MCP clean shutdown");
  Check(exit_code == 0, "parity MCP exit 0");

  Check(cli_responses.size() == steps.size() &&
            mcp_results.size() == steps.size(),
        "parity response counts match");
  if (cli_responses.size() == steps.size() &&
      mcp_results.size() == steps.size()) {
    for (size_t index = 0; index < steps.size(); ++index) {
      const ParityStep& step = steps[index];
      const JsonValue* cli_result = cli_responses[index].Find("result");
      bool cli_ok = false;
      mcp_test::GetBool(cli_responses[index], "ok", &cli_ok);
      Check(cli_ok && cli_result != nullptr,
            "AI CLI parity step ok " + std::to_string(index));
      if (!cli_ok || cli_result == nullptr) {
        continue;
      }
      const JsonValue& mcp_result = mcp_results[index];
      if (step.compare_kind == "exact") {
        const bool equal = mcp_test::JsonEqual(*cli_result, mcp_result);
        Check(equal, "AI CLI/MCP parity exact step " +
                         std::to_string(index) + " " + step.tool);
        if (!equal) {
          std::fprintf(stderr, "  CLI: %.500s\n  MCP: %.500s\n",
                       mcp_test::JsonCompact(*cli_result).c_str(),
                       mcp_test::JsonCompact(mcp_result).c_str());
        }
      } else if (step.compare_kind == "capture") {
        std::string cli_hash;
        std::string mcp_hash;
        int64_t cli_width = 0;
        int64_t mcp_width = 0;
        int64_t cli_height = 0;
        int64_t mcp_height = 0;
        Check(mcp_test::GetString(*cli_result, "rgba_sha256", &cli_hash) &&
                  mcp_test::GetString(mcp_result, "rgba_sha256", &mcp_hash) &&
                  cli_hash == mcp_hash,
              "capture parity rgba hash " + std::to_string(index));
        Check(mcp_test::GetInt64(*cli_result, "width", &cli_width) &&
                  mcp_test::GetInt64(mcp_result, "width", &mcp_width) &&
                  cli_width == mcp_width &&
                  mcp_test::GetInt64(*cli_result, "height", &cli_height) &&
                  mcp_test::GetInt64(mcp_result, "height", &mcp_height) &&
                  cli_height == mcp_height,
              "capture parity dimensions " + std::to_string(index));
      } else if (step.compare_kind == "bundle") {
        std::string cli_schema;
        std::string mcp_schema;
        Check(mcp_test::GetString(*cli_result, "schema", &cli_schema) &&
                  mcp_test::GetString(mcp_result, "schema", &mcp_schema) &&
                  cli_schema == mcp_schema && cli_schema == "wenyi.bundle",
              "bundle parity schema");
        bool cli_capture = false;
        bool mcp_capture = false;
        Check(mcp_test::GetBool(*cli_result, "capture_included", &cli_capture) &&
                  mcp_test::GetBool(mcp_result, "capture_included",
                                    &mcp_capture) &&
                  cli_capture == mcp_capture,
              "bundle parity capture_included");
        const JsonValue* cli_redaction = cli_result->Find("redaction");
        const JsonValue* mcp_redaction = mcp_result.Find("redaction");
        Check(cli_redaction != nullptr && mcp_redaction != nullptr &&
                  mcp_test::JsonEqual(*cli_redaction, *mcp_redaction),
              "bundle parity redaction object");
        Check(ArtifactPathList(*cli_result) == ArtifactPathList(mcp_result),
              "bundle parity artifact path list");
        int64_t cli_commands = 0;
        int64_t mcp_commands = 0;
        Check(mcp_test::GetInt64(*cli_result, "commands", &cli_commands) &&
                  mcp_test::GetInt64(mcp_result, "commands", &mcp_commands) &&
                  cli_commands == mcp_commands,
              "bundle parity command count");
      }
    }
  }
  // Capture BMP bytes match byte-for-byte.
  std::string ai_bmp;
  std::string mcp_bmp;
  Check(mcp_test::ReadFileString(ai_root / "parity.bmp", &ai_bmp) &&
            mcp_test::ReadFileString(mcp_root / "parity.bmp", &mcp_bmp) &&
            !ai_bmp.empty() && ai_bmp == mcp_bmp,
        "AI CLI/MCP captured frame bytes match");
  std::string ai_scene;
  std::string mcp_scene;
  Check(mcp_test::ReadFileString(
            ai_root / "parity-bundle" / "snapshots" / "core.scene.json",
            &ai_scene) &&
            mcp_test::ReadFileString(
                mcp_root / "parity-bundle" / "snapshots" / "core.scene.json",
                &mcp_scene) &&
            !ai_scene.empty(),
        "parity bundle scene snapshots readable");
  JsonValue ai_scene_json;
  JsonValue mcp_scene_json;
  Check(mcp_test::ParseDoc(ai_scene, &ai_scene_json) &&
            mcp_test::ParseDoc(mcp_scene, &mcp_scene_json) &&
            mcp_test::JsonEqual(ai_scene_json, mcp_scene_json),
        "AI CLI/MCP bundle scene snapshots semantically equal");
}

// Live target fixture matching the deterministic session model. It is hosted
// on this test's owner thread and serviced through wy_context_poll_events.
struct LiveFixture {
  wy_context* ctx = nullptr;
  wy_app* app = nullptr;
  wy_store* store = nullptr;
  wy_store_slice counter_slice = 0;
  wy_component greeting = 0;
  wy_component button = 0;
  wy_app_window window = 0;
  wy_app_route route = 0;
  uint64_t counter_key = 1;
  uint64_t text_key = 2;
  uint64_t message_id = 0x555;
  int task_runs = 0;
};

wy_str LiveStr(const char* text) {
  wy_str value = {};
  value.data = text;
  value.len = static_cast<uint32_t>(std::strlen(text));
  value.flags = WY_STR_STATIC;
  return value;
}

wy_context* CreateLiveContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component MakeLiveComponent(wy_context* ctx, uint32_t type,
                               const char* debug_name, const char* a11y_name,
                               int32_t role) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = wy_context_root(ctx);
  desc.debug_name = LiveStr(debug_name);
  desc.a11y_name = LiveStr(a11y_name);
  desc.a11y_role = role;
  wy_component component = 0;
  if (wy_component_create(ctx, &desc, &component) != WY_OK) {
    return 0;
  }
  return component;
}

wy_status WY_CALL LiveBuildHome(void* user, const wy_app_page_context* page,
                                wy_component* out_root) {
  (void)user;
  if (page == nullptr || out_root == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_TEXT;
  desc.parent = page->parent;
  desc.debug_name = LiveStr("page.home.root");
  desc.a11y_name = LiveStr("Home");
  desc.a11y_role = WY_A11Y_ROLE_LABEL;
  wy_component root = 0;
  const wy_status status =
      wy_component_create(page->scene_context, &desc, &root);
  if (status == WY_OK) {
    wy_component_set_str(page->scene_context, root, WY_PROP_TEXT, "home", 4);
    *out_root = root;
  }
  return status;
}

wy_status WY_CALL LiveComputePlusOne(void* user, wy_value* out) {
  auto* fixture = static_cast<LiveFixture*>(user);
  if (fixture == nullptr || out == nullptr || fixture->store == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_value value = wy_value_zero();
  const wy_status status =
      wy_store_get(fixture->store, fixture->counter_slice,
                   fixture->counter_key, &value);
  if (status != WY_OK) {
    return status;
  }
  *out = wy_value_i64(value.i64 + 1);
  return WY_OK;
}

void WY_CALL LiveOnMessage(void* user, wy_app_window sender,
                           wy_app_window target, wy_app_message message,
                           const wy_value* payload) {
  (void)user;
  (void)sender;
  (void)target;
  (void)message;
  (void)payload;
}

void WY_CALL LiveOnTask(void* user) {
  auto* fixture = static_cast<LiveFixture*>(user);
  if (fixture != nullptr) {
    ++fixture->task_runs;
  }
}

bool InitLiveFixture(LiveFixture* fixture, const std::string& pipe_name) {
  _putenv_s("WENYI_INSPECTOR_PIPE", pipe_name.c_str());
  fixture->ctx = CreateLiveContext();
  _putenv_s("WENYI_INSPECTOR_PIPE", "");
  if (fixture->ctx == nullptr) {
    return false;
  }
  wy_style root_style = {};
  wy_style_init(&root_style);
  root_style.background = wy_color{10, 16, 28, 255};
  wy_node_set_style(fixture->ctx, wy_context_root(fixture->ctx), &root_style);
  fixture->greeting = MakeLiveComponent(fixture->ctx, WY_TYPE_TEXT,
                                        "greeting.text", "Greeting",
                                        WY_A11Y_ROLE_LABEL);
  fixture->button = MakeLiveComponent(fixture->ctx, WY_TYPE_BUTTON,
                                      "action.save", "Save",
                                      WY_A11Y_ROLE_BUTTON);
  const wy_component input =
      MakeLiveComponent(fixture->ctx, WY_TYPE_INPUT, "search.query", "Search",
                        WY_A11Y_ROLE_TEXT_INPUT);
  const wy_component password =
      MakeLiveComponent(fixture->ctx, WY_TYPE_INPUT, "login.password",
                        "Password", WY_A11Y_ROLE_TEXT_INPUT);
  const wy_value secure = wy_value_bool(1);
  wy_component_set(fixture->ctx, password, WY_PROP_SECURE, &secure);
  if (fixture->greeting == 0 || fixture->button == 0 || input == 0 ||
      password == 0) {
    return false;
  }
  wy_component_set_str(fixture->ctx, fixture->greeting, WY_PROP_TEXT, "hello",
                       5);

  wy_app_config app_config = {};
  wy_app_config_init(&app_config);
  app_config.context = fixture->ctx;
  if (wy_app_create(&app_config, &fixture->app) != WY_OK) {
    return false;
  }
  fixture->store = wy_app_store(fixture->app);
  if (fixture->store == nullptr) {
    return false;
  }
  wy_store_field_desc fields[2] = {};
  fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[0].key = fixture->counter_key;
  fields[0].value_kind = WY_VALUE_I64;
  fields[0].name = LiveStr("count");
  fields[1].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  fields[1].key = fixture->text_key;
  fields[1].value_kind = WY_VALUE_STR;
  fields[1].name = LiveStr("label");
  wy_store_slice_desc slice_desc = {};
  slice_desc.struct_size = WY_STORE_SLICE_DESC_MIN_SIZE;
  slice_desc.id = 0x111;
  slice_desc.scope = WY_STORE_SCOPE_APP;
  slice_desc.name = LiveStr("app.counter");
  slice_desc.fields = fields;
  slice_desc.field_count = 2;
  if (wy_store_slice_create(fixture->store, &slice_desc,
                            &fixture->counter_slice) != WY_OK) {
    return false;
  }
  const wy_value initial = wy_value_i64(5);
  wy_store_set(fixture->store, fixture->counter_slice, fixture->counter_key,
               &initial);
  const wy_value label = wy_value_str("bound", 5);
  wy_store_set(fixture->store, fixture->counter_slice, fixture->text_key,
               &label);

  wy_selector_dep dependency = {};
  dependency.struct_size = WY_SELECTOR_DEP_MIN_SIZE;
  dependency.slice = fixture->counter_slice;
  dependency.key = fixture->counter_key;
  wy_selector_desc selector_desc = {};
  selector_desc.struct_size = WY_SELECTOR_DESC_MIN_SIZE;
  selector_desc.id = 0x222;
  selector_desc.name = LiveStr("app.countPlusOne");
  selector_desc.dependencies = &dependency;
  selector_desc.dependency_count = 1;
  selector_desc.compute = LiveComputePlusOne;
  selector_desc.user = fixture;
  wy_selector selector = 0;
  if (wy_selector_create(fixture->store, &selector_desc, &selector) !=
      WY_OK) {
    return false;
  }
  wy_store_binding_desc binding_desc = {};
  binding_desc.struct_size = WY_STORE_BINDING_DESC_MIN_SIZE;
  binding_desc.source_kind = WY_BINDING_SOURCE_SLICE;
  binding_desc.property = WY_PROP_TEXT;
  binding_desc.slice = fixture->counter_slice;
  binding_desc.key = fixture->text_key;
  binding_desc.component = fixture->greeting;
  wy_binding binding = 0;
  if (wy_store_bind(fixture->store, &binding_desc, &binding) != WY_OK) {
    return false;
  }

  wy_app_window_desc window_desc = {};
  window_desc.struct_size = WY_APP_WINDOW_DESC_MIN_SIZE;
  window_desc.id = 0x333;
  window_desc.name = LiveStr("main-window");
  if (wy_app_window_register(fixture->app, &window_desc, &fixture->window) !=
      WY_OK) {
    return false;
  }
  wy_store_field_desc param_fields[1] = {};
  param_fields[0].struct_size = WY_STORE_FIELD_DESC_MIN_SIZE;
  param_fields[0].key = 1;
  param_fields[0].value_kind = WY_VALUE_STR;
  param_fields[0].name = LiveStr("tab");
  wy_app_route_desc route_desc = {};
  route_desc.struct_size = WY_APP_ROUTE_DESC_MIN_SIZE;
  route_desc.id = 0x444;
  route_desc.path = LiveStr("/home/:tab");
  route_desc.name = LiveStr("home");
  route_desc.params = param_fields;
  route_desc.param_count = 1;
  wy_app_page_ops ops = {};
  ops.struct_size = WY_APP_PAGE_OPS_MIN_SIZE;
  ops.build = LiveBuildHome;
  route_desc.ops = &ops;
  if (wy_app_route_register(fixture->app, &route_desc, &fixture->route) !=
      WY_OK) {
    return false;
  }
  const wy_str page_path = LiveStr("/home/debug");
  wy_app_router_navigate_path(fixture->app, page_path, nullptr, 0);

  wy_app_message_subscription_desc sub_desc = {};
  sub_desc.struct_size = WY_APP_MESSAGE_SUBSCRIPTION_DESC_MIN_SIZE;
  sub_desc.message = fixture->message_id;
  sub_desc.callback = LiveOnMessage;
  wy_app_message_subscription subscription = 0;
  wy_app_message_subscribe(fixture->app, &sub_desc, &subscription);
  const wy_value payload = wy_value_str("ping", 4);
  wy_app_message_send(fixture->app, 0, 0, fixture->message_id, &payload);
  wy_app_post_task(fixture->app, LiveOnTask, fixture, nullptr);
  if (wy_context_commit(fixture->ctx, WY_COMMIT_FORCE) == 0) {
    return false;
  }
  return true;
}

void DestroyLiveFixture(LiveFixture* fixture) {
  if (fixture->app != nullptr) {
    wy_app_destroy(fixture->app);
    fixture->app = nullptr;
  }
  if (fixture->ctx != nullptr) {
    wy_context_destroy(fixture->ctx);
    fixture->ctx = nullptr;
  }
}

void ExtractTopLevelJsonObjects(const std::string& text,
                                std::vector<JsonValue>* objects) {
  size_t index = 0;
  while (index < text.size()) {
    const size_t start = text.find('{', index);
    if (start == std::string::npos) {
      break;
    }
    int depth = 0;
    bool in_string = false;
    bool escaped = false;
    size_t end = std::string::npos;
    for (size_t cursor = start; cursor < text.size(); ++cursor) {
      const char character = text[cursor];
      if (in_string) {
        if (escaped) {
          escaped = false;
        } else if (character == '\\') {
          escaped = true;
        } else if (character == '"') {
          in_string = false;
        }
        continue;
      }
      if (character == '"') {
        in_string = true;
      } else if (character == '{') {
        ++depth;
      } else if (character == '}') {
        --depth;
        if (depth == 0) {
          end = cursor;
          break;
        }
      }
    }
    if (end == std::string::npos) {
      break;
    }
    JsonValue value;
    if (mcp_test::ParseDoc(text.substr(start, end - start + 1), &value)) {
      objects->push_back(std::move(value));
    }
    index = end + 1;
  }
}

void TestHumanInspectorParity() {
  const std::string replay_jsonl =
      "{\"record\":\"frame\",\"dt\":0.016}\n"
      "{\"type\":0,\"x\":20,\"y\":20,\"button\":1}\n"
      "{\"type\":1,\"x\":20,\"y\":20,\"button\":1}\n"
      "{\"record\":\"frame\",\"dt\":0.016}\n";
  const JsonValue diff_before =
      mcp_test::JsonOrNull("{\"a\":1,\"b\":{\"c\":2}}");
  const JsonValue diff_after =
      mcp_test::JsonOrNull("{\"a\":9,\"b\":{\"c\":2}}");
  std::vector<JsonValue> console_objects;
  std::vector<JsonValue> cli_results;
  std::vector<JsonValue> mcp_results;
  std::filesystem::path console_capture;
  std::filesystem::path cli_capture;
  std::filesystem::path mcp_capture;
  std::filesystem::path console_bundle;
  std::filesystem::path cli_bundle;
  std::filesystem::path mcp_bundle;
  mcp_test::TempDir console_temp("wenyi-mcp-live-console");
  mcp_test::TempDir cli_temp("wenyi-mcp-live-cli");
  mcp_test::TempDir mcp_temp("wenyi-mcp-live-mcp");
  const std::string pipe_console =
      "wenyi-mcp-live-console-" + std::to_string(GetCurrentProcessId());
  const std::string pipe_cli =
      "wenyi-mcp-live-cli-" + std::to_string(GetCurrentProcessId());
  const std::string pipe_mcp =
      "wenyi-mcp-live-mcp-" + std::to_string(GetCurrentProcessId());

  // Human console inspector over the shared named-pipe JSON protocol.
  {
    LiveFixture target;
    Check(InitLiveFixture(&target, pipe_console), "create console live target");
    if (target.ctx != nullptr) {
      console_capture = console_temp.path() / "console.bmp";
      console_bundle = console_temp.path() / "console-bundle";
      const std::string console_script =
          "view scene\n"
          "raw " +
          mcp_test::JsonCompact(JsonValue::Object(
              {{"command", "automation.query"}, {"role", "button"}})) +
          "\n"
          "pause\n"
          "step frame\n"
          "resume\n"
          "state\n"
          "raw " +
          mcp_test::JsonCompact(JsonValue::Object(
              {{"command", "replay.run"}, {"jsonl", replay_jsonl}})) +
          "\n"
          "raw " +
          mcp_test::JsonCompact(JsonValue::Object(
              {{"command", "diff"},
               {"before", diff_before},
               {"after", diff_after},
               {"ignore", JsonValue::Array({"b/**"})}})) +
          "\n"
          "capture " + console_capture.generic_string() + "\n"
          "bundle " + console_bundle.generic_string() + "\n"
          "quit\n";
      const std::filesystem::path script_path =
          console_temp.path() / "console-script.txt";
      Check(mcp_test::WriteFileString(script_path, console_script),
            "write console parity script");
      ChildProcess console;
      std::string start_error;
      Check(console.Start(WY_INSPECTOR_CONSOLE_PATH,
                          {"--pipe", pipe_console, "--script",
                           script_path.string()},
                          &start_error),
            "start console inspector: " + start_error);
      int console_exit = -1;
      std::string console_out;
      std::string console_err;
      bool console_done = false;
      if (start_error.empty()) {
        console_done = console.ReadAllUntilExit(
            20000, [&] { wy_context_poll_events(target.ctx); }, &console_exit,
            &console_out, &console_err);
        if (!console_done) {
          console.Terminate();
        }
      }
      Check(console_done && console_exit == 0,
            "human console stream exited 0");
      if (!console_done || console_exit != 0) {
        std::fprintf(stderr, "  console stdout: %.800s\n  stderr: %.400s\n",
                     console_out.c_str(), console_err.c_str());
      }
      ExtractTopLevelJsonObjects(console_out, &console_objects);
      Check(console_objects.size() == 7,
            "human console emitted scene/automation/state/replay/diff/"
            "capture/bundle JSON results");
      Check(mcp_test::FileStartsWith(console_capture, "BM"),
            "human console wrote capture BMP");
      Check(std::filesystem::exists(console_bundle / "bundle.json"),
            "human console wrote bundle manifest");
    }
    DestroyLiveFixture(&target);
  }
  // Let the inspector reset its single client slot before destroying? destroy
  // closes the pipe; the next target has its own pipe.

  // AI CLI attach.
  {
    LiveFixture target;
    Check(InitLiveFixture(&target, pipe_cli), "create CLI live target");
    if (target.ctx != nullptr) {
      cli_capture = cli_temp.path() / "cli.bmp";
      cli_bundle = cli_temp.path() / "cli-bundle";
      std::string script_text;
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "snapshot"},
                          {"kind", "core"},
                          {"category", "scene"}})) +
                     "\n";
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "automation.query"}, {"role", "button"}})) +
                     "\n";
      script_text +=
          mcp_test::JsonCompact(JsonValue::Object({{"command", "debug.pause"}})) +
          "\n";
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "debug.step"}, {"kind", "frame"}})) +
                     "\n";
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "debug.resume"}})) +
                     "\n";
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "debug.state"}})) +
                     "\n";
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "replay.run"}, {"jsonl", replay_jsonl}})) +
                     "\n";
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "diff"},
                          {"before", diff_before},
                          {"after", diff_after},
                          {"ignore", JsonValue::Array({"b/**"})}})) +
                     "\n";
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "capture"},
                          {"path", cli_capture.generic_string()}})) +
                     "\n";
      script_text += mcp_test::JsonCompact(JsonValue::Object(
                         {{"command", "bundle.write"},
                          {"path", cli_bundle.generic_string()}})) +
                     "\n";
      const std::filesystem::path script_path =
          cli_temp.path() / "cli-script.jsonl";
      Check(mcp_test::WriteFileString(script_path, script_text),
            "write CLI parity script");
      ChildProcess cli;
      std::string start_error;
      Check(cli.Start(WY_DEBUG_CLI_PATH,
                      {"--attach", pipe_cli, "--script", script_path.string()},
                      &start_error),
            "start AI CLI attach: " + start_error);
      int cli_exit = -1;
      std::string cli_out;
      std::string cli_err;
      bool cli_done = false;
      if (start_error.empty()) {
        cli_done = cli.ReadAllUntilExit(
            20000, [&] { wy_context_poll_events(target.ctx); }, &cli_exit,
            &cli_out, &cli_err);
        if (!cli_done) {
          cli.Terminate();
        }
      }
      Check(cli_done && cli_exit == 0, "AI CLI attach exited 0");
      if (!cli_done || cli_exit != 0) {
        std::fprintf(stderr, "  cli stdout: %.800s\n  stderr: %.400s\n",
                     cli_out.c_str(), cli_err.c_str());
      }
      for (const std::string& line : mcp_test::SplitLines(cli_out)) {
        if (line.empty() || line[0] != '{') {
          continue;
        }
        JsonValue document;
        if (!mcp_test::ParseDoc(line, &document)) {
          continue;
        }
        bool ok = false;
        mcp_test::GetBool(document, "ok", &ok);
        const JsonValue* result = document.Find("result");
        if (ok && result != nullptr) {
          cli_results.push_back(*result);
        }
      }
      Check(cli_results.size() == 10, "AI CLI attach emitted 10 results");
      Check(mcp_test::FileStartsWith(cli_capture, "BM"),
            "AI CLI attach wrote capture BMP");
      Check(std::filesystem::exists(cli_bundle / "bundle.json"),
            "AI CLI attach wrote bundle manifest");
    }
    DestroyLiveFixture(&target);
  }

  // MCP attach.
  {
    LiveFixture target;
    Check(InitLiveFixture(&target, pipe_mcp), "create MCP live target");
    if (target.ctx != nullptr) {
      mcp_capture = mcp_temp.path() / "capture.bmp";
      mcp_bundle = mcp_temp.path() / "bundle";
      McpClient client;
      const std::vector<std::string> args = {
          "--stdio", "--attach", pipe_mcp, "--mode", "admin",
          "--artifact-root", mcp_temp.path().string(), "--audit",
          (mcp_temp.path() / "audit.jsonl").string(), "--actor",
          "mcp-live-parity", "--session-id", "mcp-live-parity",
          "--max-wait-ms", "2000", "--max-requests-per-second", "100000",
          "--request-timeout-ms", "10000"};
      std::string start_error;
      Check(client.Start(args, &start_error),
            "start MCP attach parity: " + start_error);
      auto tick = [&] { wy_context_poll_events(target.ctx); };
      if (start_error.empty()) {
        Check(client.Initialize(tick), "MCP attach parity initialize");
        struct LiveCall {
          std::string tool;
          JsonValue args;
        };
        std::vector<LiveCall> calls;
        calls.push_back(
            {"wenyi.snapshot",
             JsonValue::Object({{"kind", "core"}, {"category", "scene"}})});
        calls.push_back(
            {"wenyi.automation.query", JsonValue::Object({{"role", "button"}})});
        calls.push_back({"wenyi.debug.pause", JsonValue::Object({})});
        calls.push_back(
            {"wenyi.debug.step", JsonValue::Object({{"kind", "frame"}})});
        calls.push_back({"wenyi.debug.resume", JsonValue::Object({})});
        calls.push_back({"wenyi.debug.state", JsonValue::Object({})});
        calls.push_back(
            {"wenyi.replay.run", JsonValue::Object({{"jsonl", replay_jsonl}})});
        calls.push_back(
            {"wenyi.diff",
             JsonValue::Object({{"before", diff_before},
                                {"after", diff_after},
                                {"ignore", JsonValue::Array({"b/**"})}})});
        calls.push_back(
            {"wenyi.capture", JsonValue::Object({{"path", "capture.bmp"}})});
        calls.push_back(
            {"wenyi.bundle",
             JsonValue::Object({{"path", "bundle"}, {"capture", true}})});
        for (const LiveCall& call : calls) {
          JsonValue response;
          Check(client.CallTool(call.tool, call.args, &response, 10000, tick),
                "MCP attach parity call " + call.tool);
          JsonValue structured;
          bool is_error = true;
          const bool decoded = DecodeToolCall(response, &structured, &is_error);
          Check(decoded && !is_error,
                "MCP attach parity result ok " + call.tool);
          JsonValue result;
          if (decoded && mcp_test::ToolResult(structured, &result)) {
            mcp_results.push_back(std::move(result));
          } else {
            mcp_results.push_back(JsonValue());
          }
        }
        int exit_code = -1;
        Check(client.CloseClean(&exit_code, 8000, tick),
              "MCP attach parity clean shutdown");
        Check(exit_code == 0, "MCP attach parity exit 0");
      }
      Check(mcp_test::FileStartsWith(mcp_capture, "BM"),
            "MCP attach wrote capture BMP");
      Check(std::filesystem::exists(mcp_bundle / "bundle.json"),
            "MCP attach wrote bundle manifest");
    }
    DestroyLiveFixture(&target);
  }

  Check(console_objects.size() == 7 && cli_results.size() == 10 &&
            mcp_results.size() == 10,
        "human/AI/MCP parity result counts");
  if (console_objects.size() == 7 && cli_results.size() == 10 &&
      mcp_results.size() == 10) {
    auto normalize_serial = [](JsonValue value) {
      JsonValue* context = value.FindMutable("context");
      if (context != nullptr && context->IsObject()) {
        JsonValue* serial = context->FindMutable("scene_serial");
        if (serial != nullptr) {
          *serial = JsonValue(0);
        }
      }
      return value;
    };
    auto check_triple = [&](const JsonValue& human, const JsonValue& ai,
                            const JsonValue& mcp, const std::string& label) {
      JsonValue human_normalized = normalize_serial(human);
      JsonValue ai_normalized = normalize_serial(ai);
      JsonValue mcp_normalized = normalize_serial(mcp);
      const bool human_ai =
          mcp_test::JsonEqual(human_normalized, ai_normalized);
      const bool human_mcp =
          mcp_test::JsonEqual(human_normalized, mcp_normalized);
      const bool ai_mcp = mcp_test::JsonEqual(ai_normalized, mcp_normalized);
      Check(human_ai && human_mcp && ai_mcp,
            "human/AI/MCP semantic parity: " + label);
      if (!(human_ai && human_mcp && ai_mcp)) {
        std::fprintf(stderr,
                     "  parity %s\n  human: %.300s\n  ai: %.300s\n  mcp: %.300s\n",
                     label.c_str(), mcp_test::JsonCompact(human).c_str(),
                     mcp_test::JsonCompact(ai).c_str(),
                     mcp_test::JsonCompact(mcp).c_str());
      }
    };
    check_triple(console_objects[0], cli_results[0], mcp_results[0],
                 "snapshot scene");
    check_triple(console_objects[1], cli_results[1], mcp_results[1],
                 "automation query");
    check_triple(console_objects[2], cli_results[5], mcp_results[5],
                 "pause/step/resume state");
    check_triple(console_objects[3], cli_results[6], mcp_results[6],
                 "replay");
    check_triple(console_objects[4], cli_results[7], mcp_results[7], "diff");
    std::string human_hash;
    std::string ai_hash;
    std::string mcp_hash;
    int64_t human_width = 0;
    int64_t ai_width = 0;
    int64_t mcp_width = 0;
    int64_t human_height = 0;
    int64_t ai_height = 0;
    int64_t mcp_height = 0;
    Check(mcp_test::GetString(console_objects[5], "rgba_sha256", &human_hash) &&
              mcp_test::GetString(cli_results[8], "rgba_sha256", &ai_hash) &&
              mcp_test::GetString(mcp_results[8], "rgba_sha256", &mcp_hash) &&
              human_hash == ai_hash && human_hash == mcp_hash &&
              !human_hash.empty(),
          "human/AI/MCP capture rgba hash parity");
    Check(mcp_test::GetInt64(console_objects[5], "width", &human_width) &&
              mcp_test::GetInt64(console_objects[5], "height", &human_height) &&
              mcp_test::GetInt64(cli_results[8], "width", &ai_width) &&
              mcp_test::GetInt64(cli_results[8], "height", &ai_height) &&
              mcp_test::GetInt64(mcp_results[8], "width", &mcp_width) &&
              mcp_test::GetInt64(mcp_results[8], "height", &mcp_height) &&
              human_width == ai_width && human_width == mcp_width &&
              human_height == ai_height && human_width == mcp_width,
          "human/AI/MCP capture dimensions parity");
    std::string console_bmp;
    std::string cli_bmp;
    std::string mcp_bmp;
    Check(mcp_test::ReadFileString(console_capture, &console_bmp) &&
              mcp_test::ReadFileString(cli_capture, &cli_bmp) &&
              mcp_test::ReadFileString(mcp_capture, &mcp_bmp) &&
              !console_bmp.empty() && console_bmp == cli_bmp &&
              console_bmp == mcp_bmp,
          "human/AI/MCP capture BMP bytes match");

    auto check_bundle_pair = [&](const JsonValue& first,
                                 const JsonValue& second,
                                 const std::string& label) {
      std::string first_schema;
      std::string second_schema;
      Check(mcp_test::GetString(first, "schema", &first_schema) &&
                mcp_test::GetString(second, "schema", &second_schema) &&
                first_schema == second_schema && first_schema == "wenyi.bundle",
            "bundle parity schema " + label);
      bool first_capture = false;
      bool second_capture = false;
      Check(mcp_test::GetBool(first, "capture_included", &first_capture) &&
                mcp_test::GetBool(second, "capture_included", &second_capture) &&
                first_capture == second_capture,
            "bundle parity capture flag " + label);
      const JsonValue* first_redaction = first.Find("redaction");
      const JsonValue* second_redaction = second.Find("redaction");
      Check(first_redaction != nullptr && second_redaction != nullptr &&
                mcp_test::JsonEqual(*first_redaction, *second_redaction),
            "bundle parity redaction " + label);
      Check(ArtifactPathList(first) == ArtifactPathList(second),
            "bundle parity artifacts " + label);
    };
    check_bundle_pair(console_objects[6], cli_results[9], "human/AI");
    check_bundle_pair(console_objects[6], mcp_results[9], "human/MCP");
    check_bundle_pair(cli_results[9], mcp_results[9], "AI/MCP");
    std::string console_frame;
    std::string cli_frame;
    std::string mcp_frame;
    Check(mcp_test::ReadFileString(console_bundle / "captures" / "frame.bmp",
                                   &console_frame) &&
              mcp_test::ReadFileString(cli_bundle / "captures" / "frame.bmp",
                                       &cli_frame) &&
              mcp_test::ReadFileString(mcp_bundle / "captures" / "frame.bmp",
                                       &mcp_frame) &&
              !console_frame.empty() && console_frame == cli_frame &&
              console_frame == mcp_frame,
          "human/AI/MCP bundle capture frames match");
  }
}

}  // namespace

void TestStrictRedactionAndFrameworkLease() {
  mcp_test::TempDir temp("wenyi-mcp-strict");
  const std::filesystem::path root = temp.path();
  McpClient client;
  const std::vector<std::string> args = {
      "--stdio", "--session", "--mode", "admin", "--strict-redaction",
      "--artifact-root", root.string(), "--audit",
      (root / "audit.jsonl").string(), "--actor", "strict-tester",
      "--session-id", "strict-session", "--max-requests-per-second",
      "100000"};
  std::string error;
  Check(client.Start(args, &error), "start strict MCP session: " + error);
  if (!error.empty()) {
    return;
  }
  Check(client.Initialize(), "strict MCP initialize");
  JsonValue response;
  Check(client.CallTool(
            "wenyi.snapshot",
            JsonValue::Object({{"kind", "runtime"}, {"category", "stores"}}),
            &response, 10000),
        "strict snapshot call");
  JsonValue structured;
  bool is_error = true;
  const bool decoded = DecodeToolCall(response, &structured, &is_error) &&
                       !is_error;
  Check(decoded, "strict snapshot tool ok");
  JsonValue snapshot;
  const bool has_result =
      decoded && mcp_test::ToolResult(structured, &snapshot);
  Check(has_result, "strict snapshot result");
  if (has_result) {
    const std::string compact = mcp_test::JsonCompact(snapshot);
    Check(compact.find("\"sensitivity\":\"strict\"") != std::string::npos,
          "strict MCP snapshot redacts values");
    Check(compact.find("\"text\":\"bound\"") == std::string::npos,
          "strict MCP snapshot removes unannotated store text");
  }

  JsonValue capabilities_response;
  Check(client.SendRequestWithId(client.next_id++, "resources/read",
                                 JsonValue::Object(
                                     {{"uri", "wenyi://session/capabilities"}}),
                                 &capabilities_response),
        "strict capabilities read");
  const JsonValue* cap_result = capabilities_response.Find("result");
  const JsonValue* contents =
      cap_result == nullptr ? nullptr : cap_result->Find("contents");
  const JsonValue* first_content =
      contents == nullptr || !contents->IsArray() || contents->array.empty()
          ? nullptr
          : &contents->array.front();
  std::string cap_text;
  Check(first_content != nullptr &&
            mcp_test::GetString(*first_content, "text", &cap_text),
        "strict capabilities text");
  JsonValue cap_envelope;
  Check(mcp_test::ParseDoc(cap_text, &cap_envelope),
        "strict capabilities envelope parses");
  const JsonValue* cap_data = cap_envelope.Find("data");
  const JsonValue* redaction =
      cap_data == nullptr ? nullptr : cap_data->Find("redaction");
  bool strict_mode = false;
  Check(redaction != nullptr &&
            mcp_test::GetBool(*redaction, "strict_redaction", &strict_mode) &&
            strict_mode,
        "strict capabilities advertise strict redaction");
  const JsonValue* framework_session =
      cap_data == nullptr ? nullptr : cap_data->Find("framework_session");
  bool lease_active = false;
  Check(framework_session != nullptr &&
            mcp_test::GetBool(*framework_session, "lease_active", &lease_active) &&
            lease_active,
        "MCP acquired framework debug session lease");
  Check(framework_session != nullptr &&
            framework_session->Find("mode") != nullptr &&
            framework_session->Find("mode")->IsString() &&
            framework_session->Find("mode")->string == "admin",
        "framework lease mode admin");

  Check(client.CallTool("wenyi.bundle",
                        JsonValue::Object({{"path", "strict-bundle"},
                                           {"capture", false}}),
                        &response, 10000),
        "strict bundle call");
  Check(DecodeToolCall(response, &structured, &is_error) && !is_error,
        "strict bundle tool ok");
  std::string bundle_stores;
  Check(mcp_test::ReadFileString(
            root / "strict-bundle" / "snapshots" / "runtime.stores.json",
            &bundle_stores),
        "strict bundle stores readable");
  Check(bundle_stores.find("\"sensitivity\":\"strict\"") !=
            std::string::npos &&
            bundle_stores.find("\"text\":\"bound\"") == std::string::npos,
        "strict bundle redacts store values");
  std::string manifest_text;
  Check(mcp_test::ReadFileString(root / "strict-bundle" / "bundle.json",
                                 &manifest_text),
        "strict bundle manifest readable");
  Check(manifest_text.find("\"mode\":\"strict\"") != std::string::npos &&
            manifest_text.find("\"store_values\":\"redacted-strict\"") !=
                std::string::npos,
        "strict bundle manifest records strict policy");
  int exit_code = -1;
  Check(client.CloseClean(&exit_code), "strict MCP clean shutdown");
  Check(exit_code == 0, "strict MCP exit 0");
}

void TestFrameworkTakeoverIntegration() {
  mcp_test::TempDir temp("wenyi-mcp-framework-takeover");
  const std::filesystem::path root = temp.path();
  const std::string pipe_name =
      "wenyi-mcp-fw-takeover-" + std::to_string(GetCurrentProcessId());
  LiveFixture target;
  Check(InitLiveFixture(&target, pipe_name), "create framework takeover target");
  if (target.ctx == nullptr) {
    return;
  }
  const std::string takeover_command =
      "{\"command\":\"debug.session.takeover\",\"session_id\":\"human\","
      "\"lease_ms\":60000}";
  wy_buffer* takeover_buffer = nullptr;
  const wy_status takeover_status = wy_context_debug_command_json(
      target.ctx, takeover_command.c_str(),
      static_cast<uint32_t>(takeover_command.size()), &takeover_buffer);
  std::string takeover_response;
  if (takeover_buffer != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(takeover_buffer, &size);
    takeover_response.assign(data == nullptr ? "" : data, size);
    wy_buffer_release(takeover_buffer);
  }
  Check(takeover_status == WY_OK && takeover_response.find("\"ok\":true") !=
                                         std::string::npos,
        "framework human takeover acquired directly");

  McpClient client;
  const std::vector<std::string> args = {
      "--stdio", "--attach", pipe_name, "--mode", "control", "--artifact-root",
      root.string(), "--audit", (root / "audit.jsonl").string(), "--actor",
      "takeover-tester", "--session-id", "framework-ai",
      "--request-timeout-ms", "5000"};
  std::string error;
  Check(client.Start(args, &error),
        "start takeover MCP attach: " + error);
  auto tick = [&] { wy_context_poll_events(target.ctx); };
  if (!error.empty()) {
    DestroyLiveFixture(&target);
    return;
  }
  Check(client.Initialize(tick), "takeover MCP initialize");
  JsonValue response;
  Check(client.CallTool("wenyi.debug.pause", JsonValue::Object({}), &response,
                        10000, tick),
        "takeover pause call");
  JsonValue structured;
  bool is_error = false;
  Check(DecodeToolCall(response, &structured, &is_error) && is_error,
        "framework takeover denies control tool");
  const JsonValue* error_field = structured.Find("error");
  std::string code;
  Check(error_field != nullptr &&
            mcp_test::GetString(*error_field, "code", &code) &&
            code == "human_takeover",
        "framework takeover maps to human_takeover error");
  Check(client.CallTool("wenyi.snapshot",
                        JsonValue::Object({{"kind", "core"},
                                           {"category", "scene"}}),
                        &response, 10000, tick),
        "takeover observe snapshot call");
  Check(DecodeToolCall(response, &structured, &is_error) && !is_error,
        "framework takeover preserves observe");
  int exit_code = -1;
  Check(client.CloseClean(&exit_code, 8000, tick),
        "takeover MCP clean shutdown");
  Check(exit_code == 0, "takeover MCP exit 0");
  DestroyLiveFixture(&target);
}

int main(int argc, char** argv) {
  std::filesystem::path output_root = "build/dev/mcp_smoke";
  bool keep_output = false;
  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--out" && index + 1 < argc) {
      output_root = argv[++index];
      keep_output = true;
    }
  }
  TestStaticBoundary();
  TestObserveProtocol();
  TestControlMode();
  TestAdminArtifacts(output_root, keep_output);
  TestBounds();
  TestCancellationAndPipe();
  TestAiCliParity();
  TestHumanInspectorParity();
  TestStrictRedactionAndFrameworkLease();
  TestFrameworkTakeoverIntegration();

  if (mcp_test::Failures() != 0) {
    std::fprintf(stderr, "wenyi mcp tests failed: %d/%d checks\n",
                 mcp_test::Failures(), mcp_test::Checks());
    return 1;
  }
  std::printf("wenyi mcp tests ok: %d checks\n", mcp_test::Checks());
  return 0;
}
