// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// W5B native stack/error context, environment metadata and bounded diagnostic
// bundle export. Bundles are assembled from the same diagnostics documents and
// captures as the inspector/AI protocol; no second debug store is read.
#include "wenyi/wenyi_diagnostics.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#endif

#include "app/app_runtime_internal.h"
#include "core/component_runtime.h"
#include "core/debug_control.h"
#include "core/internal.h"
#include "core/json_reader.h"
#include "core/json_writer.h"
#include "core/sha256.h"

namespace wenyi {
namespace {

using diag::JsonValue;
using diag::JsonWriter;

constexpr uint64_t kMaxBundleBytes = 64u * 1024u * 1024u;
constexpr uint32_t kMaxStackFrames = 128;
constexpr size_t kMaxCrashBytes = 256u * 1024u;
constexpr uint64_t kMaxCrashMinidumpBytes = 16u * 1024u * 1024u;
constexpr const char* kCrashArtifactName = "crash.json";
constexpr const char* kMinidumpArtifactName = "crash.dmp";
constexpr const char* kMinidumpOptInEnv = "WENYI_CRASH_MINIDUMP";

struct MinidumpResult {
  bool requested = false;
  bool written = false;
  uint64_t bytes = 0;
  const char* reason = nullptr;
};

bool IsAppHandle(const wy_app* handle) {
  return handle != nullptr && handle->magic == wenyi::app::kAppMagic && handle->runtime.alive;
}

#if defined(_WIN32)
std::string Basename(std::string_view path) {
  const size_t slash = path.find_last_of("\\/");
  return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}
#endif

std::string SanitizePathText(std::string_view text) {
  std::string out(text);
#if defined(_WIN32)
  const char* variables[] = {"USERPROFILE", "TEMP", "TMP", "APPDATA", "LOCALAPPDATA"};
  const char* replacements[] = {"%USERPROFILE%", "%TEMP%", "%TEMP%", "%APPDATA%",
                                "%LOCALAPPDATA%"};
  for (size_t index = 0; index < sizeof(variables) / sizeof(variables[0]); ++index) {
    char value[2048] = {};
    const DWORD length = GetEnvironmentVariableA(variables[index], value,
                                                 static_cast<DWORD>(sizeof(value)));
    if (length == 0 || static_cast<size_t>(length) >= sizeof(value)) {
      continue;
    }
    std::string needle(value, length);
    if (needle.size() < 4) {
      continue;
    }
    std::string alternate = needle;
    std::replace(alternate.begin(), alternate.end(), '\\', '/');
    for (const std::string& prefix : {needle, alternate}) {
      size_t position = 0;
      while ((position = out.find(prefix, position)) != std::string::npos) {
        out.replace(position, prefix.size(), replacements[index]);
        position += std::strlen(replacements[index]);
      }
    }
  }
#endif
  return out;
}

const char* CompilerName() {
#if defined(_MSC_VER)
  return "msvc";
#elif defined(__clang__)
  return "clang";
#elif defined(__GNUC__)
  return "gcc";
#else
  return "unknown";
#endif
}

std::string WindowsVersion() {
#if defined(_WIN32)
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  HMODULE module = GetModuleHandleA("ntdll.dll");
  if (module != nullptr) {
    FARPROC procedure = GetProcAddress(module, "RtlGetVersion");
    RtlGetVersionFn get_version = nullptr;
    static_assert(sizeof(get_version) == sizeof(procedure));
    std::memcpy(&get_version, &procedure, sizeof(get_version));
    if (get_version != nullptr) {
      OSVERSIONINFOW info = {};
      info.dwOSVersionInfoSize = sizeof(info);
      if (get_version(&info) == 0) {
        return std::to_string(info.dwMajorVersion) + "." +
               std::to_string(info.dwMinorVersion) + "." +
               std::to_string(info.dwBuildNumber);
      }
    }
  }
  return "windows";
#else
  return "unknown";
#endif
}

const char* ArchitectureName() {
#if defined(_M_X64) || defined(__x86_64__)
  return "x86_64";
#elif defined(_M_ARM64) || defined(__aarch64__)
  return "arm64";
#elif defined(_M_IX86) || defined(__i386__)
  return "x86";
#else
  return "unknown";
#endif
}

std::string AbiString(uint32_t major, uint32_t minor, uint32_t revision) {
  return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(revision);
}

bool ContainsSensitiveKey(std::string_view key) {
  return key == "value" || key == "values" || key == "last_applied_value" ||
         key == "cached_value" || key == "props" || key == "state" || key == "context" ||
         key == "applied" || key == "old_value" || key == "new_value";
}

void RedactValueSubtrees(JsonValue* value, bool sensitive) {
  if (value == nullptr) {
    return;
  }
  if (value->IsObject()) {
    std::string kind;
    const JsonValue* kind_value = value->Find("kind");
    if (kind_value != nullptr && kind_value->IsString()) {
      kind = kind_value->string;
    }
    if (sensitive && (kind == "str" || kind == "string")) {
      JsonValue* text = value->FindMutable("text");
      if (text != nullptr && text->IsString()) {
        text->string = "[redacted]";
        if (value->Find("redacted") == nullptr) {
          diag::JsonMember member;
          member.key = "redacted";
          member.value.type = JsonValue::Type::kBool;
          member.value.boolean = true;
          value->object.push_back(std::move(member));
        }
      }
    }
    for (diag::JsonMember& member : value->object) {
      RedactValueSubtrees(&member.value, sensitive || ContainsSensitiveKey(member.key));
    }
    return;
  }
  if (value->IsArray()) {
    for (JsonValue& item : value->array) {
      RedactValueSubtrees(&item, sensitive);
    }
  }
}

std::string RedactRuntimeDocument(std::string_view document, bool* redacted) {
  if (redacted != nullptr) {
    *redacted = false;
  }
  JsonValue root;
  std::string error;
  if (!diag::ParseJson(document, &root, &error)) {
    return std::string(document);
  }
  RedactValueSubtrees(&root, false);
  JsonWriter out;
  diag::AppendJson(out, root, 1u << 20);
  if (redacted != nullptr) {
    *redacted = true;
  }
  return out.Take();
}

std::string RedactCommandLine(std::string_view line, bool strict) {
  JsonValue command;
  std::string error;
  if (!diag::ParseJson(line, &command, &error)) {
    return std::string(line);
  }
  for (diag::JsonMember& member : command.object) {
    if (member.key == "text" || member.key == "jsonl" || member.key == "checkpoint" ||
        member.key == "before" || member.key == "after" || member.key == "value" ||
        member.key == "candidates" || (strict && member.key == "paths")) {
      // Replace the whole member value with an explicit redaction marker. A
      // bundle default must not retain arbitrary input text in its command log.
      JsonValue marker;
      marker.type = JsonValue::Type::kObject;
      diag::JsonMember flag;
      flag.key = "redacted";
      flag.value.type = JsonValue::Type::kBool;
      flag.value.boolean = true;
      marker.object.push_back(std::move(flag));
      member.value = std::move(marker);
    } else if ((member.key == "path" || member.key == "before_path" ||
                member.key == "after_path") &&
               member.value.IsString()) {
      member.value.string = SanitizePathText(member.value.string);
    }
  }
  JsonWriter out;
  diag::AppendJson(out, command, 1u << 20);
  return out.Take();
}

struct Artifact {
  std::string relative;
  std::string content;
};

bool WriteBytes(const std::filesystem::path& path, std::string_view bytes, std::string* error) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file.good()) {
    if (error != nullptr) {
      *error = "failed to open " + path.string();
    }
    return false;
  }
  file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!file.good()) {
    if (error != nullptr) {
      *error = "failed to write " + path.string();
    }
    return false;
  }
  return true;
}

