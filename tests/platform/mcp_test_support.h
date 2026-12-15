// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Shared process, pipe, JSON and filesystem helpers for the optional MCP
// stdio test target. Test-only code; not part of any wenyi library or ABI.
#ifndef WENYI_TESTS_PLATFORM_MCP_TEST_SUPPORT_H_
#define WENYI_TESTS_PLATFORM_MCP_TEST_SUPPORT_H_

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "json.h"

namespace mcp_test {

namespace fs = std::filesystem;
using wenyi::mcp::GetBool;
using wenyi::mcp::GetInt64;
using wenyi::mcp::GetString;
using wenyi::mcp::JsonValue;
using wenyi::mcp::ParseJson;
using wenyi::mcp::SerializeJson;

inline int& Failures() {
  static int failures = 0;
  return failures;
}

inline int& Checks() {
  static int checks = 0;
  return checks;
}

inline void Check(bool condition, const std::string& label) {
  ++Checks();
  if (!condition) {
    ++Failures();
    std::fprintf(stderr, "mcp test: CHECK failed: %s\n", label.c_str());
  }
}

inline std::string LowerAscii(std::string text) {
  for (char& character : text) {
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<char>(character - 'A' + 'a');
    }
  }
  return text;
}

inline bool ContainsNoCase(std::string_view text, std::string_view needle) {
  return LowerAscii(std::string(text)).find(LowerAscii(std::string(needle))) !=
         std::string::npos;
}

inline bool ContainsTokenNoCase(std::string_view text,
                                std::string_view token) {
  const std::string haystack = LowerAscii(std::string(text));
  const std::string needle = LowerAscii(std::string(token));
  if (needle.empty()) {
    return false;
  }
  size_t position = 0;
  while ((position = haystack.find(needle, position)) != std::string::npos) {
    const auto is_word = [](char character) {
      return (character >= 'a' && character <= 'z') ||
             (character >= '0' && character <= '9') || character == '_';
    };
    const bool left_ok =
        position == 0 || !is_word(haystack[position - 1]);
    const size_t end = position + needle.size();
    const bool right_ok = end >= haystack.size() || !is_word(haystack[end]);
    if (left_ok && right_ok) {
      return true;
    }
    position += 1;
  }
  return false;
}

inline bool ParseDoc(const std::string& text, JsonValue* out,
                     std::string* error = nullptr) {
  std::string local_error;
  if (!ParseJson(text, out, &local_error)) {
    if (error != nullptr) {
      *error = local_error;
    }
    return false;
  }
  return true;
}

inline JsonValue JsonOrNull(std::string_view text) {
  JsonValue value;
  if (!ParseJson(text, &value, nullptr)) {
    return JsonValue();
  }
  return value;
}

inline std::string JsonCompact(const JsonValue& value) {
  return SerializeJson(value);
}

inline bool JsonEqual(const JsonValue& first, const JsonValue& second) {
  return SerializeJson(first) == SerializeJson(second);
}

inline bool ReadFileString(const fs::path& path, std::string* out) {
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) {
    return false;
  }
  *out = std::string((std::istreambuf_iterator<char>(file)),
                     std::istreambuf_iterator<char>());
  return true;
}

inline bool WriteFileString(const fs::path& path, std::string_view text,
                            bool truncate = true) {
  std::error_code error;
  if (!path.parent_path().empty()) {
    fs::create_directories(path.parent_path(), error);
  }
  std::ofstream file(path, std::ios::binary |
                               (truncate ? std::ios::trunc : std::ios::app));
  if (!file.good()) {
    return false;
  }
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  return file.good();
}

inline std::vector<std::string> SplitLines(const std::string& text) {
  std::vector<std::string> lines;
  size_t begin = 0;
  while (begin < text.size()) {
    const size_t end = text.find('\n', begin);
    std::string line = text.substr(
        begin, end == std::string::npos ? std::string::npos : end - begin);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (!line.empty()) {
      lines.push_back(std::move(line));
    }
    if (end == std::string::npos) {
      break;
    }
    begin = end + 1;
  }
  return lines;
}

