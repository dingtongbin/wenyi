// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "adapters/c_adapter_registry.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace wenyi {
namespace {

struct PlatformEntry {
  std::string id;
  wy_platform_adapter adapter;
};

struct BackendEntry {
  std::string id;
  wy_render_backend_adapter adapter;
};

std::mutex& RegistryMutex() {
  static std::mutex mutex;
  return mutex;
}

std::vector<std::unique_ptr<PlatformEntry>>& PlatformEntries() {
  static std::vector<std::unique_ptr<PlatformEntry>> entries;
  return entries;
}

std::vector<std::unique_ptr<BackendEntry>>& BackendEntries() {
  static std::vector<std::unique_ptr<BackendEntry>> entries;
  return entries;
}

bool PlatformGroupComplete(const wy_platform_adapter& adapter) {
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_WINDOW) != 0) {
    if (adapter.create_window == nullptr || adapter.destroy_window == nullptr ||
        adapter.set_window_title == nullptr || adapter.show_window == nullptr ||
        adapter.minimize_window == nullptr || adapter.restore_window == nullptr ||
        adapter.maximize_window == nullptr || adapter.set_fullscreen == nullptr ||
        adapter.resize_window == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_ENUMERATION) != 0) {
    if (adapter.window_count == nullptr || adapter.window_at == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_SURFACE) != 0) {
    if (adapter.create_surface == nullptr || adapter.destroy_surface == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_DISPLAY) != 0) {
    if (adapter.display_count == nullptr || adapter.display_info == nullptr ||
        adapter.window_display == nullptr || adapter.window_dpi == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_IME) != 0) {
    if (adapter.start_text_input == nullptr || adapter.stop_text_input == nullptr ||
        adapter.text_input_active == nullptr || adapter.set_text_input_area == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_EVENTS) != 0) {
    if (adapter.poll_event == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_SOFTWARE_PRESENT) != 0) {
    if (adapter.present_software == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_CURSOR) != 0) {
    if (adapter.set_cursor == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_POINTER_CAPTURE) != 0) {
    if (adapter.set_pointer_capture == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_CLIPBOARD) != 0) {
    if (adapter.clipboard_read_text == nullptr || adapter.clipboard_write_text == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_DRAG_DROP) != 0 &&
      adapter.poll_event == nullptr) {
    // Drop payloads are delivered through poll_event; the group cannot stand
    // without an event route.
    return false;
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_FILE_DIALOG) != 0) {
    if (adapter.open_file_dialog == nullptr || adapter.save_file_dialog == nullptr ||
        adapter.poll_file_dialog == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_MESSAGE_DIALOG) != 0) {
    if (adapter.show_message_dialog == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_SYSTEM_THEME) != 0) {
    if (adapter.get_system_theme == nullptr || adapter.poll_event == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_FONT_DISCOVERY) != 0) {
    if (adapter.get_fallback_fonts == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_PRESENT_MODE) != 0) {
    if (adapter.query_present_mode == nullptr) {
      return false;
    }
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_PIXEL_COORDINATES) != 0 &&
      (adapter.capabilities & (WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_DISPLAY)) !=
          (WY_PLATFORM_CAPABILITY_WINDOW | WY_PLATFORM_CAPABILITY_DISPLAY)) {
    // Pixel-coordinate scaling needs window creation and window_dpi.
    return false;
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_PARENTING) != 0 &&
      adapter.set_window_parent == nullptr) {
    return false;
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_MODAL) != 0 &&
      adapter.set_window_modal == nullptr) {
    return false;
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_FOCUS) != 0 &&
      (adapter.window_focused == nullptr || adapter.focus_window == nullptr ||
       adapter.raise_window == nullptr)) {
    return false;
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_CUSTOM_CHROME) != 0 &&
      (adapter.set_custom_chrome == nullptr || adapter.set_chrome_metrics == nullptr ||
       adapter.begin_window_drag == nullptr || adapter.show_system_menu == nullptr)) {
    return false;
  }
  if ((adapter.capabilities & WY_PLATFORM_CAPABILITY_WINDOW_BACKDROP) != 0 &&
      (adapter.window_backdrop_capabilities == nullptr || adapter.set_window_backdrop == nullptr)) {
    return false;
  }
  return true;
}

constexpr size_t kLegacyPlatformAdapterSize =
    offsetof(wy_platform_adapter, window_backdrop_capabilities);

size_t PlatformAdapterDeclaredSize(const wy_platform_adapter* adapter) {
  if (adapter == nullptr) {
    return 0;
  }
  return adapter->struct_size == 0 ? kLegacyPlatformAdapterSize : adapter->struct_size;
}