std::string SnapshotText(wy_context* ctx, uint32_t category, bool strict) {
  wy_buffer* buffer = nullptr;
  const uint32_t flags = strict ? WY_DIAG_SNAPSHOT_STRICT_REDACTION : 0u;
  if (wy_context_snapshot_json(ctx, category, flags, &buffer) != WY_OK) {
    return {};
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string text(data == nullptr ? "" : data, size);
  wy_buffer_release(buffer);
  return text;
}

std::string RuntimeSnapshotText(wy_app* app, uint32_t category, bool strict) {
  wy_buffer* buffer = nullptr;
  const uint32_t flags = strict ? WY_DIAG_SNAPSHOT_STRICT_REDACTION : 0u;
  if (wy_app_snapshot_json_ex(app, category, flags, &buffer) != WY_OK) {
    return {};
  }
  uint32_t size = 0;
  const char* data = wy_buffer_data(buffer, &size);
  std::string text(data == nullptr ? "" : data, size);
  wy_buffer_release(buffer);
  return text;
}

const char* CoreName(uint32_t category) {
  static const char* kNames[] = {
      "scene", "style", "layout", "display", "focus", "hover",
      "scroll", "hit_test", "input", "a11y", "window", "dpi",
      "present", "performance", "memory", "threads", "errors", "automation"};
  return category < sizeof(kNames) / sizeof(kNames[0]) ? kNames[category] : "unknown";
}

const char* RuntimeName(uint32_t category) {
  static const char* kNames[] = {"stores",      "selectors", "bindings", "components", "pages",
                                 "router",      "windows",   "messages", "tasks"};
  return category < sizeof(kNames) / sizeof(kNames[0]) ? kNames[category] : "unknown";
}

std::string HexOffset(uint64_t offset) {
  char buffer[32] = {};
  std::snprintf(buffer, sizeof(buffer), "0x%llx",
                static_cast<unsigned long long>(offset));
  return std::string(buffer);
}

#if defined(_WIN32)

struct SymbolizerState {
  HMODULE module = nullptr;
  decltype(&SymInitialize) sym_initialize = nullptr;
  decltype(&SymSetOptions) sym_set_options = nullptr;
  decltype(&SymFromAddr) sym_from_addr = nullptr;
  decltype(&SymGetLineFromAddr64) sym_get_line = nullptr;
  bool attempted = false;
  bool initialized = false;
};

template <typename T>
bool LoadProcedure(HMODULE module, const char* name, T* out) {
  FARPROC procedure = GetProcAddress(module, name);
  if (procedure == nullptr) {
    return false;
  }
  static_assert(sizeof(T) == sizeof(procedure));
  std::memcpy(out, &procedure, sizeof(T));
  return true;
}

SymbolizerState& SymbolizerLocked() {
  static SymbolizerState state;
  if (!state.attempted) {
    state.attempted = true;
    state.module = LoadLibraryA("dbghelp.dll");
    if (state.module != nullptr &&
        LoadProcedure(state.module, "SymInitialize", &state.sym_initialize) &&
        LoadProcedure(state.module, "SymSetOptions", &state.sym_set_options) &&
        LoadProcedure(state.module, "SymFromAddr", &state.sym_from_addr) &&
        LoadProcedure(state.module, "SymGetLineFromAddr64", &state.sym_get_line)) {
      state.sym_set_options(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS |
                            SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
      state.initialized = state.sym_initialize(GetCurrentProcess(), nullptr, TRUE) != 0;
    }
  }
  return state;
}

struct ModuleAddress {
  bool valid = false;
  std::string module;
  uint64_t offset = 0;
};

ModuleAddress ResolveModuleAddress(uint64_t address) {
  ModuleAddress result;
  HMODULE module = nullptr;
  char module_path[MAX_PATH] = {};
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCSTR>(static_cast<uintptr_t>(address)),
                         &module) == 0 ||
      module == nullptr || GetModuleFileNameA(module, module_path, MAX_PATH) == 0) {
    return result;
  }
  result.valid = true;
  result.module = Basename(module_path);
  result.offset = address - static_cast<uint64_t>(reinterpret_cast<uintptr_t>(module));
  return result;
}

