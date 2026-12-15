// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "server.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <mutex>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_diagnostics.h"

namespace wenyi::mcp {
namespace {

constexpr const char* kServerName = "wenyi-mcp";
constexpr const char* kServerVersion = "0.1.0";
constexpr const char* kMcpSchema = "wenyi.mcp.v1.schema.json";
constexpr uint32_t kMcpSchemaVersion = 1;
constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kInternalError = -32603;
constexpr int kRateLimited = -32001;
constexpr int kNotInitialized = -32002;
constexpr int kCommandFailed = -32003;
constexpr int kResponseTooLarge = -32004;
constexpr size_t kMaxQueueDepth = 128;
constexpr size_t kMaxSchemaBytes = 1u * 1024u * 1024u;
constexpr size_t kMaxAuditParamsBytes = 8192;

const char* const kProtocolVersions[] = {
    "2024-11-05",
    "2025-03-26",
    "2025-06-18",
    "2025-11-25",
};
constexpr const char* kLatestProtocolVersion = "2025-11-25";

JsonValue Object(
    std::initializer_list<std::pair<std::string, JsonValue>> members) {
  return JsonValue::Object(members);
}

JsonValue Array(std::initializer_list<JsonValue> values) {
  return JsonValue::Array(values);
}

bool IsPathDelimiter(char character) {
  return character == '\0' || character == ' ' || character == '\t' ||
         character == '\n' || character == '\r' || character == '"' ||
         character == '\'' || character == ',' || character == ';' ||
         character == ']' || character == '}' || character == ')';
}

bool IsDrivePathAt(std::string_view text, size_t index) {
  if (index + 2 >= text.size()) {
    return false;
  }
  const unsigned char first = static_cast<unsigned char>(text[index]);
  if (!((first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z'))) {
    return false;
  }
  if (text[index + 1] != ':') {
    return false;
  }
  return text[index + 2] == '\\' || text[index + 2] == '/';
}

bool IsBoundaryAt(std::string_view text, size_t index) {
  if (index == 0) {
    return true;
  }
  const unsigned char previous = static_cast<unsigned char>(text[index - 1]);
  return !((previous >= 'a' && previous <= 'z') ||
           (previous >= 'A' && previous <= 'Z') ||
           (previous >= '0' && previous <= '9') || previous == '_' ||
           previous == '-' || previous == '.');
}

std::string LowerAscii(std::string text) {
  for (char& character : text) {
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<char>(character - 'A' + 'a');
    }
  }
  return text;
}

bool IsReservedDeviceSegment(std::string_view segment) {
  std::string upper = LowerAscii(std::string(segment));
  const size_t dot = upper.find('.');
  if (dot != std::string::npos) {
    upper.erase(dot);
  }
  if (upper == "con" || upper == "prn" || upper == "aux" || upper == "nul") {
    return true;
  }
  if (upper.size() == 4 &&
      (upper.rfind("com", 0) == 0 || upper.rfind("lpt", 0) == 0) &&
      upper[3] >= '1' && upper[3] <= '9') {
    return true;
  }
  return false;
}

bool PathWithinRoot(const std::filesystem::path& root,
                    const std::filesystem::path& candidate) {
  std::string root_text = root.lexically_normal().generic_string();
  std::string candidate_text = candidate.lexically_normal().generic_string();
#if defined(_WIN32)
  root_text = LowerAscii(std::move(root_text));
  candidate_text = LowerAscii(std::move(candidate_text));
#endif
  if (!root_text.empty() && root_text.back() != '/') {
    root_text.push_back('/');
  }
  if (candidate_text == root_text ||
      candidate_text + "/" == root_text) {
    return true;
  }
  return candidate_text.size() > root_text.size() &&
         candidate_text.compare(0, root_text.size(), root_text) == 0;
}

std::filesystem::path ResolveExistingPrefix(const std::filesystem::path& path) {
  std::error_code code;
  std::filesystem::path existing = path;
  while (!existing.empty() && !std::filesystem::exists(existing, code)) {
    const std::filesystem::path parent = existing.parent_path();
    if (parent == existing) {
      break;
    }
    existing = parent;
  }
  std::error_code canonical_code;
  const std::filesystem::path canonical =
      std::filesystem::weakly_canonical(existing, canonical_code);
  if (canonical_code || canonical.empty()) {
    return existing;
  }
  return canonical;
}

std::string UtcNow() {
  const std::time_t now = std::time(nullptr);
  std::tm utc = {};
#if defined(_WIN32)
  gmtime_s(&utc, &now);
#else
  gmtime_r(&now, &utc);
#endif
  char buffer[32] = {};
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return buffer;
}

uint64_t ElapsedMs(std::chrono::steady_clock::time_point start) {
  const auto elapsed = std::chrono::steady_clock::now() - start;
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
}

std::string ReadFileText(const std::filesystem::path& path, size_t max_bytes,
                         bool* ok) {
  *ok = false;
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) {
    return {};
  }
  std::string text((std::istreambuf_iterator<char>(file)),
                   std::istreambuf_iterator<char>());
  if (text.size() > max_bytes) {
    return {};
  }
  *ok = true;
  return text;
}

class PathGuard {
 public:
  bool Initialize(const std::filesystem::path& artifact_root,
                  std::string* error) {
    std::error_code code;
    std::filesystem::path root =
        std::filesystem::absolute(artifact_root, code);
    if (code) {
      if (error != nullptr) {
        *error = "cannot resolve artifact root";
      }
      return false;
    }
    root = root.lexically_normal();
    std::filesystem::create_directories(root, code);
    if (code) {
      if (error != nullptr) {
        *error = "cannot create artifact root";
      }
      return false;
    }
    root_ = root;
    std::error_code canonical_code;
    const std::filesystem::path canonical_root =
        std::filesystem::weakly_canonical(root_, canonical_code);
    root_canonical_ = canonical_code || canonical_root.empty()
                          ? root_
                          : canonical_root.lexically_normal();
    replacements_.clear();
    AddPathReplacement(root_, "<artifacts>");
    AddPathReplacement(root_canonical_, "<artifacts>");
    std::filesystem::path temp = std::filesystem::temp_directory_path(code);
    if (!code) {
      AddPathReplacement(temp, "<temp>");
    }
    AddEnvironmentPath("TEMP", "<temp>");
    AddEnvironmentPath("TMP", "<temp>");
    AddEnvironmentPath("USERPROFILE", "<user>");
    AddEnvironmentPath("HOME", "<home>");
    std::filesystem::path current = std::filesystem::current_path(code);
    if (!code) {
      AddPathReplacement(current, "<workspace>");
    }
    std::sort(replacements_.begin(), replacements_.end(),
              [](const auto& first, const auto& second) {
                return first.first.size() > second.first.size();
              });
    return true;
  }

  bool ResolveFile(std::string_view relative, bool create_parent,
                   std::string* absolute, std::string* normalized,
                   std::string* error) const {
    return Resolve(relative, false, create_parent, absolute, normalized,
                   error);
  }

  bool ResolveDirectory(std::string_view relative, std::string* absolute,
                        std::string* normalized, std::string* error) const {
    return Resolve(relative, true, true, absolute, normalized, error);
  }

  std::string Sanitize(std::string text) const {
    for (const auto& replacement : replacements_) {
      const std::string& needle = replacement.first;
      if (needle.size() < 4 || text.find(needle) == std::string::npos) {
        continue;
      }
      size_t position = 0;
      while ((position = text.find(needle, position)) != std::string::npos) {
        text.replace(position, needle.size(), replacement.second);
        position += replacement.second.size();
      }
    }
    return SanitizeAbsolutePaths(std::move(text));
  }

  void SanitizeJson(JsonValue* value) const {
    if (value == nullptr) {
      return;
    }
    if (value->IsString()) {
      value->string = Sanitize(std::move(value->string));
      return;
    }
    if (value->IsArray()) {
      for (JsonValue& item : value->array) {
        SanitizeJson(&item);
      }
      return;
    }
    if (value->IsObject()) {
      for (JsonMember& member : value->object) {
        SanitizeJson(&member.value);
      }
    }
  }

  const std::filesystem::path& root() const { return root_; }

 private:
  static std::string NormalizeRelative(std::string_view relative,
                                       std::string* error) {
    if (relative.empty() || relative.size() > 512) {
      *error = "path must be a non-empty relative path";
      return {};
    }
    std::string text(relative);
    std::replace(text.begin(), text.end(), '\\', '/');
    while (!text.empty() && text.back() == '/') {
      text.pop_back();
    }
    if (text.empty() || text.front() == '/' ||
        (text.size() >= 2 &&
         ((text[0] >= 'a' && text[0] <= 'z') ||
          (text[0] >= 'A' && text[0] <= 'Z')) &&
         text[1] == ':')) {
      *error = "path must be relative to the artifact root";
      return {};
    }
    size_t begin = 0;
    while (begin <= text.size()) {
      const size_t end = text.find('/', begin);
      const std::string segment =
          text.substr(begin, end == std::string::npos ? std::string::npos
                                                      : end - begin);
      if (segment.empty() || segment == "." || segment == "..") {
        *error = "path contains an invalid segment";
        return {};
      }
      if (segment.back() == '.' || segment.back() == ' ') {
        *error = "path segment ends with a dot or space";
        return {};
      }
      for (const char character : segment) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (byte < 0x20u || character == ':' || character == '<' ||
            character == '>' || character == '"' || character == '|' ||
            character == '?' || character == '*') {
          *error = "path contains an invalid character";
          return {};
        }
      }
      if (IsReservedDeviceSegment(segment)) {
        *error = "path contains a reserved device name";
        return {};
      }
      if (end == std::string::npos) {
        break;
      }
      begin = end + 1;
    }
    return text;
  }

  bool Resolve(std::string_view relative, bool directory, bool create,
               std::string* absolute, std::string* normalized,
               std::string* error) const {
    const std::string clean = NormalizeRelative(relative, error);
    if (clean.empty()) {
      return false;
    }
    std::error_code code;
    const std::filesystem::path path =
        (root_ / std::filesystem::path(clean)).lexically_normal();
    if (!PathWithinRoot(root_canonical_, ResolveExistingPrefix(path))) {
      *error = "path escapes the artifact root";
      return false;
    }
    if (create) {
      if (directory) {
        std::filesystem::create_directories(path, code);
      } else {
        std::filesystem::create_directories(path.parent_path(), code);
      }
      if (code) {
        *error = "cannot create artifact path";
        return false;
      }
    }
    std::error_code canonical_code;
    const std::filesystem::path canonical =
        std::filesystem::weakly_canonical(path, canonical_code);
    if (!canonical_code && !canonical.empty() &&
        !PathWithinRoot(root_canonical_, canonical)) {
      *error = "path escapes the artifact root";
      return false;
    }
    *absolute = path.generic_string();
    *normalized = clean;
    return true;
  }

  void AddPathReplacement(const std::filesystem::path& path,
                          const std::string& token) {
    std::string native = path.string();
    std::string generic = path.generic_string();
    std::string native_slashes = native;
    std::replace(native_slashes.begin(), native_slashes.end(), '\\', '/');
    std::string generic_backslashes = generic;
    std::replace(generic_backslashes.begin(), generic_backslashes.end(), '/',
                 '\\');
    for (const std::string& needle :
         {native, generic, native_slashes, generic_backslashes}) {
      if (needle.size() < 4) {
        continue;
      }
      const bool duplicate =
          std::any_of(replacements_.begin(), replacements_.end(),
                      [&needle](const auto& entry) {
                        return entry.first == needle;
                      });
      if (!duplicate) {
        replacements_.emplace_back(needle, token);
      }
    }
  }

