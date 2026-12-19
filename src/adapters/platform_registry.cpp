// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "adapters/platform_registry.h"

#include "adapters/c_adapter_registry.h"
#include "adapters/c_platform_adapter.h"

#if defined(WY_HAVE_SDL3)
#include "adapters/sdl3/sdl3_platform_adapter.h"
#endif

namespace wenyi {

// Implemented by the built-in adapter unit.
std::unique_ptr<PlatformAdapter> CreateHeadlessPlatformAdapter();

bool PlatformAdapterRegistry::Register(std::string_view id, PlatformAdapterFactory factory) {
  if (id.empty() || factory == nullptr || Contains(id)) {
    return false;
  }
  entries_.push_back(Entry{std::string(id), factory});
  return true;
}

PlatformAdapterFactory PlatformAdapterRegistry::Find(std::string_view id) const {
  for (const Entry& entry : entries_) {
    if (std::string_view(entry.id) == id) {
      return entry.factory;
    }
  }
  return nullptr;
}

std::unique_ptr<PlatformAdapter> PlatformAdapterRegistry::Create(std::string_view id) const {
  const PlatformAdapterFactory factory = Find(id);
  return factory != nullptr ? factory() : nullptr;
}

std::unique_ptr<PlatformAdapter> PlatformAdapterRegistry::CreateAuto() const {
  for (const Entry& entry : entries_) {
    if (entry.factory == nullptr) {
      continue;
    }
    std::unique_ptr<PlatformAdapter> adapter = entry.factory();
    if (adapter != nullptr && adapter->available()) {
      return adapter;
    }
  }
  return nullptr;
}

const PlatformAdapterRegistry& BuiltinPlatformAdapterRegistry() {
  static const PlatformAdapterRegistry registry = [] {
    PlatformAdapterRegistry builtins;
#if defined(WY_HAVE_SDL3)
#if defined(__ANDROID__)
    // Android registers the dedicated profile first so auto-selection reports
    // platform_id "android" and PlatformKind::kAndroid; "sdl3" remains an alias.
    builtins.Register("android", &CreateSdl3PlatformAdapter);
    builtins.Register("sdl3", &CreateSdl3PlatformAdapter);
#else
    builtins.Register("sdl3", &CreateSdl3PlatformAdapter);
#endif
#endif
    builtins.Register("headless", &CreateHeadlessPlatformAdapter);
    return builtins;
  }();
  return registry;
}

std::unique_ptr<PlatformAdapter> SelectPlatformAdapter(bool headless) {
  const PlatformAdapterRegistry& registry = BuiltinPlatformAdapterRegistry();
  if (headless) {
    return registry.Create("headless");
  }
  std::unique_ptr<PlatformAdapter> adapter = registry.CreateAuto();
  if (adapter == nullptr) {
    adapter = registry.Create("headless");
  }
  return adapter;
}

std::unique_ptr<PlatformAdapter> CreatePlatformAdapterById(std::string_view id) {
  const PlatformAdapterRegistry& builtin = BuiltinPlatformAdapterRegistry();
  if (builtin.Contains(id)) {
    return builtin.Create(id);
  }
  const wy_platform_adapter* adapter = FindCPlatformAdapter(id);
  if (adapter != nullptr) {
    return CreateCPlatformAdapter(*adapter);
  }
  return nullptr;
}

}  // namespace wenyi