std::string SymSymbolizeFrame(uint64_t address, bool* function_found, bool* line_found,
                              std::string* function, std::string* source_file,
                              uint32_t* line_number) {
  *function_found = false;
  *line_found = false;
  *line_number = 0;
  if (!ResolveModuleAddress(address).valid) {
    return "no-module";
  }
  std::unique_lock<std::mutex> lock(*[]() {
    static std::mutex* mutex = new std::mutex();
    return mutex;
  }());
  SymbolizerState& state = SymbolizerLocked();
  if (!state.initialized) {
    return state.module == nullptr ? "dbghelp-unavailable" : "dbghelp-init-failed";
  }
  alignas(SYMBOL_INFO) unsigned char symbol_buffer[sizeof(SYMBOL_INFO) + 1024] = {};
  SYMBOL_INFO* symbol = reinterpret_cast<SYMBOL_INFO*>(symbol_buffer);
  symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
  symbol->MaxNameLen = 1023;
  DWORD64 displacement = 0;
  if (state.sym_from_addr(GetCurrentProcess(), static_cast<DWORD64>(address), &displacement,
                          symbol) != 0) {
    *function_found = true;
    function->assign(symbol->Name, symbol->NameLen);
  }
  IMAGEHLP_LINE64 line = {};
  line.SizeOfStruct = sizeof(line);
  DWORD line_displacement = 0;
  if (state.sym_get_line(GetCurrentProcess(), static_cast<DWORD64>(address),
                         &line_displacement, &line) != 0 &&
      line.FileName != nullptr) {
    *line_found = true;
    *source_file = Basename(line.FileName);
    *line_number = line.LineNumber;
  }
  if (*function_found || *line_found) {
    return {};
  }
  return "no-pdb-symbols";
}

#else
struct ModuleAddress {
  bool valid = false;
  std::string module;
  uint64_t offset = 0;
};

ModuleAddress ResolveModuleAddress(uint64_t) { return {}; }
#endif

std::string StackJsonInternal(uint32_t max_frames) {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.stack");
  out.Key("schema_version");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.Key("kind");
  out.String("native-stack");
#if defined(_WIN32)
  const uint32_t limit = std::clamp<uint32_t>(max_frames == 0 ? 32u : max_frames, 1u,
                                              kMaxStackFrames);
  std::vector<void*> frames(limit);
  const USHORT count = CaptureStackBackTrace(1, limit, frames.data(), nullptr);
  out.Key("available");
  out.Bool(true);
  bool any_symbolized = false;
  std::string unavailable_reason;
  struct FrameInfo {
    uint32_t index = 0;
    std::string module;
    uint64_t offset = 0;
    bool resolved = false;
    bool symbolized = false;
    std::string function;
    bool line_found = false;
    std::string source_file;
    uint32_t line = 0;
  };
  std::vector<FrameInfo> infos;
  infos.reserve(count);
  for (USHORT index = 0; index < count; ++index) {
    const uint64_t address =
        static_cast<uint64_t>(reinterpret_cast<uintptr_t>(frames[index]));
    const ModuleAddress resolved = ResolveModuleAddress(address);
    if (!resolved.valid) {
      continue;
    }
    FrameInfo info;
    info.index = static_cast<uint32_t>(infos.size());
    info.module = resolved.module;
    info.offset = resolved.offset;
    info.resolved = true;
    bool function_found = false;
    bool line_found = false;
    uint32_t line_number = 0;
    const std::string reason = SymSymbolizeFrame(address, &function_found, &line_found,
                                                &info.function, &info.source_file,
                                                &line_number);
    info.symbolized = function_found || line_found;
    info.line_found = line_found;
    info.line = line_number;
    if (info.symbolized) {
      any_symbolized = true;
    } else if (unavailable_reason.empty() && !reason.empty()) {
      unavailable_reason = reason;
    }
    infos.push_back(std::move(info));
  }
  std::string symbolizer = "dbghelp";
#if defined(_WIN32)
  {
    static std::mutex* mutex = new std::mutex();
    std::lock_guard<std::mutex> lock(*mutex);
    if (!SymbolizerLocked().initialized) {
      symbolizer = "none";
    }
  }
#endif
  out.Key("symbolized");
  out.Bool(any_symbolized);
  if (!any_symbolized) {
    out.Key("symbols_unavailable_reason");
    out.String(unavailable_reason.empty() ? "no-symbols-for-frames" : unavailable_reason);
  }
  out.Key("frames");
  out.BeginArray();
  for (const FrameInfo& info : infos) {
    out.BeginObject();
    out.Key("index");
    out.UInt(info.index);
    out.Key("module");
    out.String(info.module);
    out.Key("offset");
    out.String(HexOffset(info.offset));
    out.Key("symbolized");
    out.Bool(info.symbolized);
    if (!info.function.empty()) {
      out.Key("function");
      out.String(info.function);
    }
    if (info.line_found) {
      out.Key("source");
      out.String(info.source_file);
      out.Key("line");
      out.UInt(info.line);
    }
    out.EndObject();
  }
  out.EndArray();
  out.Key("count");
  out.UInt(infos.size());
  out.Key("symbolizer");
  out.String(symbolizer);
#else
  (void)max_frames;
  out.Key("available");
  out.Bool(false);
  out.Key("unavailable_reason");
  out.String("native-stack-not-implemented");
  out.Key("frames");
  out.BeginArray();
  out.EndArray();
  out.Key("count");
  out.UInt(0);
#endif
  out.Key("symbol_policy");
  out.String("local-pdb-and-export-symbols-only-no-symbol-server");
  out.Key("redaction");
  out.String("module-and-source-basename-only");
  out.EndObject();
  return out.Take();
}

std::string EnvironmentJsonInternal() {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.environment");
  out.Key("schema_version");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.Key("kind");
  out.String("environment");
  out.Key("os");
  out.String("windows");
  out.Key("os_version");
  out.String(WindowsVersion());
  out.Key("arch");
  out.String(ArchitectureName());
  out.Key("process_bits");
  out.UInt(sizeof(void*) * 8u);
  out.Key("compiler");
  out.String(CompilerName());
  out.Key("build");
#if defined(NDEBUG)
  out.String("release");
#else
  out.String("debug");
#endif
  out.Key("wenyi_version");
  out.String(std::to_string(WY_VERSION_MAJOR) + "." + std::to_string(WY_VERSION_MINOR) + "." +
             std::to_string(WY_VERSION_PATCH));
  out.Key("abi");
  out.BeginObject();
  out.Key("core");
  out.String(AbiString(WY_VERSION_MAJOR, WY_VERSION_MINOR, WY_VERSION_PATCH));
  out.Key("runtime");
  out.String(AbiString(WY_VERSION_MAJOR, WY_VERSION_MINOR, WY_VERSION_PATCH));
  out.Key("diagnostics");
  out.String(AbiString(WY_VERSION_MAJOR, WY_VERSION_MINOR,
                       WY_VERSION_PATCH));
  out.EndObject();
  out.Key("snapshot_schema");
  out.UInt(WY_DIAGNOSTICS_SCHEMA_VERSION);
  out.Key("debug_protocol");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.EndObject();
  return out.Take();
}