  void AddEnvironmentPath(const char* name, const std::string& token) {
    const char* value = std::getenv(name);
    if (value == nullptr || std::strlen(value) < 4) {
      return;
    }
    AddPathReplacement(std::filesystem::path(value), token);
  }

  static std::string SanitizeAbsolutePaths(std::string text) {
    std::string out;
    size_t index = 0;
    while (index < text.size()) {
      if (IsBoundaryAt(text, index) && IsDrivePathAt(text, index)) {
        size_t end = index + 3;
        while (end < text.size() && !IsPathDelimiter(text[end])) {
          ++end;
        }
        out.append("<path>");
        index = end;
        continue;
      }
      if (IsBoundaryAt(text, index) && index + 1 < text.size() &&
          text[index] == '\\' && text[index + 1] == '\\') {
        size_t end = index + 2;
        while (end < text.size() && !IsPathDelimiter(text[end])) {
          ++end;
        }
        out.append("<unc-path>");
        index = end;
        continue;
      }
      out.push_back(text[index]);
      ++index;
    }
    return out;
  }

  std::filesystem::path root_;
  std::filesystem::path root_canonical_;
  std::vector<std::pair<std::string, std::string>> replacements_;
};

class AuditWriter {
 public:
  bool Open(const std::filesystem::path& path, std::string* error) {
    std::error_code code;
    if (!path.parent_path().empty()) {
      std::filesystem::create_directories(path.parent_path(), code);
      if (code) {
        if (error != nullptr) {
          *error = "cannot create audit directory";
        }
        return false;
      }
    }
    file_.open(path, std::ios::binary | std::ios::app);
    if (!file_.good()) {
      if (error != nullptr) {
        *error = "cannot open audit log";
      }
      return false;
    }
    return true;
  }

  bool Write(JsonValue record, std::string* error) {
    if (!file_.good()) {
      if (error != nullptr) {
        *error = "audit log is not open";
      }
      return false;
    }
    record.Set("seq", JsonValue(++sequence_));
    record.Set("time_utc", JsonValue(UtcNow()));
    const std::string line = SerializeJson(record);
    file_.write(line.data(), static_cast<std::streamsize>(line.size()));
    file_.put('\n');
    file_.flush();
    if (!file_.good()) {
      if (error != nullptr) {
        *error = "audit log write failed";
      }
      return false;
    }
    return true;
  }

  void Close() {
    if (file_.is_open()) {
      file_.flush();
      file_.close();
    }
  }

 private:
  std::ofstream file_;
  uint64_t sequence_ = 0;
};

class RateLimiter {
 public:
  explicit RateLimiter(uint32_t per_second)
      : rate_(per_second == 0 ? 1u : per_second),
        tokens_(static_cast<double>(rate_)),
        last_(std::chrono::steady_clock::now()) {}

  bool Allow() {
    const auto now = std::chrono::steady_clock::now();
    const double elapsed =
        std::chrono::duration<double>(now - last_).count();
    last_ = now;
    tokens_ = std::min<double>(static_cast<double>(rate_),
                               tokens_ + elapsed * static_cast<double>(rate_));
    if (tokens_ < 1.0) {
      return false;
    }
    tokens_ -= 1.0;
    return true;
  }

 private:
  uint32_t rate_;
  double tokens_;
  std::chrono::steady_clock::time_point last_;
};

enum class InboundKind {
  kLine,
  kOversize,
  kEof,
};

struct Inbound {
  InboundKind kind = InboundKind::kLine;
  std::string text;
};

enum class WorkKind {
  kTool,
  kResource,
};

enum class ResourceKind {
  kCore,
  kRuntime,
  kEnvironment,
  kCapabilities,
  kInspector,
};

struct WorkItem {
  WorkKind kind = WorkKind::kTool;
  JsonValue mcp_id;
  std::string id_key;
  std::string tool;
  std::string command_name;
  McpMode required_mode = McpMode::kObserve;
  bool audit_required = false;
  bool audit_written = false;
  JsonValue audit_params;
  std::string command_json;
  std::string schema_ref;
  std::string resource_uri;
  ResourceKind resource_kind = ResourceKind::kCore;
  uint32_t timeout_ms = 10000;
  std::atomic<bool> canceled{false};
  std::chrono::steady_clock::time_point started =
      std::chrono::steady_clock::now();
};

struct WorkResult {
  std::shared_ptr<WorkItem> item;
  bool transport_ok = false;
  std::string response;
  std::string error;
};

struct BundleRecord {
  std::string id;
  std::string uri;
  JsonValue manifest;
};

JsonValue MakeJsonRpcError(const JsonValue& id, int code, std::string message,
                           JsonValue data) {
  JsonValue error = Object({{"code", code}, {"message", std::move(message)}});
  if (!data.IsNull()) {
    error.Set("data", std::move(data));
  }
  return Object({{"jsonrpc", "2.0"}, {"id", id}, {"error", error}});
}

JsonValue MakeJsonRpcResult(const JsonValue& id, JsonValue result) {
  return Object({{"jsonrpc", "2.0"}, {"id", id}, {"result", result}});
}

bool IsValidId(const JsonValue& id) {
  return id.IsString() || id.IsNumber() || id.IsNull();
}

std::string IdKey(const JsonValue& id) {
  if (id.IsString()) {
    return "s:" + id.string;
  }
  if (id.IsNumber()) {
    return "n:" + (id.number_text.empty() ? SerializeJson(id)
                                         : id.number_text);
  }
  return "z:null";
}

JsonValue CommandEnvelope(std::string_view name) {
  return Object({{"schema", "wenyi.debug.command"},
                 {"schema_version", 1},
                 {"command", std::string(name)}});
}

bool CheckAllowedKeys(const JsonValue& args,
                      std::initializer_list<const char*> allowed,
                      std::string* error) {
  for (const JsonMember& member : args.object) {
    bool found = false;
    for (const char* key : allowed) {
      if (member.key == key) {
        found = true;
        break;
      }
    }
    if (!found) {
      *error = "unknown argument: " + member.key;
      return false;
    }
  }
  return true;
}

bool CopyString(const JsonValue& args, const char* key, JsonValue* command,
                bool required, std::string* error) {
  const JsonValue* value = args.Find(key);
  if (value == nullptr) {
    if (required) {
      *error = std::string("missing required string: ") + key;
      return false;
    }
    return true;
  }
  if (!value->IsString()) {
    *error = std::string("argument must be a string: ") + key;
    return false;
  }
  command->Set(key, *value);
  return true;
}

bool CopyInteger(const JsonValue& args, const char* key, JsonValue* command,
                 bool required, int64_t minimum, int64_t maximum,
                 std::string* error) {
  const JsonValue* value = args.Find(key);
  if (value == nullptr) {
    if (required) {
      *error = std::string("missing required integer: ") + key;
      return false;
    }
    return true;
  }
  if (!value->IsNumber()) {
    *error = std::string("argument must be an integer: ") + key;
    return false;
  }
  int64_t parsed = 0;
  if (!GetInt64(args, key, &parsed)) {
    *error = std::string("argument must be an integer: ") + key;
    return false;
  }
  if (parsed < minimum || parsed > maximum) {
    *error = std::string("argument is out of range: ") + key;
    return false;
  }
  command->Set(key, JsonValue(parsed));
  return true;
}

bool CopyBool(const JsonValue& args, const char* key, JsonValue* command,
              std::string* error) {
  const JsonValue* value = args.Find(key);
  if (value == nullptr) {
    return true;
  }
  if (!value->IsBool()) {
    *error = std::string("argument must be boolean: ") + key;
    return false;
  }
  command->Set(key, *value);
  return true;
}

bool CopyNumber(const JsonValue& args, const char* key, JsonValue* command,
                std::string* error) {
  const JsonValue* value = args.Find(key);
  if (value == nullptr) {
    return true;
  }
  if (!value->IsNumber() || !std::isfinite(value->number)) {
    *error = std::string("argument must be a finite number: ") + key;
    return false;
  }
  command->Set(key, *value);
  return true;
}

bool CopyValue(const JsonValue& args, const char* key, JsonValue* command,
               bool required, std::string* error) {
  const JsonValue* value = args.Find(key);
  if (value == nullptr) {
    if (required) {
      *error = std::string("missing required argument: ") + key;
      return false;
    }
    return true;
  }
  command->Set(key, *value);
  return true;
}

bool CopyObject(const JsonValue& args, const char* key, JsonValue* command,
                bool required, std::string* error) {
  const JsonValue* value = args.Find(key);
  if (value == nullptr) {
    if (required) {
      *error = std::string("missing required object: ") + key;
      return false;
    }
    return true;
  }
  if (!value->IsObject()) {
    *error = std::string("argument must be an object: ") + key;
    return false;
  }
  command->Set(key, *value);
  return true;
}

bool CopyStringArray(const JsonValue& args, const char* key, JsonValue* command,
                     std::string* error) {
  const JsonValue* value = args.Find(key);
  if (value == nullptr) {
    return true;
  }
  if (!value->IsArray()) {
    *error = std::string("argument must be a string array: ") + key;
    return false;
  }
  for (const JsonValue& item : value->array) {
    if (!item.IsString()) {
      *error = std::string("argument must be a string array: ") + key;
      return false;
    }
  }
  command->Set(key, *value);
  return true;
}

bool ContainsEnum(std::initializer_list<const char*> values,
                  std::string_view value) {
  for (const char* entry : values) {
    if (value == entry) {
      return true;
    }
  }
  return false;
}

class Server {
 public:
  Server(const ServerOptions& options, std::unique_ptr<DebugTransport> transport)
      : options_(options),
        transport_(std::move(transport)),
        limiter_(options.max_requests_per_second) {}

  int Run();

 private:
  void ReaderMain();
  void WorkerMain();
  void ProcessLoop();
  void BeginShutdown();
  void HandleInbound(Inbound inbound);
  void HandleRequest(const JsonValue& id, const std::string& method,
                     const JsonValue& params);
  void HandleNotification(const std::string& method,
                          const JsonValue& params);
  void HandleInitialize(const JsonValue& id, const JsonValue& params);
  void HandleToolsCall(const JsonValue& id, const JsonValue& params);
  void HandleResourcesRead(const JsonValue& id, const JsonValue& params);
  void HandleCompletion(WorkResult result);

  bool Emit(JsonValue message, const JsonValue& id);
  void EmitResult(const JsonValue& id, JsonValue result);
  void EmitError(const JsonValue& id, int code, std::string message,
                 JsonValue data);
  void EmitToolError(const JsonValue& id, const ToolSpec* tool,
                     std::string code, std::string message,
                     McpMode required_mode, const JsonValue& args,
                     std::chrono::steady_clock::time_point start);
  void EmitToolEnvelope(const JsonValue& id, JsonValue envelope, bool is_error);

  JsonValue BuildToolListResult() const;
  JsonValue BuildResourceListResult() const;
  JsonValue BuildResourceTemplateListResult() const;
  JsonValue BuildCapabilities(bool include_diagnostics,
                              const JsonValue* diagnostics) const;
  JsonValue BuildBundleIndex() const;
  bool FindBundle(std::string_view id, JsonValue* manifest) const;

  bool TakeoverActive() const;
  void AcquireFrameworkSession();
  void SnapshotFrameworkSession(bool* active, std::string* error_code,
                                std::string* error_message) const;
  std::string PrepareCommandForTransport(std::string command_json) const;
  bool ResolveToolCommand(const ToolSpec& tool, const JsonValue& args,
                          std::string* command_json, std::string* schema_ref,
                          uint32_t* timeout_ms, std::string* error);
  bool ResolveResourceWork(const std::string& uri, WorkItem* item,
                           std::string* local_error);
  bool HandleLocalResource(const JsonValue& id, const std::string& uri);

