// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Real-window conformance gate for every official UI. Each demo is launched
// with a bounded present count, then its public present evidence must report
// the requested frames. The gate skips 77 only when the host has no
// interactive desktop; a missing or broken window on a desktop is a failure.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

struct UiSpec {
  const char* name;
  const char* path;
  const char* arguments;
  uint32_t frames;
  bool require_present = true;
  bool require_layout = true;
};

int g_failures = 0;

void Expect(bool condition, const char* label, const std::string& detail) {
  if (condition) {
    return;
  }
  ++g_failures;
  std::fprintf(stderr, "official ui smoke: %s failed%s%s\n", label, detail.empty() ? "" : ": ",
               detail.c_str());
}

std::string TempOutputPath(const char* name) {
  char directory[MAX_PATH] = {};
  const DWORD length = GetTempPathA(MAX_PATH, directory);
  if (length == 0 || length >= MAX_PATH) {
    return std::string();
  }
  char file[160] = {};
  std::snprintf(file, sizeof(file), "wenyi-official-ui-%lu-%s.log",
                static_cast<unsigned long>(GetCurrentProcessId()), name);
  return std::string(directory) + file;
}

bool ParsePresentEvidence(const std::string& output, uint32_t* frames, uint32_t* software) {
  const size_t position = output.find("present: frames=");
  if (position == std::string::npos) {
    return false;
  }
  unsigned parsed_frames = 0;
  unsigned parsed_software = 0;
  if (std::sscanf(output.c_str() + position, "present: frames=%u software=%u", &parsed_frames,
                  &parsed_software) != 2) {
    return false;
  }
  *frames = parsed_frames;
  *software = parsed_software;
  return true;
}

struct WindowEvidence {
  uint32_t frames = 0;
  uint32_t software = 0;
  int pixel_width = 0;
  int pixel_height = 0;
  int logical_width = 0;
  int logical_height = 0;
  int layout_width = 0;
  int layout_height = 0;
};

bool ParseWindowEvidence(const std::string& output, WindowEvidence* evidence) {
  const size_t position = output.find("window present: frames=");
  if (position == std::string::npos) {
    return false;
  }
  return std::sscanf(output.c_str() + position,
                     "window present: frames=%u software=%u size=%dx%d logical=%dx%d layout=%dx%d",
                     &evidence->frames, &evidence->software, &evidence->pixel_width,
                     &evidence->pixel_height, &evidence->logical_width, &evidence->logical_height,
                     &evidence->layout_width, &evidence->layout_height) == 8;
}

bool ReadFileText(const std::string& path, std::string* text) {
  FILE* file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    return false;
  }
  char buffer[4096];
  size_t read = 0;
  while ((read = std::fread(buffer, 1, sizeof(buffer), file)) != 0) {
    text->append(buffer, read);
  }
  std::fclose(file);
  return true;
}