const char* ExceptionCodeName(int32_t code) {
  switch (static_cast<uint32_t>(code)) {
    case 0xC0000005u:
      return "access_violation";
    case 0xC000001Du:
      return "illegal_instruction";
    case 0xC0000094u:
      return "integer_divide_by_zero";
    case 0xC00000FDu:
      return "stack_overflow";
    case 0xC0000409u:
      return "fail_fast";
    case 0xC0000374u:
      return "heap_corruption";
    case 0x80000003u:
      return "breakpoint";
    case 0x80000004u:
      return "single_step";
    case 0xE06D7363u:
      return "cpp_exception";
    default:
      return "unknown";
  }
}

std::string CrashAddressJson(uint64_t address) {
  JsonWriter out;
  out.BeginObject();
  const ModuleAddress resolved = ResolveModuleAddress(address);
  out.Key("available");
  out.Bool(resolved.valid);
  out.Key("module");
  out.String(resolved.module);
  out.Key("offset");
  out.String(HexOffset(resolved.offset));
  out.EndObject();
  return out.Take();
}

std::string BuildCrashDocument(int32_t exception_code, uint64_t address,
                               uint32_t thread_id, uint32_t max_frames,
                               const MinidumpResult& minidump) {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.crash");
  out.Key("schema_version");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.Key("kind");
  out.String("crash");
  out.Key("available");
  out.Bool(true);
  out.Key("exception");
  out.BeginObject();
  out.Key("code");
  out.Int(exception_code);
  out.Key("code_hex");
  out.String(HexOffset(static_cast<uint32_t>(exception_code)));
  out.Key("name");
  out.String(ExceptionCodeName(exception_code));
  out.Key("thread_id");
  out.UInt(thread_id);
  out.Key("address");
  out.Literal(CrashAddressJson(address));
  out.EndObject();
  out.Key("environment");
  out.Literal(EnvironmentJsonInternal());
  out.Key("stack");
  out.Literal(StackJsonInternal(max_frames == 0 ? 32u : max_frames));
  out.Key("minidump");
  out.BeginObject();
  out.Key("supported");
  out.Bool(true);
  out.Key("opt_in_env");
  out.String(kMinidumpOptInEnv);
  out.Key("requested");
  out.Bool(minidump.requested);
  out.Key("written");
  out.Bool(minidump.written);
  out.Key("artifact");
  out.String(kMinidumpArtifactName);
  out.Key("bytes");
  out.UInt(minidump.bytes);
  out.Key("max_bytes");
  out.UInt(kMaxCrashMinidumpBytes);
  out.Key("bundled");
  out.Bool(false);
  if (minidump.reason != nullptr) {
    out.Key("reason");
    out.String(minidump.reason);
  }
  out.Key("policy");
  out.String("local-opt-in-native-binary-not-bundled");
  out.EndObject();
  out.Key("redaction");
  out.BeginObject();
  out.Key("policy");
  out.String("module-relative-bounded");
  out.Key("raw_pointers");
  out.Bool(false);
  out.Key("full_paths");
  out.Bool(false);
  out.Key("bytes_limit");
  out.UInt(kMaxCrashBytes);
  out.EndObject();
  out.Key("links");
  out.BeginObject();
  out.Key("bundle_command");
  out.String("bundle.write");
  out.Key("bundle_artifact");
  out.String(kCrashArtifactName);
  out.Key("error_context_command");
  out.String("error.context");
  out.Key("diagnostics_info_command");
  out.String("info");
  out.EndObject();
  out.Key("truncated");
  out.Bool(out.truncated());
  out.EndObject();
  std::string document = out.Take();
  if (document.size() > kMaxCrashBytes) {
    JsonWriter minimal;
    minimal.BeginObject();
    minimal.Key("schema");
    minimal.String("wenyi.crash");
    minimal.Key("schema_version");
    minimal.UInt(WY_DEBUG_PROTOCOL_VERSION);
    minimal.Key("kind");
    minimal.String("crash");
    minimal.Key("available");
    minimal.Bool(true);
    minimal.Key("exception");
    minimal.BeginObject();
    minimal.Key("code");
    minimal.Int(exception_code);
    minimal.Key("name");
    minimal.String(ExceptionCodeName(exception_code));
    minimal.Key("thread_id");
    minimal.UInt(thread_id);
    minimal.Key("address");
    minimal.Literal(CrashAddressJson(address));
    minimal.EndObject();
    minimal.Key("environment");
    minimal.Literal(EnvironmentJsonInternal());
    minimal.Key("stack");
    minimal.BeginObject();
    minimal.Key("schema");
    minimal.String("wenyi.stack");
    minimal.Key("available");
    minimal.Bool(false);
    minimal.Key("unavailable_reason");
    minimal.String("crash-output-bound");
    minimal.EndObject();
    minimal.Key("minidump");
    minimal.BeginObject();
    minimal.Key("supported");
    minimal.Bool(true);
    minimal.Key("opt_in_env");
    minimal.String(kMinidumpOptInEnv);
    minimal.Key("requested");
    minimal.Bool(minidump.requested);
    minimal.Key("written");
    minimal.Bool(minidump.written);
    minimal.Key("artifact");
    minimal.String(kMinidumpArtifactName);
    minimal.Key("bytes");
    minimal.UInt(minidump.bytes);
    minimal.Key("max_bytes");
    minimal.UInt(kMaxCrashMinidumpBytes);
    minimal.Key("bundled");
    minimal.Bool(false);
    minimal.Key("policy");
    minimal.String("local-opt-in-native-binary-not-bundled");
    minimal.EndObject();
    minimal.Key("redaction");
    minimal.BeginObject();
    minimal.Key("policy");
    minimal.String("module-relative-bounded");
    minimal.Key("raw_pointers");
    minimal.Bool(false);
    minimal.Key("full_paths");
    minimal.Bool(false);
    minimal.Key("bytes_limit");
    minimal.UInt(kMaxCrashBytes);
    minimal.EndObject();
    minimal.Key("links");
    minimal.BeginObject();
    minimal.Key("bundle_command");
    minimal.String("bundle.write");
    minimal.Key("bundle_artifact");
    minimal.String(kCrashArtifactName);
    minimal.EndObject();
    minimal.Key("truncated");
    minimal.Bool(true);
    minimal.EndObject();
    document = minimal.Take();
  }
  return document;
}

