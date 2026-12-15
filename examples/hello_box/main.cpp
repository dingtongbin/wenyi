// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <iostream>
#include <string>

#include "wenyi/wenyi.hpp"

int main() {
  wy::Config config;
  config.width = 800;
  config.height = 600;
  config.headless = true;
  auto document = wy::Document::create(config);
  if (!document) {
    std::cerr << "failed to create wenyi: " << document.error().message << "\n";
    return 1;
  }

  auto root = document->root();
  auto panel = document->div(root, wy::Style{}.padding(24).gap(12).background(0x111827ff));
  panel.set_debug_name("main-panel");

  auto title = wy::span(panel, "Hello, wenyi", wy::TextStyle{}.size(28).color(0xffffffff));
  title.set_debug_name("title").set_estimated_size(220.0f, 32.0f);

  auto canvas = wy::canvas(panel, wy::Document::CanvasDesc{wy::Style{}.height(120)});
  canvas.begin();
  canvas.rect({0, 0, 220, 64}, 12).fill(0x2563ebff);
  canvas.circle(280, 32, 24).fill(0x22c55eff);
  canvas.end();

  const wy_frame_id frame = document->commit();
  std::cout << "committed frame: " << frame << "\n";
  auto dump = document->dump_tree();
  std::cout << (dump ? dump->text() : "{}") << "\n";
  return 0;
}