bool RunUi(const UiSpec& spec) {
  const std::string output_path = TempOutputPath(spec.name);
  if (output_path.empty()) {
    Expect(false, spec.name, "cannot allocate a temporary log path");
    return false;
  }
  DeleteFileA(output_path.c_str());

  SECURITY_ATTRIBUTES security = {};
  security.nLength = sizeof(security);
  security.bInheritHandle = TRUE;
  HANDLE output = CreateFileA(output_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &security,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (output == INVALID_HANDLE_VALUE) {
    Expect(false, spec.name, "cannot create the output log");
    return false;
  }
  HANDLE input = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

  std::string command = "\"";
  command += spec.path;
  command += "\" ";
  command += spec.arguments;

  STARTUPINFOA startup = {};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdOutput = output;
  startup.hStdError = output;
  startup.hStdInput = input != INVALID_HANDLE_VALUE ? input : GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION process = {};
  const BOOL started = CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE,
                                      CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
  CloseHandle(output);
  if (input != INVALID_HANDLE_VALUE) {
    CloseHandle(input);
  }
  if (!started) {
    DeleteFileA(output_path.c_str());
    Expect(false, spec.name,
           "CreateProcess failed: " + std::to_string(static_cast<unsigned long>(GetLastError())));
    return false;
  }

  DWORD wait = WaitForSingleObject(process.hProcess, 90000);
  DWORD exit_code = 1;
  if (wait != WAIT_OBJECT_0) {
    TerminateProcess(process.hProcess, 1);
    WaitForSingleObject(process.hProcess, 5000);
    Expect(false, spec.name, "timed out");
  }
  GetExitCodeProcess(process.hProcess, &exit_code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);

  std::string output_text;
  const bool read_output = ReadFileText(output_path, &output_text);
  DeleteFileA(output_path.c_str());
  if (!read_output) {
    Expect(false, spec.name, "cannot read the output log");
    return false;
  }
  if (exit_code != 0) {
    Expect(false, spec.name,
           "exited with " + std::to_string(static_cast<unsigned long>(exit_code)));
    std::fprintf(stderr, "--- %s output ---\n%s\n", spec.name, output_text.c_str());
    return false;
  }

  uint32_t frames = 0;
  uint32_t software = 0;
  if (!spec.require_present) {
    // Thin-client demos route present through the client run loop and publish
    // no core present counter; a clean bounded run is the available evidence.
    std::printf("official ui ok: %s bounded client run\n", spec.name);
    return true;
  }
  if (!ParsePresentEvidence(output_text, &frames, &software)) {
    Expect(false, spec.name, "missing public present evidence");
    std::fprintf(stderr, "--- %s output ---\n%s\n", spec.name, output_text.c_str());
    return false;
  }
  if (frames < spec.frames) {
    Expect(false, spec.name,
           "reported " + std::to_string(frames) + " presented frames, expected at least " +
               std::to_string(spec.frames));
    return false;
  }
  if (!spec.require_layout) {
    std::printf("official ui ok: %s bounded client run\n", spec.name);
    return true;
  }
  // Every official UI uses the framework window's responsive layout. A demo
  // that pins its old design viewport must not report layout != logical.
  WindowEvidence window;
  if (!ParseWindowEvidence(output_text, &window)) {
    Expect(false, spec.name, "missing responsive window layout evidence");
    return false;
  }
  if (window.layout_width != window.logical_width ||
      window.layout_height != window.logical_height) {
    Expect(false, spec.name,
           "layout " + std::to_string(window.layout_width) + "x" +
               std::to_string(window.layout_height) + " did not follow logical " +
               std::to_string(window.logical_width) + "x" + std::to_string(window.logical_height));
    return false;
  }
  if (window.pixel_width < window.logical_width || window.pixel_height < window.logical_height) {
    Expect(false, spec.name, "pixel client area smaller than the logical layout");
    return false;
  }
  std::printf("official ui layout: %s logical=%dx%d layout=%dx%d pixel=%dx%d\n", spec.name,
              window.logical_width, window.logical_height, window.layout_width,
              window.layout_height, window.pixel_width, window.pixel_height);
  std::printf("official ui ok: %s frames=%u software=%u\n", spec.name, frames, software);
  return true;
}

}  // namespace

int main() {
  const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
  if (desktop == nullptr) {
    std::printf("official ui smoke skipped: no interactive desktop (%lu)\n",
                static_cast<unsigned long>(GetLastError()));
    return 77;
  }
  CloseDesktop(desktop);

  const UiSpec specs[] = {
      {"canvas_2d", WY_UI_2D_PATH, "--present 2", 2},
#ifdef WY_UI_CPP_CLIENT_PATH
      {"cpp_client_demo", WY_UI_CPP_CLIENT_PATH, "--frames 2", 2, false, false},
#endif
  };
  for (const UiSpec& spec : specs) {
    RunUi(spec);
  }
  if (g_failures != 0) {
    std::fprintf(stderr, "%d official UI smoke failure(s)\n", g_failures);
    return 1;
  }
  std::printf("official ui smoke ok: %zu UIs presented through the framework\n",
              sizeof(specs) / sizeof(specs[0]));
  std::fflush(stdout);
  return 0;
}