struct CrashHandlerState {
  std::mutex mutex;
  bool installed = false;
  std::string directory;
#if defined(_WIN32)
  LPTOP_LEVEL_EXCEPTION_FILTER previous_filter = nullptr;
  bool minidump_enabled = false;
  HMODULE dbghelp_module = nullptr;
  decltype(&MiniDumpWriteDump) minidump_write = nullptr;
#endif
};

CrashHandlerState& CrashState() {
  static CrashHandlerState* state = new CrashHandlerState();
  return *state;
}

#if defined(_WIN32)

std::wstring Utf8ToWide(std::string_view text) {
  if (text.empty()) {
    return {};
  }
  const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                       static_cast<int>(text.size()), nullptr, 0);
  if (size <= 0) {
    return {};
  }
  std::wstring result(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                      static_cast<int>(text.size()), result.data(), size);
  return result;
}

bool WriteCrashFile(const std::string& directory, std::string_view document) {
  if (directory.empty()) {
    return false;
  }
  const std::wstring directory_wide = Utf8ToWide(directory);
  if (directory_wide.empty()) {
    return false;
  }
  std::wstring path = directory_wide;
  if (!path.empty() && path.back() != L'\\' && path.back() != L'/') {
    path.push_back(L'\\');
  }
  path += L"crash.json";
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return false;
  }
  size_t offset = 0;
  bool ok = true;
  while (offset < document.size()) {
    const DWORD chunk = static_cast<DWORD>(
        std::min<size_t>(document.size() - offset, 1024u * 1024u));
    DWORD written = 0;
    if (!WriteFile(file, document.data() + offset, chunk, &written, nullptr) ||
        written == 0) {
      ok = false;
      break;
    }
    offset += written;
  }
  FlushFileBuffers(file);
  CloseHandle(file);
  return ok;
}

MinidumpResult WriteCrashMinidump(const std::string& directory,
                                   EXCEPTION_POINTERS* pointers,
                                   bool enabled,
                                   decltype(&MiniDumpWriteDump) write_fn) {
  MinidumpResult result;
  result.requested = enabled;
  if (!enabled) {
    return result;
  }
  if (directory.empty() || write_fn == nullptr) {
    result.reason = write_fn == nullptr ? "dbghelp-unavailable" : "missing-directory";
    return result;
  }
  const std::wstring directory_wide = Utf8ToWide(directory);
  if (directory_wide.empty()) {
    result.reason = "invalid-directory";
    return result;
  }
  std::wstring path = directory_wide;
  if (!path.empty() && path.back() != L'\\' && path.back() != L'/') {
    path.push_back(L'\\');
  }
  path += L"crash.dmp";
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    result.reason = "minidump-open-failed";
    return result;
  }
  MINIDUMP_EXCEPTION_INFORMATION exception_info = {};
  exception_info.ThreadId = GetCurrentThreadId();
  exception_info.ExceptionPointers = pointers;
  exception_info.ClientPointers = FALSE;
  const PMINIDUMP_EXCEPTION_INFORMATION exception =
      pointers == nullptr ? nullptr : &exception_info;
  const BOOL ok = write_fn(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal,
                           exception, nullptr, nullptr);
  FlushFileBuffers(file);
  LARGE_INTEGER size = {};
  const BOOL sized = GetFileSizeEx(file, &size);
  CloseHandle(file);
  if (!ok) {
    DeleteFileW(path.c_str());
    result.reason = "minidump-write-failed";
    return result;
  }
  if (!sized || size.QuadPart <= 0 ||
      static_cast<uint64_t>(size.QuadPart) > kMaxCrashMinidumpBytes) {
    DeleteFileW(path.c_str());
    result.reason = "minidump-size-bound";
    return result;
  }
  result.written = true;
  result.bytes = static_cast<uint64_t>(size.QuadPart);
  return result;
}

LONG WINAPI CrashHandlerFilter(EXCEPTION_POINTERS* pointers) {
  std::string directory;
  LPTOP_LEVEL_EXCEPTION_FILTER previous = nullptr;
  bool minidump_enabled = false;
  decltype(&MiniDumpWriteDump) minidump_write = nullptr;
  {
    CrashHandlerState& state = CrashState();
    std::lock_guard<std::mutex> lock(state.mutex);
    directory = state.directory;
    previous = state.previous_filter;
    minidump_enabled = state.minidump_enabled;
    minidump_write = state.minidump_write;
  }
  int32_t code = 0xC0000409;
  uint64_t address = 0;
  if (pointers != nullptr && pointers->ExceptionRecord != nullptr) {
    code = static_cast<int32_t>(pointers->ExceptionRecord->ExceptionCode);
    address = static_cast<uint64_t>(
        reinterpret_cast<uintptr_t>(pointers->ExceptionRecord->ExceptionAddress));
  }
  try {
    const MinidumpResult minidump =
        WriteCrashMinidump(directory, pointers, minidump_enabled, minidump_write);
    std::string document =
        BuildCrashDocument(code, address, GetCurrentThreadId(), 32, minidump);
    (void)WriteCrashFile(directory, document);
  } catch (...) {
    const char* minimal =
        "{\"schema\":\"wenyi.crash\",\"schema_version\":1,\"kind\":\"crash\","
        "\"available\":true,\"truncated\":true,\"error\":\"crash-context-allocation-failed\"}\n";
    (void)WriteCrashFile(directory, minimal);
  }
  if (previous != nullptr && previous != CrashHandlerFilter) {
    return previous(pointers);
  }
  return EXCEPTION_EXECUTE_HANDLER;
}

#endif

