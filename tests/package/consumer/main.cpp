// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0

#include <cstdio>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/ui.hpp"

int main() {
  wenyi::ui::ApplicationOptions options;
  options.headless = true;
  options.width = 64;
  options.height = 64;
  auto application = wenyi::ui::Application::create(options);
  if (!application) {
    std::fprintf(stderr, "package consumer: context create failed\n");
    return 1;
  }
  if (!application->runtime().valid()) {
    std::fprintf(stderr, "package consumer: runtime create failed\n");
    return 1;
  }
  const auto runtime_info = application->runtime().info();
  if (!runtime_info.ok()) {
    std::fprintf(stderr, "package consumer: runtime info failed\n");
    return 1;
  }
  wenyi::ui::State<int> count{0};
  count.set(2);
  if (!count.runtime_backed() || count.get() != 2) {
    std::fprintf(stderr, "package consumer: runtime-backed state failed\n");
    return 1;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 64;
  window_options.native.height = 64;
  window_options.native.hidden = true;
  auto window = application->create_window(window_options);
  if (!window) {
    std::fprintf(stderr, "package consumer: window create failed\n");
    return 1;
  }
  auto root = window->root();
  wenyi::ui::Button button(root, "Package");
  if (!button.valid()) {
    std::fprintf(stderr, "package consumer: component create failed\n");
    return 1;
  }
  std::printf("package consumer ok\n");
  return 0;
}