inline std::vector<JsonValue> ReadJsonlFile(const fs::path& path) {
  std::vector<JsonValue> records;
  std::string text;
  if (!ReadFileString(path, &text)) {
    return records;
  }
  for (const std::string& line : SplitLines(text)) {
    JsonValue value;
    if (ParseDoc(line, &value)) {
      records.push_back(std::move(value));
    }
  }
  return records;
}

inline std::string QuoteArg(const std::string& argument) {
  if (!argument.empty() &&
      argument.find_first_of(" \t\n\v\"") == std::string::npos) {
    return argument;
  }
  std::string quoted = "\"";
  size_t backslashes = 0;
  for (const char character : argument) {
    if (character == '\\') {
      ++backslashes;
      continue;
    }
    if (character == '"') {
      quoted.append(backslashes * 2 + 1, '\\');
      quoted.push_back('"');
      backslashes = 0;
      continue;
    }
    quoted.append(backslashes, '\\');
    backslashes = 0;
    quoted.push_back(character);
  }
  quoted.append(backslashes * 2, '\\');
  quoted.push_back('"');
  return quoted;
}

inline bool ProcessStillActive(HANDLE process) {
  if (process == nullptr) {
    return false;
  }
  DWORD code = 0;
  if (!GetExitCodeProcess(process, &code)) {
    return false;
  }
  return code == STILL_ACTIVE;
}

class ChildProcess {
 public:
  ChildProcess() = default;
  ~ChildProcess() { Cleanup(); }
  ChildProcess(const ChildProcess&) = delete;
  ChildProcess& operator=(const ChildProcess&) = delete;