  JsonValue RedactAuditParams(const JsonValue& value, uint32_t depth,
                              std::string_view key) const;
  void WriteAudit(const std::string& tool, McpMode required_mode,
                  const JsonValue& params, const std::string& status,
                  const std::string& error_code,
                  std::chrono::steady_clock::time_point start,
                  const JsonValue& request_id);
  void WriteAuditForItem(const std::shared_ptr<WorkItem>& item,
                         const std::string& status,
                         const std::string& error_code);

  const ServerOptions& options_;
  std::unique_ptr<DebugTransport> transport_;
  PathGuard paths_;
  AuditWriter audit_;
  RateLimiter limiter_;

  std::thread reader_;
  std::thread worker_;
  std::mutex mutex_;
  std::condition_variable main_cv_;
  std::condition_variable worker_cv_;
  std::deque<Inbound> inbound_;
  std::deque<WorkResult> completions_;
  std::deque<std::shared_ptr<WorkItem>> work_queue_;
  std::unordered_map<std::string, std::shared_ptr<WorkItem>> inflight_;
  bool worker_ready_ = false;
  bool worker_ok_ = false;
  std::string worker_error_;
  bool stop_worker_ = false;
  bool stopping_ = false;
  bool input_closed_ = false;
  bool initialize_attempted_ = false;
  bool initialize_seen_ = false;
  bool initialized_ = false;
  std::string protocol_version_ = kLatestProtocolVersion;
  std::vector<BundleRecord> bundles_;
  mutable std::mutex framework_session_mutex_;
  bool framework_session_active_ = false;
  std::string framework_session_error_code_;
  std::string framework_session_error_message_;
  bool framework_session_initialized_ = false;
  uint64_t command_sequence_ = 0;
};

size_t ReadStdinBytes(char* buffer, size_t capacity) {
#if defined(_WIN32)
  const int fd = _fileno(stdin);
  if (fd < 0) {
    return 0;
  }
  const int count = _read(fd, buffer, static_cast<unsigned int>(capacity));
#else
  const ssize_t count = ::read(STDIN_FILENO, buffer, capacity);
#endif
  return count > 0 ? static_cast<size_t>(count) : 0;
}

void Server::ReaderMain() {
  std::string current;
  current.reserve(std::min<size_t>(options_.max_message_bytes, 4096));
  bool overflow = false;
  char chunk[4096];
  for (;;) {
    const size_t read = ReadStdinBytes(chunk, sizeof(chunk));
    if (read == 0) {
      break;
    }
    for (size_t index = 0; index < read; ++index) {
      const char character = chunk[index];
      if (character == '\n') {
        Inbound inbound;
        inbound.kind = overflow ? InboundKind::kOversize : InboundKind::kLine;
        if (!overflow && !current.empty() && current.back() == '\r') {
          current.pop_back();
        }
        inbound.text = overflow ? std::string() : current;
        current.clear();
        overflow = false;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          if (!stopping_) {
            inbound_.push_back(std::move(inbound));
          }
        }
        main_cv_.notify_one();
        continue;
      }
      if (overflow) {
        continue;
      }
      if (current.size() >= options_.max_message_bytes) {
        overflow = true;
        current.clear();
        continue;
      }
      current.push_back(character);
    }
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stopping_) {
      if (overflow) {
        Inbound inbound;
        inbound.kind = InboundKind::kOversize;
        inbound_.push_back(std::move(inbound));
      } else if (!current.empty()) {
        if (!current.empty() && current.back() == '\r') {
          current.pop_back();
        }
        Inbound inbound;
        inbound.kind = InboundKind::kLine;
        inbound.text = std::move(current);
        inbound_.push_back(std::move(inbound));
      }
      Inbound eof;
      eof.kind = InboundKind::kEof;
      inbound_.push_back(std::move(eof));
    }
  }
  main_cv_.notify_one();
}

void Server::AcquireFrameworkSession() {
  JsonValue command = CommandEnvelope("debug.session.acquire");
  command.Set("session_id", options_.session_id);
  command.Set("mode", ModeName(options_.mode));
  command.Set("lease_ms", JsonValue(600000));
  command.Set("internal", JsonValue(true));
  std::string response;
  std::string transport_error;
  bool active = false;
  std::string error_code = "session_lease_unavailable";
  std::string error_message = "session lease unavailable";
  if (!transport_->Execute(SerializeJson(command), options_.request_timeout_ms,
                           &response, &transport_error)) {
    active = false;
    error_message =
        transport_error.empty() ? "session lease request failed" : transport_error;
  } else {
    JsonValue document;
    std::string parse_error;
    if (!ParseJson(response, &document, &parse_error) || !document.IsObject()) {
      active = false;
      error_message = "session lease response is not valid JSON";
    } else {
      bool ok = false;
      GetBool(document, "ok", &ok);
      if (ok) {
        active = true;
        error_code.clear();
        error_message.clear();
      } else {
        const JsonValue* error_object = document.Find("error");
        if (error_object != nullptr && error_object->IsObject()) {
          std::string name;
          std::string message;
          GetString(*error_object, "name", &name);
          GetString(*error_object, "message", &message);
          if (!message.empty()) {
            error_message = message;
          }
          if (message.find("human takeover") != std::string::npos) {
            error_code = "human_takeover";
          } else if (message.find("session lease") != std::string::npos) {
            error_code = "session_lease_busy";
          } else {
            error_code = name.empty() ? "session_lease_unavailable" : name;
          }
        }
      }
    }
  }
  std::lock_guard<std::mutex> lock(framework_session_mutex_);
  framework_session_active_ = active;
  framework_session_error_code_ = error_code;
  framework_session_error_message_ = error_message;
}

void Server::SnapshotFrameworkSession(bool* active, std::string* error_code,
                                      std::string* error_message) const {
  std::lock_guard<std::mutex> lock(framework_session_mutex_);
  if (active != nullptr) *active = framework_session_active_;
  if (error_code != nullptr) *error_code = framework_session_error_code_;
  if (error_message != nullptr) *error_message = framework_session_error_message_;
}

std::string Server::PrepareCommandForTransport(std::string command_json) const {
  bool active = false;
  SnapshotFrameworkSession(&active, nullptr, nullptr);
  if (!active && !options_.strict_redaction) {
    return command_json;
  }
  JsonValue document;
  std::string parse_error;
  if (!ParseJson(command_json, &document, &parse_error) || !document.IsObject()) {
    return command_json;
  }
  if (active) {
    document.Set("session_id", JsonValue(options_.session_id));
  }
  if (options_.strict_redaction) {
    const JsonValue* command = document.Find("command");
    if (command != nullptr && command->IsString()) {
      if (command->string == "snapshot") {
        document.Set("redaction", JsonValue("strict"));
      } else if (command->string == "bundle.write") {
        document.Set("strict_redaction", JsonValue(true));
      }
    }
  }
  return SerializeJson(document);
}

void Server::WorkerMain() {
  std::string error;
  if (!transport_->Open(&error)) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      worker_ready_ = true;
      worker_ok_ = false;
      worker_error_ = error;
    }
    main_cv_.notify_one();
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    worker_ready_ = true;
    worker_ok_ = true;
  }
  main_cv_.notify_one();
  for (;;) {
    std::shared_ptr<WorkItem> item;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      worker_cv_.wait(lock, [this] {
        return stop_worker_ || !work_queue_.empty();
      });
      if (work_queue_.empty()) {
        if (stop_worker_) {
          break;
        }
        continue;
      }
      item = work_queue_.front();
      work_queue_.pop_front();
    }
    WorkResult result;
    result.item = item;
    if (!item->canceled.load()) {
      if (!framework_session_initialized_) {
        framework_session_initialized_ = true;
        AcquireFrameworkSession();
      }
      result.transport_ok = transport_->Execute(
          PrepareCommandForTransport(item->command_json), item->timeout_ms,
          &result.response, &result.error);
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      completions_.push_back(std::move(result));
    }
    main_cv_.notify_one();
  }
  transport_->Close();
}

int Server::Run() {
  std::string error;
  if (!paths_.Initialize(options_.artifact_root, &error)) {
    std::fprintf(stderr, "wenyi-mcp: %s\n", error.c_str());
    return 4;
  }
  if (!audit_.Open(options_.audit_path, &error)) {
    std::fprintf(stderr, "wenyi-mcp: %s\n", error.c_str());
    return 4;
  }
  worker_ = std::thread(&Server::WorkerMain, this);
  {
    std::unique_lock<std::mutex> lock(mutex_);
    main_cv_.wait(lock, [this] { return worker_ready_; });
    if (!worker_ok_) {
      const std::string worker_message = worker_error_;
      lock.unlock();
      std::fprintf(stderr, "wenyi-mcp: %s\n", worker_message.c_str());
      worker_.join();
      audit_.Close();
      return 4;
    }
  }
  reader_ = std::thread(&Server::ReaderMain, this);
  ProcessLoop();
  return 0;
}

void Server::ProcessLoop() {
  for (;;) {
    Inbound inbound;
    WorkResult completion;
    bool has_inbound = false;
    bool has_completion = false;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      main_cv_.wait(lock, [this] {
        return stopping_ || !completions_.empty() || !inbound_.empty() ||
               (input_closed_ && inflight_.empty());
      });
      if (!completions_.empty()) {
        completion = std::move(completions_.front());
        completions_.pop_front();
        has_completion = true;
      } else if (!inbound_.empty()) {
        inbound = std::move(inbound_.front());
        inbound_.pop_front();
        has_inbound = true;
      } else if (input_closed_ && inflight_.empty()) {
        break;
      }
    }
    if (has_completion) {
      HandleCompletion(std::move(completion));
    } else if (has_inbound) {
      HandleInbound(std::move(inbound));
    } else {
      break;
    }
  }
  BeginShutdown();
}

void Server::BeginShutdown() {
  std::vector<std::shared_ptr<WorkItem>> pending;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    stop_worker_ = true;
    work_queue_.clear();
    pending.reserve(inflight_.size());
    for (auto& entry : inflight_) {
      entry.second->canceled.store(true);
      pending.push_back(entry.second);
    }
    inflight_.clear();
  }
  for (const auto& item : pending) {
    if (item->audit_required && !item->audit_written) {
      WriteAuditForItem(item, "canceled", "server_shutdown");
    }
  }
  worker_cv_.notify_all();
  main_cv_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
  if (reader_.joinable()) {
    reader_.join();
  }
  audit_.Close();
}

