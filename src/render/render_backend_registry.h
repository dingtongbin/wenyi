// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace wenyi {

class RenderBackend;

// Factory for one render backend implementation. The registry never owns a
// backend instance; it only owns the factory used to create one per context.
using RenderBackendFactory = std::unique_ptr<RenderBackend> (*)();

// Internal process-wide registry that maps stable backend IDs to factories.
// Core selects a backend through this registry instead of calling concrete
// factories directly, so a new adapter can be added without editing
// context.cpp.
//
// Registration is expected during static initialization and is not
// synchronized. Lookup is read-only and safe to call concurrently once the
// registry is immutable, which is the case for BuiltinRenderBackendRegistry().
class RenderBackendRegistry {
 public:
  RenderBackendRegistry() = default;
  RenderBackendRegistry(const RenderBackendRegistry&) = delete;
  RenderBackendRegistry& operator=(const RenderBackendRegistry&) = delete;
  RenderBackendRegistry(RenderBackendRegistry&&) = default;
  RenderBackendRegistry& operator=(RenderBackendRegistry&&) = default;

  // Registers `factory` under `id`. Empty ids, empty factories, and duplicate
  // ids are rejected without changing the registry.
  bool Register(std::string_view id, RenderBackendFactory factory);

  // Returns the registered factory for `id`, or nullptr when absent.
  RenderBackendFactory Find(std::string_view id) const;
  bool Contains(std::string_view id) const { return Find(id) != nullptr; }

  // Creates a backend by explicit id. Returns nullptr for an unknown id.
  std::unique_ptr<RenderBackend> Create(std::string_view id) const;

  // Selects the first backend whose factory reports available() == true in
  // registration order. This is a generic registry helper; the config-aware
  // WY_RENDERER_AUTO policy (headless determinism, driver-aware GPU preference
  // and software fallback) lives in core's SelectAutoRenderBackend().
  std::unique_ptr<RenderBackend> CreateAuto() const;

  std::size_t size() const { return entries_.size(); }

 private:
  struct Entry {
    std::string id;
    RenderBackendFactory factory = nullptr;
  };

  std::vector<Entry> entries_;
};

// Built-in registry containing the "software" and "gpu" factories by stable id.
// Registration order is software then gpu for generic CreateAuto() scans;
// renderer AUTO policy lives in core, not in this registry.
const RenderBackendRegistry& BuiltinRenderBackendRegistry();

// Resolves an explicit backend ID against the built-in registry first, then
// against registered C adapters. Returns nullptr for an unknown ID.
std::unique_ptr<RenderBackend> CreateRenderBackendById(std::string_view id);

}  // namespace wenyi