bool ValidPlatformAdapter(const wy_platform_adapter* adapter) {
  if (adapter == nullptr || adapter->id == nullptr || adapter->id[0] == '\0') {
    return false;
  }
  const size_t declared = PlatformAdapterDeclaredSize(adapter);
  if (declared < kLegacyPlatformAdapterSize) {
    return false;
  }
  wy_platform_adapter normalized = {};
  std::memcpy(&normalized, adapter, std::min<size_t>(declared, sizeof(normalized)));
  return PlatformGroupComplete(normalized);
}

bool ValidBackendAdapter(const wy_render_backend_adapter* adapter) {
  if (adapter == nullptr || adapter->id == nullptr || adapter->id[0] == '\0') {
    return false;
  }
  if (adapter->struct_size != 0 && adapter->struct_size < sizeof(wy_render_backend_adapter)) {
    return false;
  }
  const uint32_t tiers = adapter->capabilities & WY_BACKEND_CAPABILITY_TIER_MASK;
  if ((tiers & (WY_BACKEND_CAPABILITY_SOFTWARE | WY_BACKEND_CAPABILITY_ACCELERATED)) == 0) {
    return false;
  }
  if ((tiers & WY_BACKEND_CAPABILITY_SOFTWARE) != 0 && adapter->render_software == nullptr) {
    return false;
  }
  if ((tiers & WY_BACKEND_CAPABILITY_ACCELERATED) != 0) {
    if (adapter->attach_surface == nullptr || adapter->detach_surface == nullptr ||
        adapter->present == nullptr) {
      return false;
    }
  }
  if ((adapter->capabilities & WY_RENDER_CAP_PRESENT) != 0 &&
      (tiers & WY_BACKEND_CAPABILITY_ACCELERATED) == 0) {
    return false;
  }
  return true;
}

}  // namespace

wy_status RegisterCPlatformAdapter(const wy_platform_adapter* adapter) {
  if (!ValidPlatformAdapter(adapter)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (adapter->abi_version != WY_VERSION_PACKED) {
    return WY_ERR_UNSUPPORTED;
  }
  std::lock_guard<std::mutex> lock(RegistryMutex());
  for (const auto& entry : PlatformEntries()) {
    if (entry->id == adapter->id) {
      return WY_ERR_INVALID_STATE;
    }
  }
  auto entry = std::make_unique<PlatformEntry>();
  entry->id = adapter->id;
  entry->adapter = {};
  const size_t declared = PlatformAdapterDeclaredSize(adapter);
  std::memcpy(&entry->adapter, adapter, std::min<size_t>(declared, sizeof(entry->adapter)));
  entry->adapter.struct_size = sizeof(entry->adapter);
  entry->adapter.id = entry->id.c_str();
  PlatformEntries().push_back(std::move(entry));
  return WY_OK;
}

wy_status RegisterCRenderBackendAdapter(const wy_render_backend_adapter* adapter) {
  if (!ValidBackendAdapter(adapter)) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (adapter->abi_version != WY_VERSION_PACKED) {
    return WY_ERR_UNSUPPORTED;
  }
  std::lock_guard<std::mutex> lock(RegistryMutex());
  for (const auto& entry : BackendEntries()) {
    if (entry->id == adapter->id) {
      return WY_ERR_INVALID_STATE;
    }
  }
  auto entry = std::make_unique<BackendEntry>();
  entry->id = adapter->id;
  entry->adapter = *adapter;
  entry->adapter.id = entry->id.c_str();
  BackendEntries().push_back(std::move(entry));
  return WY_OK;
}

const wy_platform_adapter* FindCPlatformAdapter(std::string_view id) {
  std::lock_guard<std::mutex> lock(RegistryMutex());
  for (const auto& entry : PlatformEntries()) {
    if (entry->id == id) {
      return &entry->adapter;
    }
  }
  return nullptr;
}

const wy_render_backend_adapter* FindCRenderBackendAdapter(std::string_view id) {
  std::lock_guard<std::mutex> lock(RegistryMutex());
  for (const auto& entry : BackendEntries()) {
    if (entry->id == id) {
      return &entry->adapter;
    }
  }
  return nullptr;
}

}  // namespace wenyi

extern "C" wy_status wy_register_platform_adapter(const wy_platform_adapter* adapter) {
  return wenyi::RegisterCPlatformAdapter(adapter);
}

extern "C" wy_status wy_register_render_backend_adapter(const wy_render_backend_adapter* adapter) {
  return wenyi::RegisterCRenderBackendAdapter(adapter);
}