void Server::HandleInbound(Inbound inbound) {
  if (inbound.kind == InboundKind::kOversize) {
    EmitError(JsonValue(nullptr), kInvalidRequest,
              "message exceeds max_message_bytes",
              Object({{"code", "message_too_large"},
                      {"limit_bytes", options_.max_message_bytes}}));
    return;
  }
  if (inbound.kind == InboundKind::kEof) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      input_closed_ = true;
    }
    main_cv_.notify_all();
    return;
  }
  if (inbound.text.empty()) {
    return;
  }
  JsonParseLimits limits;
  limits.max_bytes = options_.max_message_bytes;
  JsonValue request;
  std::string parse_error;
  if (!ParseJson(inbound.text, &request, &parse_error, limits)) {
    EmitError(JsonValue(nullptr), kParseError, "parse error",
              Object({{"detail", parse_error}}));
    return;
  }
  if (!request.IsObject()) {
    EmitError(JsonValue(nullptr), kInvalidRequest,
              "JSON-RPC message must be an object", JsonValue(nullptr));
    return;
  }
  const JsonValue* version = request.Find("jsonrpc");
  if (version == nullptr || !version->IsString() ||
      version->string != "2.0") {
    EmitError(JsonValue(nullptr), kInvalidRequest,
              "jsonrpc must be \"2.0\"", JsonValue(nullptr));
    return;
  }
  const JsonValue* method_value = request.Find("method");
  if (method_value == nullptr || !method_value->IsString() ||
      method_value->string.empty()) {
    EmitError(JsonValue(nullptr), kInvalidRequest, "method is required",
              JsonValue(nullptr));
    return;
  }
  const std::string method = method_value->string;
  const JsonValue* id = request.Find("id");
  if (id == nullptr) {
    const JsonValue* params = request.Find("params");
    static const JsonValue kEmptyObject = JsonValue::Object({});
    HandleNotification(method, params == nullptr || !params->IsObject()
                                   ? kEmptyObject
                                   : *params);
    return;
  }
  if (!IsValidId(*id)) {
    EmitError(JsonValue(nullptr), kInvalidRequest, "invalid request id",
              JsonValue(nullptr));
    return;
  }
  const JsonValue* params = request.Find("params");
  static const JsonValue kEmptyObject = JsonValue::Object({});
  if (params != nullptr && !params->IsObject() && method != "ping") {
    EmitError(*id, kInvalidParams, "params must be an object",
              JsonValue(nullptr));
    return;
  }
  const JsonValue& params_value =
      params != nullptr && params->IsObject() ? *params : kEmptyObject;
  JsonValue id_copy = *id;
  if (method == "initialize" && !initialize_attempted_) {
    HandleInitialize(id_copy, params_value);
    return;
  }
  if (!limiter_.Allow()) {
    EmitError(id_copy, kRateLimited, "rate limit exceeded",
              Object({{"code", "rate_limited"},
                      {"limit_per_second", options_.max_requests_per_second}}));
    return;
  }
  if (method == "initialize") {
    HandleInitialize(id_copy, params_value);
    return;
  }
  if (method == "ping") {
    EmitResult(id_copy, JsonValue::Object({}));
    return;
  }
  if (!initialized_) {
    EmitError(id_copy, kNotInitialized, "server is not initialized",
              Object({{"code", "not_initialized"}}));
    return;
  }
  HandleRequest(id_copy, method, params_value);
}

void Server::HandleNotification(const std::string& method,
                                const JsonValue& params) {
  if (method == "notifications/initialized") {
    if (initialize_seen_) {
      initialized_ = true;
    }
    return;
  }
  if (method == "notifications/cancelled") {
    const JsonValue* request_id = params.Find("requestId");
    if (request_id == nullptr || !IsValidId(*request_id)) {
      return;
    }
    const std::string key = IdKey(*request_id);
    std::shared_ptr<WorkItem> item;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto found = inflight_.find(key);
      if (found != inflight_.end()) {
        item = found->second;
        item->canceled.store(true);
      }
    }
    if (item != nullptr && item->audit_required && !item->audit_written) {
      WriteAuditForItem(item, "canceled", "cancelled");
    }
    return;
  }
  // Other notifications (progress, roots list changes, logging) are accepted
  // and ignored because this server exposes no such subscription capability.
}

void Server::HandleRequest(const JsonValue& id, const std::string& method,
                           const JsonValue& params) {
  if (method == "tools/list") {
    EmitResult(id, BuildToolListResult());
    return;
  }
  if (method == "tools/call") {
    HandleToolsCall(id, params);
    return;
  }
  if (method == "resources/list") {
    EmitResult(id, BuildResourceListResult());
    return;
  }
  if (method == "resources/templates/list") {
    EmitResult(id, BuildResourceTemplateListResult());
    return;
  }
  if (method == "resources/read") {
    HandleResourcesRead(id, params);
    return;
  }
  if (method == "prompts/list" || method == "prompts/get" ||
      method == "resources/subscribe" || method == "resources/unsubscribe") {
    EmitError(id, kMethodNotFound, "method not supported by this server",
              Object({{"code", "method_not_found"}, {"method", method}}));
    return;
  }
  EmitError(id, kMethodNotFound, "method not found",
            Object({{"code", "method_not_found"}, {"method", method}}));
}

void Server::HandleInitialize(const JsonValue& id, const JsonValue& params) {
  initialize_attempted_ = true;
  if (initialize_seen_) {
    EmitError(id, kInvalidRequest, "initialize may be sent only once",
              Object({{"code", "already_initialized"}}));
    return;
  }
  std::string requested;
  if (!GetString(params, "protocolVersion", &requested)) {
    EmitError(id, kInvalidParams, "protocolVersion is required",
              JsonValue(nullptr));
    return;
  }
  const JsonValue* capabilities = params.Find("capabilities");
  if (capabilities != nullptr && !capabilities->IsObject()) {
    EmitError(id, kInvalidParams, "capabilities must be an object",
              JsonValue(nullptr));
    return;
  }
  const JsonValue* client_info = params.Find("clientInfo");
  if (client_info != nullptr && !client_info->IsObject()) {
    EmitError(id, kInvalidParams, "clientInfo must be an object",
              JsonValue(nullptr));
    return;
  }
  bool supported = false;
  for (const char* version : kProtocolVersions) {
    if (requested == version) {
      supported = true;
      break;
    }
  }
  protocol_version_ = supported ? requested : kLatestProtocolVersion;
  initialize_seen_ = true;
  const bool takeover = TakeoverActive();
  std::string instructions =
      "Official optional wenyi MCP bridge over the diagnostics JSON command "
      "protocol. Local stdio only; no network listener. Effective mode: ";
  instructions += ModeName(options_.mode);
  instructions +=
      ". Observe is read-only; control adds cooperative debug/input actions; "
      "admin adds host artifact writes. Tools above the effective mode are "
      "denied explicitly. MCP is external tooling and is not part of any "
      "wenyi C ABI.";
  if (takeover) {
    instructions += " A human-takeover marker is active; control/admin tools "
                    "are denied until it is removed.";
  }
  JsonValue result = Object({
      {"protocolVersion", protocol_version_},
      {"capabilities",
       Object({{"tools", Object({{"listChanged", false}})},
               {"resources", Object({{"subscribe", false},
                                     {"listChanged", false}})}})},
      {"serverInfo",
       Object({{"name", kServerName}, {"version", kServerVersion}})},
      {"instructions", instructions},
  });
  EmitResult(id, result);
}

JsonValue Server::BuildToolListResult() const {
  const bool takeover = TakeoverActive();
  JsonValue tools;
  tools.type = JsonValue::Type::kArray;
  for (const ToolSpec& spec : Tools()) {
    const bool allowed =
        ModeAllows(options_.mode, spec.required_mode) &&
        (!takeover || spec.required_mode == McpMode::kObserve);
    std::string description = spec.description;
    description += " Required mode: ";
    description += ModeName(spec.required_mode);
    description += ".";
    JsonValue tool = Object({
        {"name", spec.name},
        {"title", spec.title},
        {"description", std::move(description)},
        {"inputSchema", spec.input_schema},
        {"annotations",
         Object({{"title", spec.title},
                 {"readOnlyHint", spec.read_only},
                 {"destructiveHint", spec.destructive},
                 {"idempotentHint", spec.idempotent},
                 {"openWorldHint", false}})},
        {"_meta",
         Object({{"wenyi/requiredMode", ModeName(spec.required_mode)},
                 {"wenyi/allowed", allowed},
                 {"wenyi/command", spec.command},
                 {"wenyi/schemaRef",
                  spec.command == "snapshot" ? "wenyi.core.snapshot.v1.schema.json"
                                             : spec.schema_ref}})},
    });
    tools.array.push_back(std::move(tool));
  }
  return Object({{"tools", std::move(tools)}});
}

JsonValue Server::BuildResourceListResult() const {
  JsonValue resources;
  resources.type = JsonValue::Type::kArray;
  for (const ResourceSpec& spec : StaticResources()) {
    resources.array.push_back(Object({
        {"uri", spec.uri},
        {"name", spec.name},
        {"title", spec.title},
        {"description", spec.description},
        {"mimeType", "application/json"},
        {"_meta", Object({{"wenyi/schemaRef", spec.schema_ref}})},
    }));
  }
  return Object({{"resources", std::move(resources)}});
}

JsonValue Server::BuildResourceTemplateListResult() const {
  JsonValue templates;
  templates.type = JsonValue::Type::kArray;
  for (const ResourceSpec& spec : ResourceTemplates()) {
    templates.array.push_back(Object({
        {"uriTemplate", spec.uri},
        {"name", spec.name},
        {"title", spec.title},
        {"description", spec.description},
        {"mimeType", "application/json"},
    }));
  }
  return Object({{"resourceTemplates", std::move(templates)}});
}

JsonValue Server::BuildCapabilities(bool include_diagnostics,
                                    const JsonValue* diagnostics) const {
  const bool takeover = TakeoverActive();
  JsonValue tools;
  tools.type = JsonValue::Type::kArray;
  for (const ToolSpec& spec : Tools()) {
    const bool allowed =
        ModeAllows(options_.mode, spec.required_mode) &&
        (!takeover || spec.required_mode == McpMode::kObserve);
    tools.array.push_back(Object({
        {"name", spec.name},
        {"required_mode", ModeName(spec.required_mode)},
        {"allowed", allowed},
        {"read_only", spec.read_only},
        {"schema_ref",
         spec.command == "snapshot" ? "wenyi.core.snapshot.v1.schema.json"
                                    : spec.schema_ref},
    }));
  }
  JsonValue resources;
  resources.type = JsonValue::Type::kArray;
  for (const ResourceSpec& spec : StaticResources()) {
    resources.array.push_back(JsonValue(spec.uri));
  }
  JsonValue transport = Object({
      {"type", "stdio"},
      {"network", false},
      {"opt_in", true},
      {"target", transport_->kind()},
#ifdef _WIN32
      {"platform", "windows"},
#else
      {"platform", "non-windows"},
#endif
  });
  JsonValue audit = Object({
      {"enabled", true},
      {"scope", "control-and-admin-tools"},
      {"params", "redacted"},
      {"path", "configured"},
  });
  JsonValue capability = Object({
      {"schema", "wenyi.mcp.capabilities"},
      {"schema_version", kMcpSchemaVersion},
      {"server",
       Object({{"name", kServerName}, {"version", kServerVersion}})},
      {"mcp",
       Object({{"protocol", protocol_version_},
               {"supported_versions",
                Array({JsonValue(kProtocolVersions[0]),
                       JsonValue(kProtocolVersions[1]),
                       JsonValue(kProtocolVersions[2]),
                       JsonValue(kProtocolVersions[3])})}})},
      {"mode", ModeName(options_.mode)},
      {"mode_index", static_cast<uint32_t>(options_.mode)},
      {"allowed_modes", Array({"observe", "control", "admin"})},
      {"session", Object({{"id", options_.session_id},
                          {"actor", options_.actor}})},
      {"transport", transport},
      {"audit", audit},
      {"redaction",
       Object({{"secure_text", "[redacted]"},
               {"annotated_secrets", "redacted"},
               {"strict_redaction", options_.strict_redaction},
               {"audit_params", "sensitive-keys-redacted"},
               {"paths", "artifact-relative-or-tokenized"}})},
      {"framework_session",
       [&]() {
         bool active = false;
         std::string error_code;
         std::string error_message;
         SnapshotFrameworkSession(&active, &error_code, &error_message);
         return Object({{"lease_active", active},
                        {"mode", ModeName(options_.mode)},
                        {"error_code", error_code},
                        {"error_message", error_message}});
       }()},
      {"takeover",
       Object({{"configured", !options_.takeover_file.empty()},
               {"active", takeover},
               {"policy", "control-admin-denied"}})},
      {"limits",
       Object({{"message_bytes", options_.max_message_bytes},
               {"response_bytes", options_.max_response_bytes},
               {"request_timeout_ms", options_.request_timeout_ms},
               {"wait_timeout_ms", options_.max_wait_ms},
               {"queue_depth", kMaxQueueDepth},
               {"requests_per_second",
                options_.max_requests_per_second}})},
      {"tools", std::move(tools)},
      {"resources", std::move(resources)},
      {"schema_ref", kMcpSchema},
  });
  if (include_diagnostics && diagnostics != nullptr) {
    capability.Set("diagnostics", *diagnostics);
  }
  return capability;
}

