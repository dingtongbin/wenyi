// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "adapters/platform_adapter.h"

namespace wenyi {

// Internal registry that maps stable platform IDs to adapter factories. Core
// resolves a platform through this registry at context creation instead of
// including a window-system header.
//
// Registration is expected during static initialization and is not
// synchronized. Lookup is read-only and safe to call concurrently once the
// registry is immutable, which is the case for BuiltinPlatformAdapterRegistry().
class PlatformAdapterRegistry {
 public:
  PlatformAdapterRegistry() = default;
  PlatformAdapterRegistry(const PlatformAdapterRegistry&) = delete;
  PlatformAdapterRegistry& operator=(const PlatformAdapterRegistry&) = delete;
  PlatformAdapterRegistry(PlatformAdapterRegistry&&) = default;
  PlatformAdapterRegistry& operator=(PlatformAdapterRegistry&&) = default;

  // Registers `factory` under `id`. Empty ids, empty factories, and duplicate
  // ids are rejected without changing the registry.
  bool Register(std::string_view id, PlatformAdapterFactory factory);

  PlatformAdapterFactory Find(std::string_view id) const;
  bool Contains(std::string_view id) const { return Find(id) != nullptr; }

  // Creates an adapter by explicit id. Returns nullptr for an unknown id.
  std::unique_ptr<PlatformAdapter> Create(std::string_view id) const;

  // Selects the first available adapter in registration order.
  std::unique_ptr<PlatformAdapter> CreateAuto() const;

  std::size_t size() const { return entries_.size(); }

 private:
  struct Entry {
    std::string id;
    PlatformAdapterFactory factory = nullptr;
  };

  std::vector<Entry> entries_;
};

// Built-in registry: "sdl3" first when the SDL3 adapter is compiled in, then
// "headless". AUTO therefore prefers the native adapter and falls back to the
// headless adapter for deterministic tests.
const PlatformAdapterRegistry& BuiltinPlatformAdapterRegistry();

// Context-creation selection. A headless config explicitly selects "headless";
// otherwise the documented AUTO order is used. Returns nullptr only when the
// registry is empty, which is a build defect.
std::unique_ptr<PlatformAdapter> SelectPlatformAdapter(bool headless);

// Resolves an explicit platform ID against the built-in registry first, then
// against registered C adapters. Returns nullptr for an unknown ID.
std::unique_ptr<PlatformAdapter> CreatePlatformAdapterById(std::string_view id);

}  // namespace wenyi