std::string ContextErrorJson(wy_context* ctx, wy_app* app) {
  JsonWriter out;
  out.BeginObject();
  out.Key("schema");
  out.String("wenyi.error.context");
  out.Key("schema_version");
  out.UInt(WY_DEBUG_PROTOCOL_VERSION);
  out.Key("kind");
  out.String("error-context");
  out.Key("available");
  out.Bool(ctx != nullptr || app != nullptr);
  if (ctx == nullptr && app == nullptr) {
    out.Key("unavailable_reason");
    out.String("no-context");
    out.EndObject();
    return out.Take();
  }
  out.Key("context");
  out.BeginObject();
  if (ctx != nullptr) {
    out.Key("status");
    out.Int(ctx->last_error_status);
    out.Key("status_name");
    out.String(wenyi::StatusName(ctx->last_error_status));
    out.Key("domain");
    out.Int(ctx->last_error_domain);
    out.Key("code");
    out.Int(ctx->last_error_code);
    out.Key("severity");
    out.Int(ctx->last_error_severity);
    out.Key("operation");
    out.String(SanitizePathText(ctx->last_error_operation));
    out.Key("message");
    out.String(SanitizePathText(ctx->last_error));
    out.Key("detail");
    out.UInt(ctx->last_error_detail);
  }
  out.EndObject();
  out.Key("app");
  out.BeginObject();
  if (app != nullptr) {
    out.Key("available");
    out.Bool(true);
    out.Key("last_status");
    out.Int(app->runtime.last_status);
    out.Key("last_status_name");
    out.String(wenyi::StatusName(app->runtime.last_status));
    out.Key("last_operation");
    out.String(SanitizePathText(app->runtime.last_operation));
    out.Key("last_error");
    out.String(SanitizePathText(app->runtime.last_error));
    out.Key("transaction_open");
    out.Bool(app->runtime.in_transaction);
    out.Key("navigating");
    out.Bool(app->runtime.navigating);
  } else {
    out.Key("available");
    out.Bool(false);
    out.Key("unavailable_reason");
    out.String("no-app");
  }
  out.EndObject();
  out.Key("ids");
  out.BeginObject();
  if (ctx != nullptr) {
    out.Key("scene_serial");
    out.UInt(ctx->serial);
    out.Key("frame");
    out.UInt(ctx->frame_index);
    out.Key("focused");
    out.UInt(ctx->focused);
    out.Key("hover");
    out.UInt(ctx->hover_node);
    out.Key("pointer_x");
    out.Double(ctx->pointer_x);
    out.Key("pointer_y");
    out.Double(ctx->pointer_y);
    out.Key("window");
    out.UInt(ctx->window == nullptr ? 0 : 1);
  }
  out.EndObject();
  out.Key("environment");
  out.Literal(EnvironmentJsonInternal());
  std::string stack = StackJsonInternal(32);
  out.Key("stack");
  out.Literal(stack);
  out.Key("links");
  out.BeginObject();
  out.Key("core_errors");
  out.String("WY_DIAG_CORE_ERRORS");
  out.Key("runtime_stores");
  out.String("WY_DIAG_RUNTIME_STORES");
  out.Key("bundle_command");
  out.String("bundle.write");
  out.Key("crash_handler");
  out.BeginObject();
  bool crash_installed = false;
  {
    CrashHandlerState& state = CrashState();
    std::lock_guard<std::mutex> lock(state.mutex);
    crash_installed = state.installed;
  }
  out.Key("installed");
  out.Bool(crash_installed);
  out.Key("artifact");
  out.String(kCrashArtifactName);
  out.EndObject();
  out.EndObject();
  out.EndObject();
  return out.Take();
}

}  // namespace

std::string DiagnosticsEnvironmentJson() { return EnvironmentJsonInternal(); }

}  // namespace wenyi

