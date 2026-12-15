// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "adapters/platform_adapter.h"
#include "platform/system_font.h"

namespace wenyi {
namespace {

// Deterministic no-window platform used by headless contexts and tests. It
// reports DPI 1.0 and accepts no native window, which is the correct contract
// for a context that never presents to a display.
class HeadlessPlatformAdapter final : public PlatformAdapter {
 public:
  const char* id() const override { return "headless"; }
  PlatformKind kind() const override { return PlatformKind::kNone; }
  bool available() const override { return true; }

  bool initialize() override { return true; }
  void shutdown() override {}

  void* create_window(const PlatformWindowDesc& /*desc*/) override { return nullptr; }
  void destroy_window(void* /*window*/) override {}
  void set_window_title(void* /*window*/, const char* /*title*/) override {}
  void show_window(void* /*window*/, bool /*show*/) override {}
  void maximize_window(void* /*window*/) override {}
  void set_fullscreen(void* /*window*/, bool /*fullscreen*/) override {}
  bool window_surface(void* /*window*/, PlatformSurface* /*out*/) override { return false; }
  bool window_dpi(void* /*window*/, PlatformDpi* /*out*/) override { return false; }
  bool window_minimized(void* /*window*/) override { return false; }
  void minimize_window(void* /*window*/) override {}
  void restore_window(void* /*window*/) override {}
  uint32_t window_count() const override { return 0; }
  void* window_at(uint32_t /*index*/) const override { return nullptr; }
  uint32_t display_count() const override { return 0; }
  bool display_info(uint32_t /*index*/, PlatformDisplayInfo* /*out*/) const override {
    return false;
  }
  bool window_display(void* /*window*/, PlatformDisplayInfo* /*out*/) const override {
    return false;
  }

  bool poll_event(void* /*window*/, PlatformEvent* /*out*/) override { return false; }

  // Headless contexts still need the OS fallback chain for deterministic text
  // layout/raster tests; they simply own no window.
  PlatformFontDiscovery discover_fonts() override {
    PlatformFontDiscovery result;
    result.fallback_paths = platform::SystemFontFallbackCandidates();
    return result;
  }

  bool start_text_input(void* /*window*/, int32_t /*input_scope*/, bool /*secure*/) override {
    return false;
  }
  void stop_text_input(void* /*window*/) override {}
  bool text_input_active(void* /*window*/) override { return false; }
  bool set_text_input_area(void* /*window*/, const PlatformImeRect& /*rect*/,
                           int32_t /*cursor*/) override {
    return false;
  }
};

}  // namespace

std::unique_ptr<PlatformAdapter> CreateHeadlessPlatformAdapter() {
  return std::make_unique<HeadlessPlatformAdapter>();
}

}  // namespace wenyi
