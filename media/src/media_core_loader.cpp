// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "media_core_loader.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "platform/dynamic_library.h"

namespace wenyi::media {
namespace {

struct LoaderState {
  bool loaded = false;
  void* library = nullptr;
  MediaCoreLoadResult result;
};

LoaderState& State() {
  static LoaderState state;
  return state;
}

void SetFailure(LoaderState& state, const std::string& message) {
  state.loaded = false;
  state.library = nullptr;
  state.result.available = false;
  state.result.api = nullptr;
  state.result.backend_name.clear();
  state.result.error = message;
}

std::string ExecutableDirectory() {
#if defined(_WIN32)
  char buffer[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return std::string();
  }
  std::string path(buffer, length);
  const size_t slash = path.find_last_of("\\/");
  return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
#elif defined(__linux__)
  char buffer[4096] = {};
  const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
  if (length <= 0) {
    return std::string();
  }
  std::string path(buffer, static_cast<size_t>(length));
  const size_t slash = path.find_last_of('/');
  return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
#else
  return std::string();
#endif
}

std::vector<std::string> DefaultCandidates() {
  const std::string directory = ExecutableDirectory();
  std::vector<std::string> names;
#if defined(_WIN32)
  const char* bases[] = {"wenyi_media_core.dll", "libwenyi_media_core.dll"};
#elif defined(__APPLE__)
  const char* bases[] = {"libwenyi_media_core.dylib"};
#else
  const char* bases[] = {"libwenyi_media_core.so"};
#endif
  for (const char* base : bases) {
    if (!directory.empty()) {
      names.push_back(directory + base);
    }
  }
#if !defined(_WIN32)
  // Non-Windows loaders provide a platform library search path. Android app
  // processes expose /proc/self/exe as the zygote app_process path, so a bare
  // soname is the only way dlopen finds a core packaged in the APK native
  // library directory. Unix/macOS loaders use the same fallback after the
  // executable directory.
  for (const char* base : bases) {
    names.push_back(base);
  }
#endif
  return names;
}

bool HasRequiredFunctions(const wy_media_core_api* api) {
  return api->player_create != nullptr && api->player_destroy != nullptr &&
         api->set_source != nullptr && api->play != nullptr && api->pause != nullptr &&
         api->stop != nullptr && api->seek != nullptr && api->set_volume != nullptr &&
         api->set_muted != nullptr && api->set_loop != nullptr && api->set_rate != nullptr &&
         api->poll != nullptr && api->poll_frame != nullptr;
}

const wy_media_core_api* ValidateCandidate(void* library, std::string* out_error) {
  using GetApiFn = const wy_media_core_api*(WY_CALL*)(uint32_t);
  GetApiFn get_api = nullptr;
  static_assert(sizeof(GetApiFn) == sizeof(void*), "function pointer size mismatch");
  void* symbol = platform::LoadSymbol(library, "wy_media_core_get_api");
  std::memcpy(&get_api, &symbol, sizeof(get_api));
  if (get_api == nullptr) {
    *out_error = "media core library does not export wy_media_core_get_api";
    return nullptr;
  }
  const wy_media_core_api* api = get_api(WY_MEDIA_CORE_ABI_VERSION);
  if (api == nullptr) {
    *out_error = "media core rejected requested ABI version 1";
    return nullptr;
  }
  if (api->struct_size < WY_MEDIA_CORE_API_MIN_SIZE) {
    *out_error = "media core function table is smaller than WY_MEDIA_CORE_API_MIN_SIZE";
    return nullptr;
  }
  if (api->abi_version != WY_MEDIA_CORE_ABI_VERSION) {
    *out_error =
        "media core ABI mismatch: expected version 1, got " + std::to_string(api->abi_version);
    return nullptr;
  }
  if (!HasRequiredFunctions(api)) {
    *out_error = "media core function table is missing required entry points";
    return nullptr;
  }
  return api;
}

}  // namespace

const MediaCoreLoadResult& LoadMediaCore() {
  LoaderState& state = State();
  if (state.loaded && state.result.available) {
    return state.result;
  }
  state.result = MediaCoreLoadResult{};
  state.loaded = false;
  state.library = nullptr;

  const char* override_path = std::getenv("WENYI_MEDIA_CORE");
  std::vector<std::string> candidates;
  const bool has_override = override_path != nullptr && override_path[0] != '\0';
  if (has_override) {
    candidates.emplace_back(override_path);
  } else {
    candidates = DefaultCandidates();
  }
  if (candidates.empty()) {
    SetFailure(state,
               "media core unavailable: no WENYI_MEDIA_CORE or executable-directory "
               "default library name could be resolved");
    return state.result;
  }
  std::vector<const char*> names;
  names.reserve(candidates.size());
  for (const std::string& candidate : candidates) {
    names.push_back(candidate.c_str());
  }
  void* library = platform::OpenDynamicLibrary(names.data(), names.size());
  if (library == nullptr) {
    std::string message = "media core unavailable: could not load ";
    message += has_override ? "WENYI_MEDIA_CORE=" : "";
    message += has_override ? candidates.front() : candidates.front();
    SetFailure(state, message);
    return state.result;
  }
  std::string validation_error;
  const wy_media_core_api* api = ValidateCandidate(library, &validation_error);
  if (api == nullptr) {
    platform::CloseDynamicLibrary(library);
    SetFailure(state, "media core unavailable: " + validation_error);
    return state.result;
  }
  state.loaded = true;
  state.library = library;
  state.result.available = true;
  state.result.api = api;
  state.result.backend_name = api->name != nullptr && api->name[0] != '\0' ? api->name : "external";
  state.result.error.clear();
  return state.result;
}

}  // namespace wenyi::media
