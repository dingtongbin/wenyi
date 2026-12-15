// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/render_backend_registry.h"

#include "adapters/c_adapter_registry.h"
#include "adapters/c_render_backend.h"
#include "render/render_backend.h"

namespace wenyi {

bool RenderBackendRegistry::Register(std::string_view id, RenderBackendFactory factory) {
  if (id.empty() || factory == nullptr || Contains(id)) {
    return false;
  }
  entries_.push_back(Entry{std::string(id), factory});
  return true;
}

RenderBackendFactory RenderBackendRegistry::Find(std::string_view id) const {
  for (const Entry& entry : entries_) {
    if (std::string_view(entry.id) == id) {
      return entry.factory;
    }
  }
  return nullptr;
}

std::unique_ptr<RenderBackend> RenderBackendRegistry::Create(std::string_view id) const {
  const RenderBackendFactory factory = Find(id);
  return factory != nullptr ? factory() : nullptr;
}

std::unique_ptr<RenderBackend> RenderBackendRegistry::CreateAuto() const {
  for (const Entry& entry : entries_) {
    if (entry.factory == nullptr) {
      continue;
    }
    std::unique_ptr<RenderBackend> backend = entry.factory();
    if (backend != nullptr && backend->available()) {
      return backend;
    }
  }
  return nullptr;
}

const RenderBackendRegistry& BuiltinRenderBackendRegistry() {
  static const RenderBackendRegistry registry = [] {
    RenderBackendRegistry builtins;
    builtins.Register("software", &CreateSoftwareBackend);
    builtins.Register("gpu", &CreateGpuBackend);
    return builtins;
  }();
  return registry;
}

std::unique_ptr<RenderBackend> CreateRenderBackendById(std::string_view id) {
  const RenderBackendRegistry& builtin = BuiltinRenderBackendRegistry();
  if (builtin.Contains(id)) {
    return builtin.Create(id);
  }
  const wy_render_backend_adapter* adapter = FindCRenderBackendAdapter(id);
  if (adapter != nullptr) {
    return CreateCRenderBackend(*adapter);
  }
  return nullptr;
}

}  // namespace wenyi