  bool Start(const std::string& executable,
             const std::vector<std::string>& arguments,
             std::string* error = nullptr) {
    Cleanup();
    SECURITY_ATTRIBUTES attributes = {};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    HANDLE input_read = nullptr;
    HANDLE output_write = nullptr;
    HANDLE error_write = nullptr;
    if (!CreatePipe(&input_read, &in_write_, &attributes, 0) ||
        !CreatePipe(&out_read_, &output_write, &attributes, 1024 * 1024) ||
        !CreatePipe(&err_read_, &error_write, &attributes, 256 * 1024)) {
      SetError(error, "CreatePipe failed: " + std::to_string(GetLastError()));
      CloseChildHandles(input_read, output_write, error_write);
      return false;
    }
    SetHandleInformation(in_write_, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read_, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_read_, HANDLE_FLAG_INHERIT, 0);

    std::string command_line = QuoteArg(executable);
    for (const std::string& argument : arguments) {
      command_line.push_back(' ');
      command_line.append(QuoteArg(argument));
    }
    std::vector<char> mutable_command(command_line.begin(), command_line.end());
    mutable_command.push_back('\0');
    STARTUPINFOA startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = input_read;
    startup.hStdOutput = output_write;
    startup.hStdError = error_write;
    PROCESS_INFORMATION process = {};
    const BOOL created = CreateProcessA(
        nullptr, mutable_command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    CloseHandle(input_read);
    CloseHandle(output_write);
    CloseHandle(error_write);
    if (!created) {
      SetError(error, "CreateProcessA failed: " +
                          std::to_string(static_cast<unsigned long>(GetLastError())));
      CleanupHandlesOnly();
      return false;
    }
    process_ = process.hProcess;
    if (process.hThread != nullptr) {
      CloseHandle(process.hThread);
    }
    out_closed_ = false;
    err_closed_ = false;
    stdout_pending_.clear();
    stderr_raw_.clear();
    return true;
  }

  bool WriteAll(std::string_view bytes) {
    if (in_write_ == nullptr) {
      return false;
    }
    size_t offset = 0;
    while (offset < bytes.size()) {
      DWORD written = 0;
      const DWORD chunk = static_cast<DWORD>(
          std::min<size_t>(bytes.size() - offset, 1024 * 1024));
      if (!WriteFile(in_write_, bytes.data() + offset, chunk, &written,
                     nullptr) ||
          written == 0) {
        return false;
      }
      offset += written;
    }
    return true;
  }

  bool WriteLine(std::string_view line) {
    if (!WriteAll(line)) {
      return false;
    }
    return WriteAll("\n");
  }

  void CloseStdin() {
    if (in_write_ != nullptr) {
      CloseHandle(in_write_);
      in_write_ = nullptr;
    }
  }

  bool IsRunning() const { return ProcessStillActive(process_); }

  bool ReadLine(std::string* line, uint32_t timeout_ms,
                const std::function<void()>& tick = {},
                bool* timed_out = nullptr) {
    if (timed_out != nullptr) {
      *timed_out = false;
    }
    const uint64_t deadline = GetTickCount64() + timeout_ms;
    for (;;) {
      PumpAvailable();
      const size_t newline = stdout_pending_.find('\n');
      if (newline != std::string::npos) {
        std::string result = stdout_pending_.substr(0, newline);
        stdout_pending_.erase(0, newline + 1);
        if (!result.empty() && result.back() == '\r') {
          result.pop_back();
        }
        if (result.empty()) {
          continue;
        }
        *line = std::move(result);
        return true;
      }
      if (out_closed_ && !stdout_pending_.empty()) {
        std::string result = std::move(stdout_pending_);
        stdout_pending_.clear();
        if (!result.empty() && result.back() == '\r') {
          result.pop_back();
        }
        *line = std::move(result);
        return true;
      }
      if (out_closed_ && !ProcessStillActive(process_)) {
        return false;
      }
      if (GetTickCount64() >= deadline) {
        if (timed_out != nullptr) {
          *timed_out = true;
        }
        return false;
      }
      if (tick) {
        tick();
      }
      Sleep(1);
    }
  }

  bool ReadAllUntilExit(uint32_t timeout_ms,
                        const std::function<void()>& tick, int* exit_code,
                        std::string* out, std::string* err) {
    const uint64_t deadline = GetTickCount64() + timeout_ms;
    for (;;) {
      PumpAvailable();
      if (tick) {
        tick();
      }
      DWORD code = 0;
      if (process_ != nullptr && GetExitCodeProcess(process_, &code) &&
          code != STILL_ACTIVE) {
        for (int index = 0; index < 32; ++index) {
          PumpAvailable();
          if ((out_closed_ || out_read_ == nullptr) &&
              (err_closed_ || err_read_ == nullptr)) {
            break;
          }
          Sleep(1);
        }
        if (exit_code != nullptr) {
          *exit_code = static_cast<int>(code);
        }
        if (out != nullptr) {
          *out = stdout_pending_;
        }
        if (err != nullptr) {
          *err = stderr_raw_;
        }
        return true;
      }
      if (GetTickCount64() >= deadline) {
        return false;
      }
      Sleep(1);
    }
  }

  bool WaitExit(uint32_t timeout_ms, int* exit_code,
                const std::function<void()>& tick = {}) {
    const uint64_t deadline = GetTickCount64() + timeout_ms;
    for (;;) {
      PumpAvailable();
      if (tick) {
        tick();
      }
      DWORD code = 0;
      if (process_ != nullptr && GetExitCodeProcess(process_, &code) &&
          code != STILL_ACTIVE) {
        for (int index = 0; index < 32; ++index) {
          PumpAvailable();
          if ((out_closed_ || out_read_ == nullptr) &&
              (err_closed_ || err_read_ == nullptr)) {
            break;
          }
          Sleep(1);
        }
        if (exit_code != nullptr) {
          *exit_code = static_cast<int>(code);
        }
        return true;
      }
      if (GetTickCount64() >= deadline) {
        return false;
      }
      Sleep(1);
    }
  }

  void Terminate() {
    if (process_ != nullptr && ProcessStillActive(process_)) {
      TerminateProcess(process_, 1);
      WaitForSingleObject(process_, 3000);
    }
  }

  const std::string& stderr_raw() const { return stderr_raw_; }
  std::string TakeStdoutPending() {
    std::string result = std::move(stdout_pending_);
    stdout_pending_.clear();
    return result;
  }
  void ClearPendingOutput() {
    stdout_pending_.clear();
    stderr_raw_.clear();
  }

 private:
  static void SetError(std::string* error, const std::string& message) {
    if (error != nullptr) {
      *error = message;
    }
  }

  static void CloseChildHandles(HANDLE first, HANDLE second, HANDLE third) {
    if (first != nullptr) CloseHandle(first);
    if (second != nullptr) CloseHandle(second);
    if (third != nullptr) CloseHandle(third);
  }

  void DrainPipe(HANDLE handle, std::string* destination, bool* closed) {
    if (handle == nullptr || *closed) {
      return;
    }
    for (;;) {
      DWORD available = 0;
      if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr)) {
        const DWORD error = GetLastError();
        if (error == ERROR_BROKEN_PIPE || error == ERROR_PIPE_NOT_CONNECTED ||
            error == ERROR_NO_DATA) {
          *closed = true;
        }
        return;
      }
      if (available == 0) {
        return;
      }
      char buffer[4096];
      DWORD wanted = available;
      if (wanted > sizeof(buffer)) {
        wanted = static_cast<DWORD>(sizeof(buffer));
      }
      DWORD received = 0;
      if (!ReadFile(handle, buffer, wanted, &received, nullptr) ||
          received == 0) {
        *closed = true;
        return;
      }
      destination->append(buffer, received);
    }
  }

  void PumpAvailable() {
    if (out_read_ != nullptr) {
      DrainPipe(out_read_, &stdout_pending_, &out_closed_);
    }
    if (err_read_ != nullptr) {
      DrainPipe(err_read_, &stderr_raw_, &err_closed_);
    }
  }

  void CleanupHandlesOnly() {
    if (in_write_ != nullptr) {
      CloseHandle(in_write_);
      in_write_ = nullptr;
    }
    if (out_read_ != nullptr) {
      CloseHandle(out_read_);
      out_read_ = nullptr;
    }
    if (err_read_ != nullptr) {
      CloseHandle(err_read_);
      err_read_ = nullptr;
    }
    if (process_ != nullptr) {
      WaitForSingleObject(process_, 1000);
      CloseHandle(process_);
      process_ = nullptr;
    }
  }

  void Cleanup() {
    CloseStdin();
    if (process_ != nullptr && ProcessStillActive(process_)) {
      TerminateProcess(process_, 1);
      WaitForSingleObject(process_, 3000);
    }
    if (out_read_ != nullptr) {
      CloseHandle(out_read_);
      out_read_ = nullptr;
    }
    if (err_read_ != nullptr) {
      CloseHandle(err_read_);
      err_read_ = nullptr;
    }
    if (process_ != nullptr) {
      CloseHandle(process_);
      process_ = nullptr;
    }
  }

  HANDLE in_write_ = nullptr;
  HANDLE out_read_ = nullptr;
  HANDLE err_read_ = nullptr;
  HANDLE process_ = nullptr;
  bool out_closed_ = false;
  bool err_closed_ = false;
  std::string stdout_pending_;
  std::string stderr_raw_;
};