JsonValue Server::BuildBundleIndex() const {
  JsonValue items;
  items.type = JsonValue::Type::kArray;
  for (const BundleRecord& record : bundles_) {
    items.array.push_back(Object({{"id", record.id},
                                  {"uri", record.uri},
                                  {"manifest", record.manifest}}));
  }
  return Object({{"schema", "wenyi.mcp.bundles"},
                 {"schema_version", kMcpSchemaVersion},
                 {"count", bundles_.size()},
                 {"items", std::move(items)}});
}

bool Server::FindBundle(std::string_view id, JsonValue* manifest) const {
  for (const BundleRecord& record : bundles_) {
    if (record.id == id) {
      *manifest = record.manifest;
      return true;
    }
  }
  return false;
}

bool Server::TakeoverActive() const {
  if (options_.takeover_file.empty()) {
    return false;
  }
  std::error_code error;
  return std::filesystem::exists(options_.takeover_file, error) && !error;
}

JsonValue Server::RedactAuditParams(const JsonValue& value, uint32_t depth,
                                    std::string_view key) const {
  if (depth > 8) {
    return JsonValue("[depth-limit]");
  }
  const bool sensitive =
      key == "text" || key == "value" || key == "jsonl" ||
      key == "password" || key == "secret" || key == "candidates";
  if (sensitive) {
    if (value.IsString()) {
      return JsonValue("[redacted]");
    }
    if (value.IsArray() || value.IsObject()) {
      return JsonValue("[redacted]");
    }
    if (key != "value") {
      return JsonValue("[redacted]");
    }
  }
  if (value.IsArray()) {
    JsonValue result;
    result.type = JsonValue::Type::kArray;
    for (const JsonValue& item : value.array) {
      result.array.push_back(RedactAuditParams(item, depth + 1, key));
    }
    return result;
  }
  if (value.IsObject()) {
    JsonValue result;
    result.type = JsonValue::Type::kObject;
    for (const JsonMember& member : value.object) {
      result.object.push_back(
          JsonMember{member.key,
                     RedactAuditParams(member.value, depth + 1, member.key)});
    }
    return result;
  }
  if (value.IsString()) {
    if (value.string.size() > 512) {
      return JsonValue("[truncated:" +
                       std::to_string(value.string.size()) + " bytes]");
    }
    return JsonValue(paths_.Sanitize(value.string));
  }
  return value;
}

void Server::WriteAudit(const std::string& tool, McpMode required_mode,
                        const JsonValue& params, const std::string& status,
                        const std::string& error_code,
                        std::chrono::steady_clock::time_point start,
                        const JsonValue& request_id) {
  JsonValue record = Object({
      {"schema", "wenyi.mcp.audit"},
      {"schema_version", kMcpSchemaVersion},
      {"actor", options_.actor},
      {"session", options_.session_id},
      {"mode", ModeName(options_.mode)},
      {"tool", tool},
      {"required_mode", ModeName(required_mode)},
      {"params", params},
      {"status", status},
      {"duration_ms", ElapsedMs(start)},
  });
  if (!error_code.empty()) {
    record.Set("error_code", error_code);
  }
  if (!request_id.IsNull()) {
    record.Set("request_id", request_id);
  }
  paths_.SanitizeJson(&record);
  std::string error;
  if (!audit_.Write(std::move(record), &error)) {
    std::fprintf(stderr, "wenyi-mcp: audit: %s\n", error.c_str());
  }
}

void Server::WriteAuditForItem(const std::shared_ptr<WorkItem>& item,
                               const std::string& status,
                               const std::string& error_code) {
  if (!item->audit_required || item->audit_written) {
    return;
  }
  item->audit_written = true;
  WriteAudit(item->tool, item->required_mode, item->audit_params, status,
             error_code, item->started, item->mcp_id);
}

void Server::EmitToolEnvelope(const JsonValue& id, JsonValue envelope,
                              bool is_error) {
  std::string serialized = SerializeJson(envelope);
  const size_t budget =
      options_.max_response_bytes > 768 ? options_.max_response_bytes / 3 : 256;
  if (serialized.size() > budget) {
    const size_t original = serialized.size();
    const JsonValue* tool = envelope.Find("tool");
    const JsonValue* required = envelope.Find("required_mode");
    JsonValue error = Object({
        {"schema", "wenyi.mcp.tool_result"},
        {"schema_version", kMcpSchemaVersion},
        {"ok", false},
        {"tool", tool == nullptr ? JsonValue("") : *tool},
        {"mode", ModeName(options_.mode)},
        {"required_mode", required == nullptr ? JsonValue("observe") : *required},
        {"schema_ref", kMcpSchema},
        {"error",
         Object({{"code", "response_too_large"},
                 {"message", "response exceeds max_response_bytes"},
                 {"limit_bytes", options_.max_response_bytes},
                 {"actual_bytes", original}})},
    });
    serialized = SerializeJson(error);
    is_error = true;
    envelope = std::move(error);
  }
  JsonValue result = Object({
      {"content",
       Array({Object({{"type", "text"}, {"text", serialized}})})},
      {"structuredContent", envelope},
      {"isError", is_error},
  });
  EmitResult(id, std::move(result));
}

void Server::EmitToolError(const JsonValue& id, const ToolSpec* tool,
                           std::string code, std::string message,
                           McpMode required_mode, const JsonValue& args,
                           std::chrono::steady_clock::time_point start) {
  const std::string tool_name = tool == nullptr ? std::string() : tool->name;
  const std::string required = ModeName(required_mode);
  JsonValue envelope = Object({
      {"schema", "wenyi.mcp.tool_result"},
      {"schema_version", kMcpSchemaVersion},
      {"ok", false},
      {"tool", tool_name},
      {"mode", ModeName(options_.mode)},
      {"required_mode", required},
      {"schema_ref", tool == nullptr ? kMcpSchema : tool->schema_ref},
      {"error", Object({{"code", code},
                        {"message", std::move(message)},
                        {"mode", ModeName(options_.mode)},
                        {"required_mode", required}})},
  });
  if (tool != nullptr && tool->required_mode != McpMode::kObserve) {
    const bool denied = code == "permission_denied" || code == "human_takeover";
    WriteAudit(tool_name, tool->required_mode,
               RedactAuditParams(args, 0, ""), denied ? "denied" : "error",
               code, start, id);
  }
  EmitToolEnvelope(id, std::move(envelope), true);
}