extern "C" {

wy_status wy_diagnostics_stack_json(uint32_t max_frames, wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  return wenyi::MakeDiagnosticBuffer(wenyi::StackJsonInternal(max_frames), out);
}

wy_status wy_diagnostics_crash_context_json(const wy_diag_crash_info* info,
                                            wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (out == nullptr || info == nullptr ||
      info->struct_size < WY_DIAG_CRASH_INFO_MIN_SIZE || info->flags != 0 ||
      info->reserved != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const uint32_t frames =
      info->max_frames == 0 ? 32u : std::min<uint32_t>(info->max_frames, 128u);
  wenyi::MinidumpResult minidump;
  return wenyi::MakeDiagnosticBuffer(
      wenyi::BuildCrashDocument(info->code, info->address, info->thread_id, frames,
                                minidump),
      out);
}

wy_status wy_diagnostics_install_crash_handler(const char* directory,
                                               uint32_t flags) {
  if (directory == nullptr || directory[0] == '\0' || flags != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
#if defined(_WIN32)
  const size_t length = wenyi::BoundedCStringLength(directory, 4096);
  if (length == 0 || length > 4096) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const std::string path_text(directory, length);
  std::error_code error;
  const std::filesystem::path path(path_text);
  std::filesystem::create_directories(path, error);
  if (error || !std::filesystem::is_directory(path, error)) {
    return WY_ERR_IO;
  }
  const char* minidump_env = std::getenv(wenyi::kMinidumpOptInEnv);
  const bool minidump_requested = minidump_env != nullptr &&
                                  std::strcmp(minidump_env, "1") == 0;
  wenyi::CrashHandlerState& state = wenyi::CrashState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (minidump_requested) {
    if (state.dbghelp_module == nullptr) {
      state.dbghelp_module = LoadLibraryA("dbghelp.dll");
    }
    if (state.minidump_write == nullptr && state.dbghelp_module != nullptr) {
      FARPROC procedure = GetProcAddress(state.dbghelp_module, "MiniDumpWriteDump");
      if (procedure != nullptr) {
        decltype(state.minidump_write) function = nullptr;
        static_assert(sizeof(function) == sizeof(procedure));
        std::memcpy(&function, &procedure, sizeof(function));
        state.minidump_write = function;
      }
    }
    if (state.dbghelp_module == nullptr || state.minidump_write == nullptr) {
      return WY_ERR_UNSUPPORTED;
    }
  }
  state.directory = path_text;
  state.minidump_enabled = minidump_requested;
  if (!state.installed) {
    state.previous_filter =
        SetUnhandledExceptionFilter(wenyi::CrashHandlerFilter);
    state.installed = true;
  }
  return WY_OK;
#else
  (void)directory;
  return WY_ERR_UNSUPPORTED;
#endif
}

wy_status wy_diagnostics_uninstall_crash_handler(void) {
#if defined(_WIN32)
  wenyi::CrashHandlerState& state = wenyi::CrashState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.installed) {
    SetUnhandledExceptionFilter(state.previous_filter);
    state.previous_filter = nullptr;
    state.installed = false;
    state.directory.clear();
    state.minidump_enabled = false;
  }
  return WY_OK;
#else
  return WY_ERR_UNSUPPORTED;
#endif
}

wy_status wy_diagnostics_error_context_json(wy_context* ctx, wy_app* app, wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (ctx != nullptr && wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  if (app != nullptr && !wenyi::IsAppHandle(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  return wenyi::MakeDiagnosticBuffer(wenyi::ContextErrorJson(ctx, app), out);
}

wy_status wy_diagnostics_bundle_write(wy_context* ctx, wy_app* app, const char* directory,
                                      uint32_t flags, wy_buffer** out) {
  if (out != nullptr) {
    *out = nullptr;
  }
  if (ctx == nullptr || out == nullptr || directory == nullptr || directory[0] == '\0' ||
      flags != (flags & (WY_DIAG_BUNDLE_INCLUDE_STORE_VALUES | WY_DIAG_BUNDLE_NO_CAPTURE |
                         WY_DIAG_BUNDLE_INCLUDE_INPUT_TEXT |
                         WY_DIAG_BUNDLE_INCLUDE_RECORDING |
                         WY_DIAG_BUNDLE_STRICT_REDACTION))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (wy_context_is_owner_thread(ctx) == 0) {
    return WY_ERR_WRONG_THREAD;
  }
  if (app != nullptr && !wenyi::IsAppHandle(app)) {
    return WY_ERR_INVALID_HANDLE;
  }
  if (app != nullptr && app->runtime.context != nullptr && app->runtime.context != ctx) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const bool strict_redaction =
      (flags & WY_DIAG_BUNDLE_STRICT_REDACTION) != 0 ||
      ctx->app.redaction_mode == WY_DIAG_REDACTION_STRICT ||
      (app != nullptr && app->runtime.redaction_mode == WY_DIAG_REDACTION_STRICT);
  const bool include_store_values =
      !strict_redaction && (flags & WY_DIAG_BUNDLE_INCLUDE_STORE_VALUES) != 0;
  const bool include_input_text =
      !strict_redaction && (flags & WY_DIAG_BUNDLE_INCLUDE_INPUT_TEXT) != 0;
  const bool include_recording =
      !strict_redaction && (flags & WY_DIAG_BUNDLE_INCLUDE_RECORDING) != 0;
  const bool capture_frame = (flags & WY_DIAG_BUNDLE_NO_CAPTURE) == 0;
  std::error_code error_code;
  const std::filesystem::path root(directory);
  std::filesystem::create_directories(root / "snapshots", error_code);
  if (error_code) {
    return WY_ERR_IO;
  }
  std::filesystem::create_directories(root / "captures", error_code);
  if (error_code) {
    return WY_ERR_IO;
  }
  std::vector<wenyi::Artifact> artifacts;
  uint64_t total_bytes = 0;
  bool truncated = false;
  bool store_redacted = false;
  auto add_artifact = [&](std::string relative, std::string content) {
    if (content.size() > wenyi::kMaxBundleBytes ||
        total_bytes + content.size() > wenyi::kMaxBundleBytes) {
      truncated = true;
      return;
    }
    total_bytes += content.size();
    wenyi::Artifact artifact;
    artifact.relative = std::move(relative);
    artifact.content = std::move(content);
    artifacts.push_back(std::move(artifact));
  };
  for (uint32_t category = WY_DIAG_CORE_SCENE; category <= WY_DIAG_CORE_AUTOMATION; ++category) {
    std::string document = wenyi::SnapshotText(ctx, category, strict_redaction);
    if (!document.empty()) {
      add_artifact(std::string("snapshots/core.") + wenyi::CoreName(category) + ".json",
                   std::move(document));
    }
  }
  if (app != nullptr) {
    for (uint32_t category = WY_DIAG_RUNTIME_STORES; category <= WY_DIAG_RUNTIME_TASKS;
         ++category) {
      std::string document =
          wenyi::RuntimeSnapshotText(app, category, strict_redaction);
      if (document.empty()) {
        continue;
      }
      if (!include_store_values) {
        bool redacted = false;
        document = wenyi::RedactRuntimeDocument(document, &redacted);
        store_redacted = store_redacted || redacted;
      }
      add_artifact(std::string("snapshots/runtime.") + wenyi::RuntimeName(category) + ".json",
                   std::move(document));
    }
  }
  wenyi::DebugControl* control = wenyi::DebugControlFor(ctx);
  std::string commands;
  if (control != nullptr) {
    for (const std::string& command : control->command_log) {
      commands += include_input_text ? command : wenyi::RedactCommandLine(command, strict_redaction);
      commands.push_back('\n');
    }
  }
  add_artifact("commands.jsonl", std::move(commands));
  if (include_recording && control != nullptr && !control->record_buffer.empty()) {
    add_artifact("recording.jsonl", control->record_buffer);
  }
  if (capture_frame && ctx->frame != nullptr) {
    const std::filesystem::path capture_path = root / "captures" / "frame.bmp";
    if (wy_context_capture_bmp(ctx, capture_path.string().c_str()) == WY_OK) {
      std::ifstream capture_file(capture_path, std::ios::binary);
      if (capture_file.good()) {
        std::string bytes((std::istreambuf_iterator<char>(capture_file)),
                          std::istreambuf_iterator<char>());
        add_artifact("captures/frame.bmp", std::move(bytes));
      } else {
        truncated = true;
      }
    }
  }
  add_artifact("stack.json", wenyi::StackJsonInternal(32));
  add_artifact("environment.json", wenyi::EnvironmentJsonInternal());
  add_artifact("errors.json", wenyi::ContextErrorJson(ctx, app));
  bool crash_handler_installed = false;
  bool crash_artifact_included = false;
  bool crash_minidump_requested = false;
  {
    std::string crash_directory;
    wenyi::CrashHandlerState& crash_state = wenyi::CrashState();
    {
      std::lock_guard<std::mutex> lock(crash_state.mutex);
      crash_handler_installed = crash_state.installed;
      crash_directory = crash_state.directory;
#if defined(_WIN32)
      crash_minidump_requested = crash_state.minidump_enabled;
#endif
    }
    if (crash_handler_installed && !crash_directory.empty()) {
      const std::filesystem::path crash_path =
          std::filesystem::path(crash_directory) / wenyi::kCrashArtifactName;
      std::error_code crash_error;
      const auto size = std::filesystem::file_size(crash_path, crash_error);
      if (!crash_error && size > 0 && size <= wenyi::kMaxCrashBytes) {
        std::ifstream crash_file(crash_path, std::ios::binary);
        if (crash_file.good()) {
          std::string crash_text((std::istreambuf_iterator<char>(crash_file)),
                                 std::istreambuf_iterator<char>());
          wenyi::JsonValue crash_json;
          std::string parse_error;
          if (wenyi::diag::ParseJson(crash_text, &crash_json, &parse_error) &&
              crash_json.IsObject()) {
            const wenyi::JsonValue* schema = crash_json.Find("schema");
            const wenyi::JsonValue* kind = crash_json.Find("kind");
            if (schema != nullptr && schema->IsString() &&
                schema->string == "wenyi.crash" && kind != nullptr &&
                kind->IsString() && kind->string == "crash") {
              add_artifact(wenyi::kCrashArtifactName, std::move(crash_text));
              crash_artifact_included = true;
            }
          }
        }
      }
    }
  }
  wy_buffer* info_buffer = nullptr;
  if (wy_diagnostics_info_json(&info_buffer) == WY_OK && info_buffer != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(info_buffer, &size);
    add_artifact("diagnostics.info.json", std::string(data == nullptr ? "" : data, size));
    wy_buffer_release(info_buffer);
  }
  // Write each artifact exactly once and hash the exact bytes written.
  wenyi::diag::JsonWriter hashes;
  hashes.BeginArray();
  std::string write_error;
  for (const wenyi::Artifact& artifact : artifacts) {
    const std::filesystem::path path = root / std::filesystem::path(artifact.relative);
    if (!wenyi::WriteBytes(path, artifact.content, &write_error)) {
      return WY_ERR_IO;
    }
    hashes.BeginObject();
    hashes.Key("path");
    hashes.String(artifact.relative);
    hashes.Key("bytes");
    hashes.UInt(artifact.content.size());
    hashes.Key("sha256");
    hashes.String(wenyi::diag::Sha256Hex(artifact.content));
    hashes.EndObject();
  }
  hashes.EndArray();
  std::string hashes_text;
  {
    wenyi::diag::JsonWriter hash_doc;
    hash_doc.BeginObject();
    hash_doc.Key("schema");
    hash_doc.String("wenyi.bundle.hashes");
    hash_doc.Key("schema_version");
    hash_doc.UInt(WY_DEBUG_PROTOCOL_VERSION);
    hash_doc.Key("artifacts");
    hash_doc.Literal(hashes.str());
    hash_doc.EndObject();
    hashes_text = hash_doc.Take();
  }
  // The hash manifest covers artifacts, so it is written after and not
  // self-hashed. The top-level manifest repeats the artifact list.
  if (!wenyi::WriteBytes(root / "hashes.json", hashes_text, &write_error)) {
    return WY_ERR_IO;
  }
  wenyi::diag::JsonWriter manifest;
  manifest.BeginObject();
  manifest.Key("schema");
  manifest.String("wenyi.bundle");
  manifest.Key("schema_version");
  manifest.UInt(WY_DEBUG_PROTOCOL_VERSION);
  manifest.Key("kind");
  manifest.String("diagnostic-bundle");
  manifest.Key("available");
  manifest.Bool(true);
  manifest.Key("diagnostics_abi");
  manifest.String(wenyi::AbiString(WY_VERSION_MAJOR, WY_VERSION_MINOR,
                                   WY_VERSION_PATCH));
  manifest.Key("snapshot_schema");
  manifest.UInt(WY_DIAGNOSTICS_SCHEMA_VERSION);
  manifest.Key("debug_protocol");
  manifest.UInt(WY_DEBUG_PROTOCOL_VERSION);
  manifest.Key("environment");
  manifest.Literal(wenyi::EnvironmentJsonInternal());
  manifest.Key("redaction");
  manifest.BeginObject();
  manifest.Key("mode");
  manifest.String(strict_redaction ? "strict" : "default");
  manifest.Key("secure_text");
  manifest.String("[redacted]");
  manifest.Key("store_values");
  manifest.String(include_store_values
                      ? "included-by-explicit-flag"
                      : (strict_redaction ? "redacted-strict" : "redacted"));
  manifest.Key("input_text");
  manifest.String(include_input_text
                      ? "included-by-explicit-flag"
                      : (strict_redaction ? "redacted-strict" : "redacted"));
  manifest.Key("annotated_secrets");
  manifest.String("redacted");
  manifest.Key("paths");
  manifest.String("user-prefixes-sanitized");
  manifest.Key("recording_included");
  manifest.Bool(include_recording);
  manifest.EndObject();
  manifest.Key("store_values_redacted");
  manifest.Bool(store_redacted || strict_redaction);
  manifest.Key("crash");
  manifest.BeginObject();
  manifest.Key("handler_installed");
  manifest.Bool(crash_handler_installed);
  manifest.Key("artifact_included");
  manifest.Bool(crash_artifact_included);
  manifest.Key("artifact");
  manifest.String(wenyi::kCrashArtifactName);
  manifest.Key("minidump_requested");
  manifest.Bool(crash_minidump_requested);
  manifest.Key("minidump_bundled");
  manifest.Bool(false);
  manifest.Key("minidump_policy");
  manifest.String("local-opt-in-native-binary-not-bundled");
  manifest.EndObject();
  manifest.Key("commands");
  manifest.UInt(control == nullptr ? 0 : control->command_log.size());
  manifest.Key("artifacts");
  manifest.Literal(hashes.str());
  manifest.Key("capture_included");
  manifest.Bool(capture_frame && ctx->frame != nullptr);
  manifest.Key("truncated");
  manifest.Bool(truncated);
  manifest.Key("hashes_file");
  manifest.String("hashes.json");
  manifest.Key("manifest_file");
  manifest.String("bundle.json");
  manifest.EndObject();
  std::string manifest_text = manifest.Take();
  if (!wenyi::WriteBytes(root / "bundle.json", manifest_text, &write_error)) {
    return WY_ERR_IO;
  }
  return wenyi::MakeDiagnosticBuffer(std::move(manifest_text), out);
}

}  // extern "C"