struct RunResult {
  bool started = false;
  bool exited = false;
  int exit_code = -1;
  std::string out;
  std::string err;
};

inline RunResult RunProcess(const std::string& executable,
                            const std::vector<std::string>& arguments,
                            std::string_view input = {},
                            uint32_t timeout_ms = 15000) {
  RunResult result;
  ChildProcess process;
  std::string error;
  if (!process.Start(executable, arguments, &error)) {
    result.err = error;
    return result;
  }
  result.started = true;
  if (!input.empty() && !process.WriteAll(input)) {
    result.err = "stdin write failed";
    process.Terminate();
    return result;
  }
  process.CloseStdin();
  if (!process.ReadAllUntilExit(timeout_ms, {}, &result.exit_code,
                                &result.out, &result.err)) {
    process.Terminate();
    result.err += "\nprocess timed out";
    return result;
  }
  result.exited = true;
  return result;
}

class McpClient {
 public:
  int next_id = 1;

  bool Start(const std::vector<std::string>& arguments,
             std::string* error = nullptr) {
    return process_.Start(WY_MCP_CLI_PATH, arguments, error);
  }

  bool WriteLine(std::string_view line) { return process_.WriteLine(line); }

  bool SendNotification(const std::string& method, const JsonValue& params) {
    JsonValue notification = JsonValue::Object(
        {{"jsonrpc", "2.0"}, {"method", method}, {"params", params}});
    return process_.WriteLine(SerializeJson(notification));
  }