bool Server::ResolveToolCommand(const ToolSpec& tool, const JsonValue& args,
                                std::string* command_json,
                                std::string* schema_ref, uint32_t* timeout_ms,
                                std::string* error) {
  const std::string& name = tool.name;
  *schema_ref = tool.schema_ref;
  *timeout_ms = options_.request_timeout_ms;
  if (name == "wenyi.snapshot") {
    if (!CheckAllowedKeys(args, {"kind", "category"}, error)) {
      return false;
    }
    std::string kind = "core";
    const JsonValue* kind_value = args.Find("kind");
    if (kind_value != nullptr) {
      if (!kind_value->IsString() ||
          (kind_value->string != "core" && kind_value->string != "runtime")) {
        *error = "kind must be core or runtime";
        return false;
      }
      kind = kind_value->string;
    }
    std::string category;
    if (!GetString(args, "category", &category) || category.empty()) {
      *error = "category is required";
      return false;
    }
    if ((kind == "core" && !IsCoreCategory(category)) ||
        (kind == "runtime" && !IsRuntimeCategory(category))) {
      *error = "unknown category for the selected kind";
      return false;
    }
    JsonValue command = CommandEnvelope("snapshot");
    command.Set("kind", kind);
    command.Set("category", category);
    *command_json = SerializeJson(command);
    *schema_ref = SchemaRefForSnapshot(kind);
    return true;
  }
  if (name == "wenyi.info") {
    if (!CheckAllowedKeys(args, {}, error)) {
      return false;
    }
    *command_json = SerializeJson(CommandEnvelope("info"));
    return true;
  }
  if (name == "wenyi.automation.query") {
    if (!CheckAllowedKeys(args, {"automation_id", "role", "name", "limit"},
                          error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("automation.query");
    if (!CopyString(args, "automation_id", &command, false, error) ||
        !CopyString(args, "role", &command, false, error) ||
        !CopyString(args, "name", &command, false, error) ||
        !CopyInteger(args, "limit", &command, false, 0, 1024, error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.automation.invoke") {
    if (!CheckAllowedKeys(args, {"automation_id", "action", "value"}, error)) {
      return false;
    }
    std::string automation_id;
    if (!GetString(args, "automation_id", &automation_id) ||
        automation_id.empty()) {
      *error = "automation_id is required";
      return false;
    }
    const JsonValue* action = args.Find("action");
    if (action == nullptr ||
        (!action->IsString() && !action->IsNumber())) {
      *error = "action must be a string or number";
      return false;
    }
    JsonValue command = CommandEnvelope("automation.invoke");
    command.Set("automation_id", automation_id);
    command.Set("action", *action);
    if (!CopyValue(args, "value", &command, false, error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.debug.state") {
    if (!CheckAllowedKeys(args, {}, error)) {
      return false;
    }
    *command_json = SerializeJson(CommandEnvelope("debug.state"));
    return true;
  }
  if (name == "wenyi.debug.pause") {
    if (!CheckAllowedKeys(args, {"pause"}, error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("debug.pause");
    const JsonValue* pause = args.Find("pause");
    if (pause != nullptr) {
      if (!pause->IsObject()) {
        *error = "pause must be an object";
        return false;
      }
      if (!CheckAllowedKeys(*pause, {"domain", "id", "key", "target"},
                            error)) {
        return false;
      }
      JsonValue normalized;
      normalized.type = JsonValue::Type::kObject;
      const JsonValue* domain = pause->Find("domain");
      if (domain != nullptr) {
        if (!domain->IsString() ||
            !ContainsEnum({"component", "page", "route", "window", "state",
                           "message", "task"},
                          domain->string)) {
          *error = "unknown pause domain";
          return false;
        }
        normalized.Set("domain", *domain);
      }
      const JsonValue* id_value = pause->Find("id");
      const JsonValue* target_value = pause->Find("target");
      if (id_value != nullptr && target_value != nullptr) {
        *error = "provide pause.id or pause.target, not both";
        return false;
      }
      const char* id_key = id_value != nullptr ? "id" : "target";
      if (id_value == nullptr) {
        id_value = target_value;
      }
      if (id_value != nullptr) {
        int64_t parsed = 0;
        if (!id_value->IsNumber() || !GetInt64(*pause, id_key, &parsed) ||
            parsed < 0) {
          *error = "pause id must be a non-negative integer";
          return false;
        }
        normalized.Set("id", JsonValue(parsed));
      }
      if (!CopyInteger(*pause, "key", &normalized, false, 0,
                       std::numeric_limits<int64_t>::max(), error)) {
        return false;
      }
      command.Set("pause", std::move(normalized));
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.debug.resume") {
    if (!CheckAllowedKeys(args, {}, error)) {
      return false;
    }
    *command_json = SerializeJson(CommandEnvelope("debug.resume"));
    return true;
  }
  if (name == "wenyi.debug.step") {
    if (!CheckAllowedKeys(args, {"kind"}, error)) {
      return false;
    }
    std::string kind = "frame";
    const JsonValue* kind_value = args.Find("kind");
    if (kind_value != nullptr) {
      if (!kind_value->IsString()) {
        *error = "kind must be a string";
        return false;
      }
      kind = kind_value->string;
    }
    if (!ContainsEnum({"frame", "event", "message", "task",
                       "task_completion"},
                      kind)) {
      *error = "unknown step kind";
      return false;
    }
    JsonValue command = CommandEnvelope("debug.step");
    command.Set("kind", kind);
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.breakpoint.add") {
    if (!CheckAllowedKeys(args, {"domain", "target", "key", "enabled",
                                 "condition"},
                          error)) {
      return false;
    }
    std::string domain;
    if (!GetString(args, "domain", &domain) ||
        !ContainsEnum({"component", "page", "route", "window", "state",
                       "message", "task"},
                      domain)) {
      *error = "domain is required and must be a breakpoint domain";
      return false;
    }
    JsonValue command = CommandEnvelope("debug.breakpoint.add");
    command.Set("domain", domain);
    if (!CopyInteger(args, "target", &command, true, 0,
                     std::numeric_limits<int64_t>::max(), error) ||
        !CopyInteger(args, "key", &command, false, 0,
                     std::numeric_limits<int64_t>::max(), error) ||
        !CopyBool(args, "enabled", &command, error) ||
        !CopyObject(args, "condition", &command, false, error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.breakpoint.remove") {
    if (!CheckAllowedKeys(args, {"target"}, error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("debug.breakpoint.remove");
    if (!CopyInteger(args, "target", &command, true, 0,
                     std::numeric_limits<int64_t>::max(), error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.breakpoint.clear" || name == "wenyi.breakpoint.list" ||
      name == "wenyi.watch.clear" || name == "wenyi.watch.list" ||
      name == "wenyi.replay.state") {
    if (!CheckAllowedKeys(args, {}, error)) {
      return false;
    }
    std::string command_name = "debug.breakpoint.clear";
    if (name == "wenyi.breakpoint.list") {
      command_name = "debug.breakpoint.list";
    } else if (name == "wenyi.watch.clear") {
      command_name = "debug.watch.clear";
    } else if (name == "wenyi.watch.list") {
      command_name = "debug.watch.list";
    } else if (name == "wenyi.replay.state") {
      command_name = "replay.state";
    }
    *command_json = SerializeJson(CommandEnvelope(command_name));
    return true;
  }
  if (name == "wenyi.watch.add") {
    if (!CheckAllowedKeys(args, {"label", "condition", "enabled"}, error)) {
      return false;
    }
    std::string label;
    if (!GetString(args, "label", &label) || label.empty()) {
      *error = "label is required";
      return false;
    }
    JsonValue command = CommandEnvelope("debug.watch.add");
    command.Set("label", label);
    if (!CopyObject(args, "condition", &command, true, error) ||
        !CopyBool(args, "enabled", &command, error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.watch.remove") {
    if (!CheckAllowedKeys(args, {"target"}, error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("debug.watch.remove");
    if (!CopyInteger(args, "target", &command, true, 0,
                     std::numeric_limits<int64_t>::max(), error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.wait") {
    if (!CheckAllowedKeys(args, {"condition", "timeout_ms"}, error)) {
      return false;
    }
    std::string condition;
    if (!GetString(args, "condition", &condition) ||
        !ContainsEnum({"settled", "layout", "paint", "transaction", "route",
                       "messages", "tasks"},
                      condition)) {
      *error = "unknown wait condition";
      return false;
    }
    int64_t wait_ms = static_cast<int64_t>(options_.max_wait_ms);
    const JsonValue* timeout = args.Find("timeout_ms");
    if (timeout != nullptr) {
      if (!GetInt64(args, "timeout_ms", &wait_ms) || wait_ms < 0 ||
          wait_ms > static_cast<int64_t>(options_.max_wait_ms)) {
        *error = "timeout_ms exceeds the server wait bound";
        return false;
      }
    }
    JsonValue command = CommandEnvelope("wait");
    command.Set("condition", condition);
    command.Set("timeout_ms", wait_ms);
    *command_json = SerializeJson(command);
    const uint64_t wait_bound = std::min<uint64_t>(
        static_cast<uint64_t>(wait_ms) + 2000u, 180000u);
    *timeout_ms = std::max(
        options_.request_timeout_ms, static_cast<uint32_t>(wait_bound));
    return true;
  }
  if (name == "wenyi.inject") {
    if (!CheckAllowedKeys(
            args,
            {"kind", "event", "type", "x", "y", "dx", "dy", "button", "key",
             "modifiers", "text", "selection_start", "selection_end",
             "composition_start", "composition_end", "paths", "candidates",
             "selected_candidate"},
            error)) {
      return false;
    }
    std::string kind;
    if (!GetString(args, "kind", &kind) || kind.empty()) {
      *error = "kind is required";
      return false;
    }
    std::string command_name;
    if (kind == "pointer") {
      command_name = "input.pointer";
    } else if (kind == "drag") {
      command_name = "input.drag";
    } else if (kind == "key") {
      command_name = "input.key";
    } else if (kind == "text") {
      command_name = "input.text";
    } else if (kind == "text_editing") {
      command_name = "input.text_editing";
    } else if (kind == "wheel") {
      command_name = "input.wheel";
    } else if (kind == "file_drop") {
      command_name = "input.file_drop";
    } else if (kind == "text_candidates") {
      command_name = "input.text_candidates";
    } else {
      *error = "unknown inject kind";
      return false;
    }
    JsonValue command = CommandEnvelope(command_name);
    if (kind == "pointer" || kind == "drag" || kind == "key") {
      if (!CopyString(args, "event", &command, false, error) ||
          !CopyInteger(args, "type", &command, false, 0,
                       std::numeric_limits<int64_t>::max(), error)) {
        return false;
      }
      if (args.Find("event") == nullptr && args.Find("type") == nullptr) {
        *error = "event or type is required";
        return false;
      }
      if (kind == "key") {
        if (!CopyInteger(args, "key", &command, false, 0,
                         std::numeric_limits<int64_t>::max(), error) ||
            !CopyInteger(args, "modifiers", &command, false, 0,
                         std::numeric_limits<uint32_t>::max(), error)) {
          return false;
        }
      } else {
        if (!CopyNumber(args, "x", &command, error) ||
            !CopyNumber(args, "y", &command, error) ||
            !CopyInteger(args, "button", &command, false, 0, 255, error)) {
          return false;
        }
      }
    } else if (kind == "text") {
      if (!CopyString(args, "text", &command, false, error)) {
        return false;
      }
    } else if (kind == "text_editing") {
      if (!CopyString(args, "text", &command, false, error) ||
          !CopyInteger(args, "selection_start", &command, false, 0,
                       std::numeric_limits<int64_t>::max(), error) ||
          !CopyInteger(args, "selection_end", &command, false, 0,
                       std::numeric_limits<int64_t>::max(), error) ||
          !CopyInteger(args, "composition_start", &command, false, 0,
                       std::numeric_limits<int64_t>::max(), error) ||
          !CopyInteger(args, "composition_end", &command, false, 0,
                       std::numeric_limits<int64_t>::max(), error)) {
        return false;
      }
    } else if (kind == "wheel") {
      if (!CopyNumber(args, "x", &command, error) ||
          !CopyNumber(args, "y", &command, error) ||
          !CopyNumber(args, "dx", &command, error) ||
          !CopyNumber(args, "dy", &command, error) ||
          !CopyInteger(args, "modifiers", &command, false, 0,
                       std::numeric_limits<uint32_t>::max(), error)) {
        return false;
      }
    } else if (kind == "file_drop") {
      const JsonValue* paths = args.Find("paths");
      if (paths != nullptr) {
        if (!paths->IsArray()) {
          *error = "paths must be a string array";
          return false;
        }
        JsonValue resolved;
        resolved.type = JsonValue::Type::kArray;
        for (const JsonValue& path : paths->array) {
          if (!path.IsString()) {
            *error = "paths must be a string array";
            return false;
          }
          std::string absolute;
          std::string normalized;
          if (!paths_.ResolveFile(path.string, false, &absolute, &normalized,
                                  error)) {
            return false;
          }
          resolved.array.push_back(JsonValue(absolute));
        }
        command.Set("paths", std::move(resolved));
      }
      if (!CopyString(args, "text", &command, false, error) ||
          !CopyNumber(args, "x", &command, error) ||
          !CopyNumber(args, "y", &command, error)) {
        return false;
      }
    } else if (kind == "text_candidates") {
      if (!CopyStringArray(args, "candidates", &command, error) ||
          !CopyInteger(args, "selected_candidate", &command, false, 0,
                       std::numeric_limits<int64_t>::max(), error)) {
        return false;
      }
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.replay.run") {
    if (!CheckAllowedKeys(args, {"jsonl", "path"}, error)) {
      return false;
    }
    const JsonValue* jsonl = args.Find("jsonl");
    const JsonValue* path = args.Find("path");
    if ((jsonl == nullptr) == (path == nullptr)) {
      *error = "provide exactly one of jsonl or path";
      return false;
    }
    JsonValue command = CommandEnvelope("replay.run");
    if (jsonl != nullptr) {
      if (!jsonl->IsString()) {
        *error = "jsonl must be a string";
        return false;
      }
      command.Set("jsonl", *jsonl);
    } else {
      if (!path->IsString()) {
        *error = "path must be a string";
        return false;
      }
      std::string absolute;
      std::string normalized;
      if (!paths_.ResolveFile(path->string, false, &absolute, &normalized,
                              error)) {
        return false;
      }
      command.Set("path", absolute);
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.diff") {
    if (!CheckAllowedKeys(args, {"before", "after", "ignore"}, error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("diff");
    if (!CopyValue(args, "before", &command, true, error) ||
        !CopyValue(args, "after", &command, true, error) ||
        !CopyStringArray(args, "ignore", &command, error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.image.diff") {
    if (!CheckAllowedKeys(args, {"before_path", "after_path", "tolerance"},
                          error)) {
      return false;
    }
    std::string before_path;
    std::string after_path;
    if (!GetString(args, "before_path", &before_path) ||
        !GetString(args, "after_path", &after_path)) {
      *error = "before_path and after_path are required";
      return false;
    }
    std::string before_absolute;
    std::string after_absolute;
    std::string normalized;
    if (!paths_.ResolveFile(before_path, false, &before_absolute, &normalized,
                            error) ||
        !paths_.ResolveFile(after_path, false, &after_absolute, &normalized,
                            error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("image.diff");
    command.Set("before_path", before_absolute);
    command.Set("after_path", after_absolute);
    if (!CopyInteger(args, "tolerance", &command, false, 0, 255, error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.capture") {
    if (!CheckAllowedKeys(args, {"path"}, error)) {
      return false;
    }
    std::string path;
    if (!GetString(args, "path", &path)) {
      *error = "path is required";
      return false;
    }
    std::string absolute;
    std::string normalized;
    if (!paths_.ResolveFile(path, true, &absolute, &normalized, error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("capture");
    command.Set("path", absolute);
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.bundle") {
    if (!CheckAllowedKeys(args, {"path", "capture"}, error)) {
      return false;
    }
    std::string path;
    if (!GetString(args, "path", &path)) {
      *error = "path is required";
      return false;
    }
    std::string absolute;
    std::string normalized;
    if (!paths_.ResolveDirectory(path, &absolute, &normalized, error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("bundle.write");
    command.Set("path", absolute);
    if (!CopyBool(args, "capture", &command, error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.replay.record.start") {
    if (!CheckAllowedKeys(args, {"path"}, error)) {
      return false;
    }
    std::string path;
    if (!GetString(args, "path", &path)) {
      *error = "path is required";
      return false;
    }
    std::string absolute;
    std::string normalized;
    if (!paths_.ResolveFile(path, true, &absolute, &normalized, error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("replay.record.start");
    command.Set("path", absolute);
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.replay.record.stop") {
    if (!CheckAllowedKeys(args, {}, error)) {
      return false;
    }
    *command_json = SerializeJson(CommandEnvelope("replay.record.stop"));
    return true;
  }
  if (name == "wenyi.stack") {
    if (!CheckAllowedKeys(args, {"max_frames"}, error)) {
      return false;
    }
    JsonValue command = CommandEnvelope("stack");
    if (!CopyInteger(args, "max_frames", &command, false, 1, 128, error)) {
      return false;
    }
    *command_json = SerializeJson(command);
    return true;
  }
  if (name == "wenyi.error.context") {
    if (!CheckAllowedKeys(args, {}, error)) {
      return false;
    }
    *command_json = SerializeJson(CommandEnvelope("error.context"));
    return true;
  }
  *error = "tool has no command mapping";
  return false;
}

bool Server::ResolveResourceWork(const std::string& uri, WorkItem* item,
                                 std::string* local_error) {
  item->resource_uri = uri;
  item->required_mode = McpMode::kObserve;
  if (uri == "wenyi://session/environment") {
    item->resource_kind = ResourceKind::kEnvironment;
    item->command_json = SerializeJson(CommandEnvelope("info"));
    item->schema_ref = "wenyi.debug.v1.schema.json";
    return true;
  }
  if (uri == "wenyi://session/capabilities") {
    item->resource_kind = ResourceKind::kCapabilities;
    item->command_json = SerializeJson(CommandEnvelope("info"));
    item->schema_ref = kMcpSchema;
    return true;
  }
  if (uri == "wenyi://session/inspector") {
    item->resource_kind = ResourceKind::kInspector;
    item->command_json = SerializeJson(CommandEnvelope("debug.state"));
    item->schema_ref = "wenyi.debug.v1.schema.json";
    return true;
  }
  if (uri.rfind("wenyi://core/", 0) == 0) {
    const std::string category = uri.substr(std::strlen("wenyi://core/"));
    if (!IsCoreCategory(category)) {
      *local_error = "unknown core category";
      return false;
    }
    JsonValue command = CommandEnvelope("snapshot");
    command.Set("kind", "core");
    command.Set("category", category);
    item->resource_kind = ResourceKind::kCore;
    item->command_json = SerializeJson(command);
    item->schema_ref = "wenyi.core.snapshot.v1.schema.json";
    return true;
  }
  if (uri.rfind("wenyi://runtime/", 0) == 0) {
    const std::string category = uri.substr(std::strlen("wenyi://runtime/"));
    if (!IsRuntimeCategory(category)) {
      *local_error = "unknown runtime category";
      return false;
    }
    JsonValue command = CommandEnvelope("snapshot");
    command.Set("kind", "runtime");
    command.Set("category", category);
    item->resource_kind = ResourceKind::kRuntime;
    item->command_json = SerializeJson(command);
    item->schema_ref = "wenyi.runtime.snapshot.v1.schema.json";
    return true;
  }
  *local_error = "unknown resource";
  return false;
}

bool Server::HandleLocalResource(const JsonValue& id, const std::string& uri) {
  if (uri == "wenyi://schemas/index") {
    JsonValue items;
    items.type = JsonValue::Type::kArray;
    for (const std::string& file : SchemaFiles()) {
      items.array.push_back(Object({{"name", file},
                                    {"uri", "wenyi://schemas/" + file},
                                    {"schema_ref", kMcpSchema}}));
    }
    JsonValue data = Object({{"schema", "wenyi.mcp.schemas"},
                             {"schema_version", kMcpSchemaVersion},
                             {"items", std::move(items)}});
    JsonValue envelope = Object({{"schema", "wenyi.mcp.resource"},
                                 {"schema_version", kMcpSchemaVersion},
                                 {"ok", true},
                                 {"uri", uri},
                                 {"mode", ModeName(options_.mode)},
                                 {"schema_ref", kMcpSchema},
                                 {"data", std::move(data)}});
    paths_.SanitizeJson(&envelope);
    EmitResult(
        id, Object({{"contents",
                     Array({Object({{"uri", uri},
                                    {"mimeType", "application/json"},
                                    {"text", SerializeJson(envelope)}})})}}));
    return true;
  }
  if (uri.rfind("wenyi://schemas/", 0) == 0) {
    const std::string file = uri.substr(std::strlen("wenyi://schemas/"));
    if (!IsSchemaFile(file)) {
      EmitError(id, kInvalidParams, "unknown schema resource",
                Object({{"code", "unknown_resource"}, {"uri", uri}}));
      return true;
    }
    bool ok = false;
    const std::string text =
        ReadFileText(options_.schema_dir / file, kMaxSchemaBytes, &ok);
    if (!ok) {
      EmitError(id, kCommandFailed, "schema file is unavailable",
                Object({{"code", "schema_unavailable"}, {"uri", uri}}));
      return true;
    }
    JsonValue schema;
    std::string parse_error;
    JsonParseLimits limits;
    limits.max_bytes = kMaxSchemaBytes;
    if (!ParseJson(text, &schema, &parse_error, limits)) {
      EmitError(id, kInternalError, "schema file is not valid JSON",
                Object({{"code", "schema_invalid"},
                        {"uri", uri},
                        {"detail", parse_error}}));
      return true;
    }
    JsonValue envelope = Object({{"schema", "wenyi.mcp.resource"},
                                 {"schema_version", kMcpSchemaVersion},
                                 {"ok", true},
                                 {"uri", uri},
                                 {"mode", ModeName(options_.mode)},
                                 {"schema_ref", kMcpSchema},
                                 {"data", std::move(schema)}});
    paths_.SanitizeJson(&envelope);
    const std::string serialized = SerializeJson(envelope);
    if (serialized.size() + 512 > options_.max_response_bytes) {
      EmitError(id, kResponseTooLarge, "resource exceeds max_response_bytes",
                Object({{"code", "response_too_large"},
                        {"limit_bytes", options_.max_response_bytes},
                        {"actual_bytes", serialized.size()}}));
      return true;
    }
    EmitResult(
        id, Object({{"contents",
                     Array({Object({{"uri", uri},
                                    {"mimeType", "application/json"},
                                    {"text", serialized}})})}}));
    return true;
  }
  if (uri == "wenyi://session/bundles") {
    JsonValue data = BuildBundleIndex();
    JsonValue envelope = Object({{"schema", "wenyi.mcp.resource"},
                                 {"schema_version", kMcpSchemaVersion},
                                 {"ok", true},
                                 {"uri", uri},
                                 {"mode", ModeName(options_.mode)},
                                 {"schema_ref", kMcpSchema},
                                 {"data", std::move(data)}});
    paths_.SanitizeJson(&envelope);
    EmitResult(
        id, Object({{"contents",
                     Array({Object({{"uri", uri},
                                    {"mimeType", "application/json"},
                                    {"text", SerializeJson(envelope)}})})}}));
    return true;
  }
  if (uri.rfind("wenyi://session/bundles/", 0) == 0) {
    const std::string bundle_id =
        uri.substr(std::strlen("wenyi://session/bundles/"));
    JsonValue manifest;
    if (!FindBundle(bundle_id, &manifest)) {
      EmitError(id, kInvalidParams, "unknown bundle resource",
                Object({{"code", "unknown_resource"}, {"uri", uri}}));
      return true;
    }
    JsonValue envelope = Object({{"schema", "wenyi.mcp.resource"},
                                 {"schema_version", kMcpSchemaVersion},
                                 {"ok", true},
                                 {"uri", uri},
                                 {"mode", ModeName(options_.mode)},
                                 {"schema_ref", "wenyi.bundle.v1.schema.json"},
                                 {"data", std::move(manifest)}});
    paths_.SanitizeJson(&envelope);
    EmitResult(
        id, Object({{"contents",
                     Array({Object({{"uri", uri},
                                    {"mimeType", "application/json"},
                                    {"text", SerializeJson(envelope)}})})}}));
    return true;
  }
  return false;
}

void Server::HandleToolsCall(const JsonValue& id, const JsonValue& params) {
  std::string name;
  if (!GetString(params, "name", &name) || name.empty()) {
    EmitError(id, kInvalidParams, "tool name is required", JsonValue(nullptr));
    return;
  }
  const JsonValue* arguments = params.Find("arguments");
  static const JsonValue kEmptyObject = JsonValue::Object({});
  const JsonValue& args =
      arguments == nullptr || !arguments->IsObject() ? kEmptyObject
                                                      : *arguments;
  if (arguments != nullptr && !arguments->IsObject()) {
    EmitError(id, kInvalidParams, "tool arguments must be an object",
              JsonValue(nullptr));
    return;
  }
  const ToolSpec* tool = FindTool(name);
  if (tool == nullptr) {
    EmitError(id, kInvalidParams, "unknown tool",
              Object({{"code", "unknown_tool"}, {"tool", name}}));
    return;
  }
  const auto start = std::chrono::steady_clock::now();
  if (!ModeAllows(options_.mode, tool->required_mode)) {
    EmitToolError(id, tool, "permission_denied",
                  "tool requires " +
                      std::string(ModeName(tool->required_mode)) +
                      " mode; server mode is " +
                      std::string(ModeName(options_.mode)),
                  tool->required_mode, args, start);
    return;
  }
  if (tool->required_mode != McpMode::kObserve && TakeoverActive()) {
    EmitToolError(id, tool, "human_takeover",
                  "human-takeover marker is active; control/admin tools are "
                  "denied",
                  tool->required_mode, args, start);
    return;
  }
  bool framework_active = false;
  std::string framework_error_code;
  std::string framework_error_message;
  SnapshotFrameworkSession(&framework_active, &framework_error_code,
                           &framework_error_message);
  if (tool->required_mode != McpMode::kObserve &&
      !framework_error_code.empty()) {
    EmitToolError(id, tool, framework_error_code, framework_error_message,
                  tool->required_mode, args, start);
    return;
  }
  std::string command_json;
  std::string schema_ref;
  uint32_t timeout_ms = options_.request_timeout_ms;
  std::string error;
  if (!ResolveToolCommand(*tool, args, &command_json, &schema_ref,
                          &timeout_ms, &error)) {
    EmitToolError(id, tool, "invalid_arguments", std::move(error),
                  tool->required_mode, args, start);
    return;
  }
  auto item = std::make_shared<WorkItem>();
  item->kind = WorkKind::kTool;
  item->mcp_id = id;
  item->id_key = IdKey(id);
  item->tool = tool->name;
  item->command_name = tool->command;
  item->required_mode = tool->required_mode;
  item->audit_required = tool->required_mode != McpMode::kObserve;
  item->audit_params = RedactAuditParams(args, 0, "");
  item->command_json = std::move(command_json);
  item->schema_ref = std::move(schema_ref);
  item->timeout_ms = timeout_ms;
  item->started = start;
  bool duplicate = false;
  bool queue_full = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (inflight_.find(item->id_key) != inflight_.end()) {
      duplicate = true;
    } else {
      inflight_[item->id_key] = item;
      if (work_queue_.size() >= kMaxQueueDepth) {
        inflight_.erase(item->id_key);
        queue_full = true;
      } else {
        work_queue_.push_back(item);
        command_sequence_++;
      }
    }
  }
  if (duplicate) {
    EmitToolError(id, tool, "duplicate_request_id",
                  "request id is already in flight", tool->required_mode,
                  args, start);
    return;
  }
  if (queue_full) {
    EmitToolError(id, tool, "queue_full",
                  "server work queue is full", tool->required_mode, args,
                  start);
    return;
  }
  worker_cv_.notify_one();
}

void Server::HandleResourcesRead(const JsonValue& id, const JsonValue& params) {
  std::string uri;
  if (!GetString(params, "uri", &uri) || uri.empty()) {
    EmitError(id, kInvalidParams, "resource uri is required",
              JsonValue(nullptr));
    return;
  }
  if (HandleLocalResource(id, uri)) {
    return;
  }
  auto work = std::make_shared<WorkItem>();
  work->kind = WorkKind::kResource;
  work->mcp_id = id;
  work->id_key = IdKey(id);
  work->tool = "resources/read";
  work->required_mode = McpMode::kObserve;
  std::string error;
  if (!ResolveResourceWork(uri, work.get(), &error)) {
    EmitError(id, kInvalidParams, error,
              Object({{"code", "unknown_resource"}, {"uri", uri}}));
    return;
  }
  work->started = std::chrono::steady_clock::now();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (inflight_.find(work->id_key) != inflight_.end()) {
      EmitError(id, kInvalidRequest, "request id is already in flight",
                JsonValue(nullptr));
      return;
    }
    if (work_queue_.size() >= kMaxQueueDepth) {
      EmitError(id, kRateLimited, "server work queue is full",
                Object({{"code", "queue_full"}}));
      return;
    }
    inflight_[work->id_key] = work;
    work_queue_.push_back(work);
  }
  worker_cv_.notify_one();
}

void Server::HandleCompletion(WorkResult result) {
  const std::shared_ptr<WorkItem>& item = result.item;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    inflight_.erase(item->id_key);
  }
  if (item->canceled.load()) {
    if (item->kind == WorkKind::kTool && item->audit_required &&
        !item->audit_written) {
      WriteAuditForItem(item, "canceled", "cancelled");
    }
    return;
  }
  if (!result.transport_ok || result.response.empty()) {
    const std::string error = result.error.empty() ? "transport failed"
                                                   : result.error;
    if (item->kind == WorkKind::kTool) {
      const ToolSpec* tool = FindTool(item->tool);
      EmitToolError(item->mcp_id, tool, "transport_error", error,
                    item->required_mode, item->audit_params, item->started);
    } else {
      EmitError(item->mcp_id, kCommandFailed, "diagnostic command failed",
                Object({{"code", "transport_error"},
                        {"uri", item->resource_uri},
                        {"detail", paths_.Sanitize(error)}}));
    }
    return;
  }
  if (result.response.size() > options_.max_response_bytes) {
    if (item->kind == WorkKind::kTool) {
      const ToolSpec* tool = FindTool(item->tool);
      EmitToolError(item->mcp_id, tool, "response_too_large",
                    "response exceeds max_response_bytes",
                    item->required_mode, item->audit_params, item->started);
    } else {
      EmitError(item->mcp_id, kResponseTooLarge,
                "response exceeds max_response_bytes",
                Object({{"code", "response_too_large"},
                        {"uri", item->resource_uri},
                        {"limit_bytes", options_.max_response_bytes},
                        {"actual_bytes", result.response.size()}}));
    }
    return;
  }
  JsonValue response;
  std::string parse_error;
  JsonParseLimits limits;
  limits.max_bytes = options_.max_response_bytes + 1024;
  if (!ParseJson(result.response, &response, &parse_error, limits) ||
      !response.IsObject()) {
    if (item->kind == WorkKind::kTool) {
      const ToolSpec* tool = FindTool(item->tool);
      EmitToolError(item->mcp_id, tool, "protocol_error",
                    "diagnostic response is not valid JSON",
                    item->required_mode, item->audit_params, item->started);
    } else {
      EmitError(item->mcp_id, kInternalError,
                "diagnostic response is not valid JSON",
                Object({{"code", "protocol_error"},
                        {"uri", item->resource_uri}}));
    }
    return;
  }
  std::string schema;
  int64_t schema_version = 0;
  if (!GetString(response, "schema", &schema) ||
      schema != "wenyi.debug.response" ||
      !GetInt64(response, "schema_version", &schema_version) ||
      schema_version != 1) {
    if (item->kind == WorkKind::kTool) {
      const ToolSpec* tool = FindTool(item->tool);
      EmitToolError(item->mcp_id, tool, "protocol_error",
                    "diagnostic response schema mismatch",
                    item->required_mode, item->audit_params, item->started);
    } else {
      EmitError(item->mcp_id, kInternalError,
                "diagnostic response schema mismatch",
                Object({{"code", "protocol_error"},
                        {"uri", item->resource_uri}}));
    }
    return;
  }
  bool response_ok = false;
  GetBool(response, "ok", &response_ok);
  const JsonValue* response_result = response.Find("result");
  if (item->kind == WorkKind::kResource) {
    if (!response_ok || response_result == nullptr) {
      const JsonValue* error = response.Find("error");
      std::string status_name;
      std::string message;
      if (error != nullptr && error->IsObject()) {
        GetString(*error, "name", &status_name);
        GetString(*error, "message", &message);
      }
      EmitError(item->mcp_id, kCommandFailed,
                "diagnostic resource command failed",
                Object({{"code", status_name.empty() ? "command_failed"
                                                     : status_name},
                        {"uri", item->resource_uri},
                        {"detail", paths_.Sanitize(message)}}));
      return;
    }
    JsonValue data;
    if (item->resource_kind == ResourceKind::kCapabilities) {
      data = BuildCapabilities(true, response_result);
    } else {
      data = *response_result;
    }
    JsonValue envelope = Object({{"schema", "wenyi.mcp.resource"},
                                 {"schema_version", kMcpSchemaVersion},
                                 {"ok", true},
                                 {"uri", item->resource_uri},
                                 {"mode", ModeName(options_.mode)},
                                 {"schema_ref", item->schema_ref},
                                 {"data", std::move(data)}});
    paths_.SanitizeJson(&envelope);
    const std::string serialized = SerializeJson(envelope);
    if (serialized.size() + 512 > options_.max_response_bytes) {
      EmitError(item->mcp_id, kResponseTooLarge,
                "resource exceeds max_response_bytes",
                Object({{"code", "response_too_large"},
                        {"uri", item->resource_uri},
                        {"limit_bytes", options_.max_response_bytes},
                        {"actual_bytes", serialized.size()}}));
      return;
    }
    EmitResult(
        item->mcp_id,
        Object({{"contents",
                 Array({Object({{"uri", item->resource_uri},
                                {"mimeType", "application/json"},
                                {"text", serialized}})})}}));
    return;
  }

  // Tool call.
  const ToolSpec* tool = FindTool(item->tool);
  const std::string required =
      ModeName(tool == nullptr ? item->required_mode : tool->required_mode);
  const std::string tool_name =
      tool == nullptr ? item->tool : tool->name;
  const std::string schema_ref = item->schema_ref;
  bool is_error = !response_ok || response_result == nullptr;
  JsonValue envelope;
  if (response_ok && response_result != nullptr) {
    JsonValue result_copy = *response_result;
    envelope = Object({{"schema", "wenyi.mcp.tool_result"},
                       {"schema_version", kMcpSchemaVersion},
                       {"ok", true},
                       {"tool", tool_name},
                       {"mode", ModeName(options_.mode)},
                       {"required_mode", required},
                       {"schema_ref", schema_ref},
                       {"command", item->command_name},
                       {"result", std::move(result_copy)}});
    if (item->tool == "wenyi.bundle") {
      const JsonValue* result_value = envelope.Find("result");
      if (result_value != nullptr && result_value->IsObject()) {
        BundleRecord record;
        record.id = "bundle-" + std::to_string(bundles_.size() + 1);
        record.uri = "wenyi://session/bundles/" + record.id;
        record.manifest = *result_value;
        bundles_.push_back(record);
        envelope.Set("bundle_id", record.id);
        envelope.Set("bundle_uri", record.uri);
      }
    }
  } else {
    const JsonValue* error = response.Find("error");
    std::string error_name = "command_failed";
    std::string message = "diagnostic command failed";
    if (error != nullptr && error->IsObject()) {
      GetString(*error, "name", &error_name);
      GetString(*error, "message", &message);
    }
    if (error_name == "busy") {
      if (message.find("human takeover") != std::string::npos) {
        error_name = "human_takeover";
      } else if (message.find("session lease") != std::string::npos) {
        error_name = "session_lease_busy";
      }
    }
    envelope = Object({{"schema", "wenyi.mcp.tool_result"},
                       {"schema_version", kMcpSchemaVersion},
                       {"ok", false},
                       {"tool", tool_name},
                       {"mode", ModeName(options_.mode)},
                       {"required_mode", required},
                       {"schema_ref", schema_ref},
                       {"command", item->command_name},
                       {"error", Object({{"code", error_name},
                                         {"message", paths_.Sanitize(message)},
                                         {"status_name", error_name}})}});
    is_error = true;
  }
  paths_.SanitizeJson(&envelope);
  if (item->kind == WorkKind::kTool && item->audit_required &&
      !item->audit_written) {
    const std::string status = is_error ? "error" : "ok";
    std::string error_code;
    if (is_error) {
      const JsonValue* error = envelope.Find("error");
      if (error != nullptr && error->IsObject()) {
        GetString(*error, "code", &error_code);
      }
    }
    WriteAuditForItem(item, status, error_code);
  }
  EmitToolEnvelope(item->mcp_id, std::move(envelope), is_error);
}

bool Server::Emit(JsonValue message, const JsonValue& id) {
  std::string line = SerializeJson(message);
  if (line.size() + 1 > options_.max_response_bytes) {
    JsonValue error = MakeJsonRpcError(
        id, kResponseTooLarge, "response exceeds max_response_bytes",
        Object({{"code", "response_too_large"},
                {"limit_bytes", options_.max_response_bytes},
                {"actual_bytes", line.size()}}));
    line = SerializeJson(error);
    if (line.size() + 1 > options_.max_response_bytes) {
      line = "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32004,"
             "\"message\":\"response exceeds max_response_bytes\"}}";
    }
  }
  line.push_back('\n');
  const size_t written = std::fwrite(line.data(), 1, line.size(), stdout);
  std::fflush(stdout);
  if (written != line.size()) {
    return false;
  }
  return true;
}

void Server::EmitResult(const JsonValue& id, JsonValue result) {
  Emit(MakeJsonRpcResult(id, std::move(result)), id);
}

void Server::EmitError(const JsonValue& id, int code, std::string message,
                       JsonValue data) {
  paths_.SanitizeJson(&data);
  Emit(MakeJsonRpcError(id, code, std::move(message), std::move(data)), id);
}

}  // namespace

int RunMcpServer(const ServerOptions& options,
                 std::unique_ptr<DebugTransport> transport) {
  Server server(options, std::move(transport));
  return server.Run();
}

}  // namespace wenyi::mcp
