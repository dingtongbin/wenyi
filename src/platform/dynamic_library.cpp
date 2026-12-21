// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "platform/dynamic_library.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace wenyi::platform {

void* OpenDynamicLibrary(const char* const* names, size_t count) {
  if (names == nullptr) {
    return nullptr;
  }
  for (size_t index = 0; index < count; ++index) {
    if (names[index] == nullptr) {
      continue;
    }
#if defined(_WIN32)
    HMODULE module = LoadLibraryA(names[index]);
#else
    void* module = dlopen(names[index], RTLD_LAZY);
#endif
    if (module != nullptr) {
      return module;
    }
  }
  return nullptr;
}

void* LoadSymbol(void* library, const char* name) {
  if (library == nullptr || name == nullptr) {
    return nullptr;
  }
#if defined(_WIN32)
  return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name));
#else
  return dlsym(library, name);
#endif
}

void CloseDynamicLibrary(void* library) {
  if (library == nullptr) {
    return;
  }
#if defined(_WIN32)
  FreeLibrary(static_cast<HMODULE>(library));
#else
  dlclose(library);
#endif
}

}  // namespace wenyi::platform