  bool SendRequestWithId(int id, const std::string& method,
                         const JsonValue& params, JsonValue* response,
                         uint32_t timeout_ms = 10000,
                         const std::function<void()>& tick = {},
                         bool* timed_out = nullptr) {
    JsonValue request = JsonValue::Object(
        {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}});
    if (!params.IsNull()) {
      request.Set("params", params);
    }
    if (!process_.WriteLine(SerializeJson(request))) {
      return false;
    }
    std::string line;
    if (!process_.ReadLine(&line, timeout_ms, tick, timed_out)) {
      return false;
    }
    if (!ParseDoc(line, response)) {
      return false;
    }
    return true;
  }

  bool SendRequest(const std::string& method, const JsonValue& params,
                   JsonValue* response, uint32_t timeout_ms = 10000,
                   const std::function<void()>& tick = {},
                   bool* timed_out = nullptr) {
    const int id = next_id++;
    return SendRequestWithId(id, method, params, response, timeout_ms, tick,
                             timed_out);
  }

  bool ReadResponse(JsonValue* response, uint32_t timeout_ms = 10000,
                    const std::function<void()>& tick = {},
                    bool* timed_out = nullptr) {
    std::string line;
    if (!process_.ReadLine(&line, timeout_ms, tick, timed_out)) {
      return false;
    }
    return ParseDoc(line, response);
  }

  bool Initialize(const std::function<void()>& tick = {},
                  JsonValue* result_out = nullptr,
                  const std::string& protocol_version = "2025-11-25") {
    JsonValue params = JsonValue::Object(
        {{"protocolVersion", protocol_version},
         {"capabilities", JsonValue::Object({})},
         {"clientInfo",
          JsonValue::Object({{"name", "wenyi-mcp-test"}, {"version", "1.0"}})}});
    JsonValue response;
    if (!SendRequest("initialize", params, &response, 10000, tick)) {
      return false;
    }
    const JsonValue* result = response.Find("result");
    if (result == nullptr || !result->IsObject()) {
      return false;
    }
    if (!SendNotification("notifications/initialized",
                          JsonValue::Object({}))) {
      return false;
    }
    if (result_out != nullptr) {
      *result_out = *result;
    }
    return true;
  }

  bool CallTool(const std::string& name, const JsonValue& arguments,
                JsonValue* response, uint32_t timeout_ms = 10000,
                const std::function<void()>& tick = {},
                bool* timed_out = nullptr) {
    JsonValue params = JsonValue::Object(
        {{"name", name}, {"arguments", arguments}});
    return SendRequest("tools/call", params, response, timeout_ms, tick,
                       timed_out);
  }

  bool CloseClean(int* exit_code = nullptr, uint32_t timeout_ms = 8000,
                  const std::function<void()>& tick = {}) {
    process_.CloseStdin();
    return process_.WaitExit(timeout_ms, exit_code, tick);
  }

  void Terminate() { process_.Terminate(); }
  bool IsRunning() const { return process_.IsRunning(); }
  ChildProcess& process() { return process_; }
  const std::string& stderr_raw() const { return process_.stderr_raw(); }

 private:
  ChildProcess process_;
};

inline bool DecodeToolCall(const JsonValue& response, JsonValue* structured,
                           bool* is_error) {
  if (!response.IsObject() || response.Find("error") != nullptr) {
    return false;
  }
  const JsonValue* result = response.Find("result");
  if (result == nullptr || !result->IsObject()) {
    return false;
  }
  const JsonValue* structured_content = result->Find("structuredContent");
  if (structured_content == nullptr || !structured_content->IsObject()) {
    return false;
  }
  bool error_flag = false;
  if (!GetBool(*result, "isError", &error_flag)) {
    return false;
  }
  const JsonValue* content = result->Find("content");
  if (content == nullptr || !content->IsArray() ||
      content->array.size() != 1 || !content->array[0].IsObject()) {
    return false;
  }
  std::string type;
  std::string text;
  if (!GetString(content->array[0], "type", &type) || type != "text" ||
      !GetString(content->array[0], "text", &text)) {
    return false;
  }
  JsonValue parsed_text;
  if (!ParseDoc(text, &parsed_text)) {
    return false;
  }
  if (!JsonEqual(parsed_text, *structured_content)) {
    return false;
  }
  *structured = *structured_content;
  *is_error = error_flag;
  return true;
}

inline int RpcErrorCode(const JsonValue& response) {
  if (!response.IsObject()) {
    return 0;
  }
  const JsonValue* error = response.Find("error");
  if (error == nullptr || !error->IsObject()) {
    return 0;
  }
  int64_t code = 0;
  if (!GetInt64(*error, "code", &code)) {
    return 0;
  }
  return static_cast<int>(code);
}

inline std::string RpcErrorDataCode(const JsonValue& response) {
  if (!response.IsObject()) {
    return {};
  }
  const JsonValue* error = response.Find("error");
  if (error == nullptr || !error->IsObject()) {
    return {};
  }
  const JsonValue* data = error->Find("data");
  if (data == nullptr || !data->IsObject()) {
    return {};
  }
  std::string code;
  GetString(*data, "code", &code);
  return code;
}

inline bool ToolEnvelope(const JsonValue& response, JsonValue* structured,
                         bool* is_error) {
  return DecodeToolCall(response, structured, is_error);
}

inline bool ToolResult(const JsonValue& structured, JsonValue* result) {
  const JsonValue* field = structured.Find("result");
  if (field == nullptr) {
    return false;
  }
  *result = *field;
  return true;
}

inline bool ToolDenied(const JsonValue& response, const std::string& code) {
  JsonValue structured;
  bool is_error = false;
  if (!DecodeToolCall(response, &structured, &is_error) || !is_error) {
    return false;
  }
  const JsonValue* error = structured.Find("error");
  if (error == nullptr || !error->IsObject()) {
    return false;
  }
  std::string actual;
  return GetString(*error, "code", &actual) && actual == code;
}

inline JsonValue ToolArguments(
    std::initializer_list<std::pair<std::string, JsonValue>> members) {
  return JsonValue::Object(members);
}

class TempDir {
 public:
  explicit TempDir(const std::string& prefix) {
    static int counter = 0;
    ++counter;
    std::error_code error;
    root_ = fs::temp_directory_path(error) /
            (prefix + "-" + std::to_string(GetCurrentProcessId()) + "-" +
             std::to_string(counter));
    fs::remove_all(root_, error);
    fs::create_directories(root_, error);
  }
  ~TempDir() {
    std::error_code error;
    fs::remove_all(root_, error);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  const fs::path& path() const { return root_; }

 private:
  fs::path root_;
};

inline void WriteTinyBmp(const fs::path& path) {
  unsigned char bmp[58] = {};
  bmp[0] = 'B';
  bmp[1] = 'M';
  bmp[2] = 58;
  bmp[10] = 54;
  bmp[14] = 40;
  bmp[18] = 1;
  bmp[22] = 1;
  bmp[26] = 1;
  bmp[28] = 24;
  bmp[34] = 4;
  bmp[54] = 0x10;
  bmp[55] = 0x20;
  bmp[56] = 0x30;
  WriteFileString(path, std::string_view(reinterpret_cast<const char*>(bmp),
                                         sizeof(bmp)));
}

inline bool FileStartsWith(const fs::path& path, std::string_view prefix) {
  std::string content;
  if (!ReadFileString(path, &content)) {
    return false;
  }
  return content.size() >= prefix.size() &&
         content.compare(0, prefix.size(), prefix) == 0;
}

inline std::string Utf8ToLowerPath(const fs::path& path) {
  return LowerAscii(path.generic_string());
}

}  // namespace mcp_test

#endif  // WENYI_TESTS_PLATFORM_MCP_TEST_SUPPORT_H_
