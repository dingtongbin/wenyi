// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Headless software-rendering pixel acceptance for the public C++ client base
// controls. Every check reads a real captured frame after commit; no private
// headers, raw node APIs or external image references are used.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/client/diagnostics.hpp"
#include "wenyi/ui/ui.hpp"
#include "wenyi/wenyi_diagnostics.h"

namespace {

using namespace wenyi;

template <typename T, typename... Args>
T* OwnedElement(std::vector<std::unique_ptr<ui::Element>>& owned, Args&&... args) {
  auto element = std::make_unique<T>(std::forward<Args>(args)...);
  T* raw = element.get();
  owned.push_back(std::move(element));
  return raw;
}

int failures = 0;

void Fail(const std::string& label) {
  std::fprintf(stderr, "client visual check failed: %s\n", label.c_str());
  ++failures;
}

void Check(bool condition, const std::string& label) {
  if (!condition) {
    Fail(label);
  }
}

template <typename T>
void CheckOk(const client::Result<T>& result, const std::string& label) {
  if (!result.ok()) {
    std::fprintf(stderr, "client visual check failed: %s\n  status=%s operation=%s message=%s\n",
                 label.c_str(), client::status_name(result.status()).c_str(),
                 result.error().operation.c_str(), result.error().message.c_str());
    ++failures;
  }
}

struct Rgb {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
};

constexpr Rgb kWhite{0xFF, 0xFF, 0xFF};
constexpr Rgb kBlack{0x00, 0x00, 0x00};
constexpr Rgb kPrimary{0x20, 0x20, 0x20};
constexpr Rgb kPrimaryHover{0x3C, 0x3C, 0x3C};
constexpr Rgb kPrimarySoft{0xE8, 0xE8, 0xE8};
constexpr Rgb kPrimarySoftHover{0xDA, 0xDA, 0xDA};
constexpr Rgb kControlFace{0xEF, 0xEF, 0xEF};
constexpr Rgb kControlFaceHover{0xE4, 0xE4, 0xE4};
constexpr Rgb kControlFacePressed{0xD4, 0xD4, 0xD4};
constexpr Rgb kBorderStrong{0x76, 0x76, 0x76};
constexpr Rgb kBorderDiscrete{0xD9, 0xD9, 0xD9};
constexpr Rgb kDisabledInk{0xB0, 0xB0, 0xB0};
constexpr Rgb kToggleOff{0xC9, 0xC9, 0xC9};
constexpr Rgb kToggleDisabledOff{0xE5, 0xE5, 0xE5};
constexpr Rgb kMutedText{0x5F, 0x5F, 0x5F};

int ChannelDistance(uint8_t a, uint8_t b) {
  return std::abs(static_cast<int>(a) - static_cast<int>(b));
}

bool Near(Rgb a, Rgb b, int tolerance) {
  return ChannelDistance(a.r, b.r) <= tolerance && ChannelDistance(a.g, b.g) <= tolerance &&
         ChannelDistance(a.b, b.b) <= tolerance;
}

bool Neutral(Rgb color, int tolerance) {
  return ChannelDistance(color.r, color.g) <= tolerance &&
         ChannelDistance(color.g, color.b) <= tolerance;
}

int Luma(Rgb color) {
  return (static_cast<int>(color.r) * 299 + static_cast<int>(color.g) * 587 +
          static_cast<int>(color.b) * 114) /
         1000;
}

struct Frame {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  std::vector<uint8_t> pixels;

  Rgb At(int x, int y) const {
    if (x < 0 || y < 0 || x >= static_cast<int>(width) || y >= static_cast<int>(height)) {
      return Rgb{};
    }
    const uint8_t* pixel =
        pixels.data() + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
    return Rgb{pixel[0], pixel[1], pixel[2]};
  }
};

Frame CaptureFrame(ui::Window& window, const std::string& label) {
  Frame frame;
  CheckOk(window.commit(WY_COMMIT_FORCE), label + " commit");
  client::Result<client::CapturedImage> image = client::Diagnostics::capture(window.context());
  CheckOk(image, label + " capture");
  if (!image.ok() || !image->valid()) {
    return frame;
  }
  frame.width = image->width();
  frame.height = image->height();
  frame.stride = image->stride();
  const uint8_t* data = image->data();
  if (data == nullptr || frame.width == 0 || frame.height == 0 || frame.stride < frame.width * 4u) {
    Fail(label + " captured image is malformed");
    return Frame{};
  }
  frame.pixels.assign(data, data + static_cast<size_t>(frame.stride) * frame.height);
  return frame;
}

wy_rect ExpectRect(ui::Element& element, float x, float y, float width, float height,
                   const std::string& label) {
  const client::Result<wy_rect> result = element.layout();
  CheckOk(result, label + " layout");
  if (!result.ok()) {
    return wy_rect{};
  }
  const wy_rect rect = result.value();
  const bool matches = std::fabs(rect.x - x) <= 0.05f && std::fabs(rect.y - y) <= 0.05f &&
                       std::fabs(rect.w - width) <= 0.05f && std::fabs(rect.h - height) <= 0.05f;
  if (!matches) {
    std::fprintf(stderr,
                 "client visual check failed: %s rect expected=(%.2f,%.2f,%.2f,%.2f) "
                 "actual=(%.2f,%.2f,%.2f,%.2f)\n",
                 label.c_str(), x, y, width, height, rect.x, rect.y, rect.w, rect.h);
    ++failures;
  }
  return rect;
}

int CountColor(const Frame& frame, int x0, int y0, int x1, int y1, Rgb expected, int tolerance) {
  int count = 0;
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      if (Near(frame.At(x, y), expected, tolerance)) {
        ++count;
      }
    }
  }
  return count;
}

struct Contrast {
  int darker = 0;
  int brighter = 0;
};

Contrast CountContrast(const Frame& frame, int x0, int y0, int x1, int y1, int face_luma,
                       int threshold) {
  Contrast result;
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      const int luma = Luma(frame.At(x, y));
      if (face_luma - luma >= threshold) {
        ++result.darker;
      } else if (luma - face_luma >= threshold) {
        ++result.brighter;
      }
    }
  }
  return result;
}

enum class VisualState { kNormal, kHover, kPressed, kFocus, kDisabled };

struct Palette {
  Rgb face;
  Rgb border;
  bool light_label;
};

Palette PaletteFor(ui::ButtonVariant variant, VisualState state) {
  if (state == VisualState::kDisabled) {
    return Palette{kControlFace, kBorderDiscrete, false};
  }
  switch (variant) {
    case ui::ButtonVariant::kSolid:
      switch (state) {
        case VisualState::kNormal:
          return Palette{kPrimary, kPrimary, true};
        case VisualState::kHover:
          return Palette{kPrimaryHover, kPrimaryHover, true};
        case VisualState::kPressed:
          return Palette{kBlack, kBlack, true};
        case VisualState::kFocus:
          return Palette{kPrimary, kBlack, true};
        case VisualState::kDisabled:
          break;
      }
      break;
    case ui::ButtonVariant::kSoft:
      switch (state) {
        case VisualState::kNormal:
          return Palette{kPrimarySoft, kPrimarySoft, false};
        case VisualState::kHover:
          return Palette{kPrimarySoftHover, kPrimarySoftHover, false};
        case VisualState::kPressed:
          return Palette{kPrimarySoft, kPrimary, false};
        case VisualState::kFocus:
          return Palette{kPrimarySoft, kBlack, false};
        case VisualState::kDisabled:
          break;
      }
      break;
    case ui::ButtonVariant::kOutline:
      switch (state) {
        case VisualState::kNormal:
          return Palette{kControlFace, kBorderStrong, false};
        case VisualState::kHover:
          return Palette{kControlFaceHover, kBorderStrong, false};
        case VisualState::kPressed:
          return Palette{kControlFacePressed, kBorderStrong, false};
        case VisualState::kFocus:
          return Palette{kControlFace, kBlack, false};
        case VisualState::kDisabled:
          break;
      }
      break;
    case ui::ButtonVariant::kGhost:
      switch (state) {
        case VisualState::kNormal:
          return Palette{kWhite, kWhite, false};
        case VisualState::kHover:
          return Palette{kControlFaceHover, kControlFaceHover, false};
        case VisualState::kPressed:
          return Palette{kPrimarySoft, kPrimarySoft, false};
        case VisualState::kFocus:
          return Palette{kWhite, kBlack, false};
        case VisualState::kDisabled:
          break;
      }
      break;
  }
  return Palette{kControlFace, kBorderDiscrete, false};
}

const char* VariantName(ui::ButtonVariant variant) {
  switch (variant) {
    case ui::ButtonVariant::kSolid:
      return "solid";
    case ui::ButtonVariant::kSoft:
      return "soft";
    case ui::ButtonVariant::kOutline:
      return "outline";
    case ui::ButtonVariant::kGhost:
      return "ghost";
  }
  return "unknown";
}

const char* SizeName(ui::ControlSize size) {
  switch (size) {
    case ui::ControlSize::kSmall:
      return "small";
    case ui::ControlSize::kMedium:
      return "medium";
    case ui::ControlSize::kLarge:
      return "large";
  }
  return "unknown";
}

const char* StateName(VisualState state) {
  switch (state) {
    case VisualState::kNormal:
      return "normal";
    case VisualState::kHover:
      return "hover";
    case VisualState::kPressed:
      return "pressed";
    case VisualState::kFocus:
      return "focus";
    case VisualState::kDisabled:
      return "disabled";
  }
  return "unknown";
}

std::string Join(const char* family, const char* variant, const char* size, const char* state) {
  return std::string(family) + "/" + variant + "/" + size + "/" + state;
}

void ExpectButtonFace(const Frame& frame, const wy_rect& rect, Rgb expected,
                      const std::string& label) {
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int width = static_cast<int>(std::floor(rect.w + 0.5f));
  const int height = static_cast<int>(std::floor(rect.h + 0.5f));
  const int y0 = top + height / 2 - 4;
  const int y1 = top + height / 2 + 4;
  int total = 0;
  int matched = 0;
  int neutral = 0;
  auto sample = [&](int x0, int x1) {
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const Rgb pixel = frame.At(x, y);
        ++total;
        if (Near(pixel, expected, 1)) {
          ++matched;
        }
        if (Neutral(pixel, 1)) {
          ++neutral;
        }
      }
    }
  };
  sample(left + 3, left + 9);
  sample(left + width - 10, left + width - 4);
  Check(total > 0 && matched == total, label + " face fill");
  Check(total > 0 && neutral == total, label + " face is neutral");
}

void ExpectBorderRing(const Frame& frame, const wy_rect& rect, Rgb expected,
                      const std::string& label) {
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int width = static_cast<int>(std::floor(rect.w + 0.5f));
  const int height = static_cast<int>(std::floor(rect.h + 0.5f));
  const int right = left + width - 1;
  const int bottom = top + height - 1;
  const int center_x = left + width / 2;
  const int center_y = top + height / 2;
  int top_match = 0;
  int bottom_match = 0;
  int left_match = 0;
  int right_match = 0;
  for (int x = center_x - 10; x <= center_x + 10; ++x) {
    if (Near(frame.At(x, top), expected, 1)) {
      ++top_match;
    }
    if (Near(frame.At(x, bottom), expected, 1)) {
      ++bottom_match;
    }
  }
  for (int y = center_y - 3; y <= center_y + 3; ++y) {
    if (Near(frame.At(left, y), expected, 1)) {
      ++left_match;
    }
    if (Near(frame.At(right, y), expected, 1)) {
      ++right_match;
    }
  }
  Check(top_match == 21, label + " top border");
  Check(bottom_match == 21, label + " bottom border");
  Check(left_match == 7, label + " left border");
  Check(right_match == 7, label + " right border");
}

void ExpectButtonLabel(const Frame& frame, const wy_rect& rect, Rgb face, bool light_label,
                       const std::string& label) {
  const int left = static_cast<int>(std::floor(rect.x)) + 25;
  const int top = static_cast<int>(std::floor(rect.y)) + 4;
  const int right = static_cast<int>(std::floor(rect.x + rect.w)) - 26;
  const int bottom = static_cast<int>(std::floor(rect.y + rect.h)) - 5;
  const Contrast contrast = CountContrast(frame, left, top, right, bottom, Luma(face), 40);
  if (light_label) {
    Check(contrast.brighter >= 8, label + " light label pixels");
    Check(contrast.darker <= 2, label + " label has no dark pixels");
  } else {
    Check(contrast.darker >= 8, label + " dark label pixels");
    Check(contrast.brighter <= 2, label + " label has no light pixels");
  }
}

void ExpectButtonCell(const Frame& frame, ui::Button& button, float x, float y, float width,
                      float height, ui::ButtonVariant variant, VisualState state,
                      const std::string& label) {
  const wy_rect rect = ExpectRect(button, x, y, width, height, label);
  const Palette palette = PaletteFor(variant, state);
  ExpectButtonFace(frame, rect, palette.face, label);
  ExpectBorderRing(frame, rect, palette.border, label);
  ExpectButtonLabel(frame, rect, palette.face, palette.light_label, label);
}

void ExpectIconCell(const Frame& frame, ui::IconButton& icon, float x, float y, float diameter,
                    ui::ButtonVariant variant, VisualState state, const std::string& label) {
  const wy_rect rect = ExpectRect(icon, x, y, diameter, diameter, label);
  const Palette palette = PaletteFor(variant, state);
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int size = static_cast<int>(std::floor(rect.w + 0.5f));
  const int right = left + size - 1;
  const int bottom = top + size - 1;
  const int cx = left + size / 2;
  const int cy = top + size / 2;
  const int radius = size / 2;
  Check(Near(frame.At(left + 1, top + 1), kWhite, 1), label + " top-left corner background");
  Check(Near(frame.At(right - 1, top + 1), kWhite, 1), label + " top-right corner background");
  Check(Near(frame.At(left + 1, bottom - 1), kWhite, 1), label + " bottom-left background");
  Check(Near(frame.At(right - 1, bottom - 1), kWhite, 1), label + " bottom-right background");
  const int face_x0 = cx + (radius * 42) / 100;
  const int face_x1 = cx + (radius * 62) / 100;
  int face_total = 0;
  int face_matched = 0;
  int face_neutral = 0;
  for (int y = cy - 1; y <= cy + 1; ++y) {
    for (int x = face_x0; x <= face_x1; ++x) {
      const Rgb pixel = frame.At(x, y);
      ++face_total;
      if (Near(pixel, palette.face, 1)) {
        ++face_matched;
      }
      if (Neutral(pixel, 1)) {
        ++face_neutral;
      }
    }
  }
  Check(face_total > 0 && face_matched == face_total, label + " circular face fill");
  Check(face_total > 0 && face_neutral == face_total, label + " circular face is neutral");
  Check(Near(frame.At(cx, top), palette.border, 2), label + " top ring pixel");
  Check(Near(frame.At(cx, bottom), palette.border, 2), label + " bottom ring pixel");
  int darker = 0;
  int brighter = 0;
  const int inner_radius = radius - 4;
  const int face_luma = Luma(palette.face);
  for (int y = top; y <= bottom; ++y) {
    for (int x = left; x <= right; ++x) {
      const int dx = x - cx;
      const int dy = y - cy;
      if (dx * dx + dy * dy > inner_radius * inner_radius) {
        continue;
      }
      const int luma = Luma(frame.At(x, y));
      if (face_luma - luma >= 40) {
        ++darker;
      } else if (luma - face_luma >= 40) {
        ++brighter;
      }
    }
  }
  if (palette.light_label) {
    Check(brighter >= 8, label + " light glyph pixels");
    Check(darker <= 2, label + " glyph has no dark pixels");
  } else {
    Check(darker >= 8, label + " dark glyph pixels");
    Check(brighter <= 2, label + " glyph has no light pixels");
  }
}

void TestButtonVisualMatrix() {
  constexpr float kCellWidth = 130.0f;
  ui::ApplicationOptions options;
  options.width = 700;
  options.height = 240;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  auto app = ui::Application::create(options);
  CheckOk(app, "button matrix application");
  if (!app.ok()) {
    return;
  }
  ui::WindowOptions window_options;
  window_options.native.width = 700;
  window_options.native.height = 240;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "button matrix window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  std::vector<std::unique_ptr<ui::Element>> owned;

  const ui::ButtonVariant variants[] = {ui::ButtonVariant::kSolid, ui::ButtonVariant::kSoft,
                                        ui::ButtonVariant::kOutline, ui::ButtonVariant::kGhost};
  const ui::ControlSize sizes[] = {ui::ControlSize::kSmall, ui::ControlSize::kMedium,
                                   ui::ControlSize::kLarge};
  const float heights[] = {30.0f, 38.0f, 46.0f};
  ui::Button* buttons[4][3] = {};
  auto cell_x = [](int variant_index) { return 20.0f + variant_index * 165.0f; };
  auto cell_y = [](int size_index) { return 20.0f + size_index * 62.0f; };
  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      auto* button =
          OwnedElement<ui::Button>(owned, page, "H", variants[variant_index], sizes[size_index]);
      button->absolute().left(cell_x(variant_index)).top(cell_y(size_index)).width(kCellWidth);
      buttons[variant_index][size_index] = button;
    }
  }
  auto validate_all = [&](const Frame& frame, VisualState state, const char* prefix) {
    for (int variant_index = 0; variant_index < 4; ++variant_index) {
      for (int size_index = 0; size_index < 3; ++size_index) {
        const std::string label = Join(prefix, VariantName(variants[variant_index]),
                                       SizeName(sizes[size_index]), StateName(state));
        ExpectButtonCell(frame, *buttons[variant_index][size_index], cell_x(variant_index),
                         cell_y(size_index), kCellWidth, heights[size_index],
                         variants[variant_index], state, label);
      }
    }
  };
  Frame normal = CaptureFrame(*window, "button normal");
  validate_all(normal, VisualState::kNormal, "button");
  Frame repeat = CaptureFrame(*window, "button normal repeat");
  Check(normal.pixels == repeat.pixels, "button matrix capture is deterministic");

  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      buttons[variant_index][size_index]->disabled(true);
    }
  }
  validate_all(CaptureFrame(*window, "button disabled"), VisualState::kDisabled, "button");
  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      buttons[variant_index][size_index]->disabled(false);
    }
  }
  validate_all(CaptureFrame(*window, "button re-enabled"), VisualState::kNormal, "button");

  auto center = [](ui::Element& element) {
    const client::Result<wy_rect> layout = element.layout();
    CheckOk(layout, "button center layout");
    if (!layout.ok()) {
      return std::pair<float, float>{0.0f, 0.0f};
    }
    return std::pair<float, float>{layout.value().x + layout.value().w * 0.5f,
                                   layout.value().y + layout.value().h * 0.5f};
  };
  auto pointer = [&](int32_t type, float x, float y, uint32_t button) {
    CheckOk(client::Diagnostics::inject_pointer(window->context(), type, x, y, button),
            "button pointer injection");
  };
  pointer(WY_EVENT_POINTER_MOVE, 680.0f, 220.0f, 0);

  ui::Button* previous = nullptr;
  auto validate_previous_normal = [&](const Frame& frame, ui::Button* current, const char* prefix) {
    if (previous == nullptr || previous == current) {
      return;
    }
    for (int variant_index = 0; variant_index < 4; ++variant_index) {
      for (int size_index = 0; size_index < 3; ++size_index) {
        if (previous != buttons[variant_index][size_index]) {
          continue;
        }
        const std::string label = Join(prefix, VariantName(variants[variant_index]),
                                       SizeName(sizes[size_index]), "normal");
        ExpectButtonCell(frame, *previous, cell_x(variant_index), cell_y(size_index), kCellWidth,
                         heights[size_index], variants[variant_index], VisualState::kNormal,
                         label + "-restored");
      }
    }
  };
  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      ui::Button& button = *buttons[variant_index][size_index];
      const auto point = center(button);
      pointer(WY_EVENT_POINTER_MOVE, point.first, point.second, 0);
      Frame hover = CaptureFrame(*window, "button hover");
      const std::string hover_label = Join("button", VariantName(variants[variant_index]),
                                           SizeName(sizes[size_index]), "hover");
      ExpectButtonCell(hover, button, cell_x(variant_index), cell_y(size_index), kCellWidth,
                       heights[size_index], variants[variant_index], VisualState::kHover,
                       hover_label);
      validate_previous_normal(hover, &button, "button-hover");
      previous = &button;

      pointer(WY_EVENT_POINTER_DOWN, point.first, point.second, 1);
      Frame pressed = CaptureFrame(*window, "button pressed");
      const std::string pressed_label = Join("button", VariantName(variants[variant_index]),
                                             SizeName(sizes[size_index]), "pressed");
      ExpectButtonCell(pressed, button, cell_x(variant_index), cell_y(size_index), kCellWidth,
                       heights[size_index], variants[variant_index], VisualState::kPressed,
                       pressed_label);
      Check(button.component().get_bool(WY_PROP_FOCUSED).value_or(false),
            pressed_label + " logical focus");
      pointer(WY_EVENT_POINTER_UP, point.first, point.second, 1);
      pointer(WY_EVENT_POINTER_MOVE, 680.0f, 220.0f, 0);
    }
  }
  pointer(WY_EVENT_POINTER_MOVE, 680.0f, 220.0f, 0);
  Frame cleared = CaptureFrame(*window, "button hover cleared");
  validate_all(cleared, VisualState::kNormal, "button-after-hover");

  ui::Button* previous_focus = nullptr;
  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      ui::Button& button = *buttons[variant_index][size_index];
      button.focus(true);
      Frame focus = CaptureFrame(*window, "button focus");
      const std::string focus_label = Join("button", VariantName(variants[variant_index]),
                                           SizeName(sizes[size_index]), "focus");
      ExpectButtonCell(focus, button, cell_x(variant_index), cell_y(size_index), kCellWidth,
                       heights[size_index], variants[variant_index], VisualState::kFocus,
                       focus_label);
      if (previous_focus != nullptr && previous_focus != &button) {
        for (int previous_variant = 0; previous_variant < 4; ++previous_variant) {
          for (int previous_size = 0; previous_size < 3; ++previous_size) {
            if (previous_focus != buttons[previous_variant][previous_size]) {
              continue;
            }
            ExpectButtonCell(focus, *previous_focus, cell_x(previous_variant),
                             cell_y(previous_size), kCellWidth, heights[previous_size],
                             variants[previous_variant], VisualState::kNormal,
                             Join("button-focus-left", VariantName(variants[previous_variant]),
                                  SizeName(sizes[previous_size]), "normal"));
          }
        }
      }
      previous_focus = &button;
    }
  }
  if (previous_focus != nullptr) {
    previous_focus->blur();
  }
  Check(window->ui().ok(), "button matrix ui ok");
}

void TestIconButtonVisualMatrix() {
  ui::ApplicationOptions options;
  options.width = 380;
  options.height = 240;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  auto app = ui::Application::create(options);
  CheckOk(app, "icon matrix application");
  if (!app.ok()) {
    return;
  }
  ui::WindowOptions window_options;
  window_options.native.width = 380;
  window_options.native.height = 240;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "icon matrix window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  std::vector<std::unique_ptr<ui::Element>> owned;

  const ui::ButtonVariant variants[] = {ui::ButtonVariant::kSolid, ui::ButtonVariant::kSoft,
                                        ui::ButtonVariant::kOutline, ui::ButtonVariant::kGhost};
  const ui::ControlSize sizes[] = {ui::ControlSize::kSmall, ui::ControlSize::kMedium,
                                   ui::ControlSize::kLarge};
  const float diameters[] = {30.0f, 38.0f, 46.0f};
  ui::IconButton* icons[4][3] = {};
  auto cell_x = [](int variant_index) { return 20.0f + variant_index * 85.0f; };
  auto cell_y = [](int size_index) { return 20.0f + size_index * 62.0f; };
  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      auto* icon = OwnedElement<ui::IconButton>(owned, page, "+");
      icon->variant(variants[variant_index]).size(sizes[size_index]);
      icon->absolute().left(cell_x(variant_index)).top(cell_y(size_index));
      icons[variant_index][size_index] = icon;
    }
  }
  auto validate_all = [&](const Frame& frame, VisualState state, const char* prefix) {
    for (int variant_index = 0; variant_index < 4; ++variant_index) {
      for (int size_index = 0; size_index < 3; ++size_index) {
        const std::string label = Join(prefix, VariantName(variants[variant_index]),
                                       SizeName(sizes[size_index]), StateName(state));
        ExpectIconCell(frame, *icons[variant_index][size_index], cell_x(variant_index),
                       cell_y(size_index), diameters[size_index], variants[variant_index], state,
                       label);
      }
    }
  };
  Frame normal = CaptureFrame(*window, "icon normal");
  validate_all(normal, VisualState::kNormal, "icon");
  Frame repeat = CaptureFrame(*window, "icon normal repeat");
  Check(normal.pixels == repeat.pixels, "icon matrix capture is deterministic");

  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      icons[variant_index][size_index]->enabled(false);
    }
  }
  validate_all(CaptureFrame(*window, "icon disabled"), VisualState::kDisabled, "icon");
  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      icons[variant_index][size_index]->enabled(true);
    }
  }
  validate_all(CaptureFrame(*window, "icon re-enabled"), VisualState::kNormal, "icon");

  auto center = [](ui::Element& element) {
    const client::Result<wy_rect> layout = element.layout();
    CheckOk(layout, "icon center layout");
    if (!layout.ok()) {
      return std::pair<float, float>{0.0f, 0.0f};
    }
    return std::pair<float, float>{layout.value().x + layout.value().w * 0.5f,
                                   layout.value().y + layout.value().h * 0.5f};
  };
  auto pointer = [&](int32_t type, float x, float y, uint32_t button) {
    CheckOk(client::Diagnostics::inject_pointer(window->context(), type, x, y, button),
            "icon pointer injection");
  };
  pointer(WY_EVENT_POINTER_MOVE, 360.0f, 220.0f, 0);
  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      ui::IconButton& icon = *icons[variant_index][size_index];
      const auto point = center(icon);
      pointer(WY_EVENT_POINTER_MOVE, point.first, point.second, 0);
      Frame hover = CaptureFrame(*window, "icon hover");
      ExpectIconCell(
          hover, icon, cell_x(variant_index), cell_y(size_index), diameters[size_index],
          variants[variant_index], VisualState::kHover,
          Join("icon", VariantName(variants[variant_index]), SizeName(sizes[size_index]), "hover"));
      pointer(WY_EVENT_POINTER_DOWN, point.first, point.second, 1);
      Frame pressed = CaptureFrame(*window, "icon pressed");
      ExpectIconCell(pressed, icon, cell_x(variant_index), cell_y(size_index),
                     diameters[size_index], variants[variant_index], VisualState::kPressed,
                     Join("icon", VariantName(variants[variant_index]), SizeName(sizes[size_index]),
                          "pressed"));
      pointer(WY_EVENT_POINTER_UP, point.first, point.second, 1);
      pointer(WY_EVENT_POINTER_MOVE, 360.0f, 220.0f, 0);
    }
  }
  validate_all(CaptureFrame(*window, "icon pointer cleared"), VisualState::kNormal,
               "icon-after-pointer");

  ui::IconButton* previous_focus = nullptr;
  for (int variant_index = 0; variant_index < 4; ++variant_index) {
    for (int size_index = 0; size_index < 3; ++size_index) {
      ui::IconButton& icon = *icons[variant_index][size_index];
      icon.focus(true);
      Frame focus = CaptureFrame(*window, "icon focus");
      ExpectIconCell(
          focus, icon, cell_x(variant_index), cell_y(size_index), diameters[size_index],
          variants[variant_index], VisualState::kFocus,
          Join("icon", VariantName(variants[variant_index]), SizeName(sizes[size_index]), "focus"));
      if (previous_focus != nullptr && previous_focus != &icon) {
        for (int previous_variant = 0; previous_variant < 4; ++previous_variant) {
          for (int previous_size = 0; previous_size < 3; ++previous_size) {
            if (previous_focus != icons[previous_variant][previous_size]) {
              continue;
            }
            ExpectIconCell(focus, *previous_focus, cell_x(previous_variant), cell_y(previous_size),
                           diameters[previous_size], variants[previous_variant],
                           VisualState::kNormal,
                           Join("icon-focus-left", VariantName(variants[previous_variant]),
                                SizeName(sizes[previous_size]), "normal"));
          }
        }
      }
      previous_focus = &icon;
    }
  }
  if (previous_focus != nullptr) {
    previous_focus->blur();
  }
  Check(window->ui().ok(), "icon matrix ui ok");
}

void ExpectRowBackground(const Frame& frame, const wy_rect& rect, const std::string& label) {
  const Rgb pixel =
      frame.At(static_cast<int>(std::floor(rect.x)) + static_cast<int>(std::floor(rect.w)) - 20,
               static_cast<int>(std::floor(rect.y)) + 5);
  Check(Near(pixel, kWhite, 1), label + " row background stays transparent");
}

void ExpectFocusRowBorder(const Frame& frame, const wy_rect& rect, bool focus,
                          const std::string& label) {
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int width = static_cast<int>(std::floor(rect.w + 0.5f));
  const int height = static_cast<int>(std::floor(rect.h + 0.5f));
  const int center_x = left + width / 2;
  const int center_y = top + height / 2;
  if (focus) {
    Check(Near(frame.At(center_x, top), kBlack, 1), label + " focus top border");
    Check(Near(frame.At(center_x, top + height - 1), kBlack, 1), label + " focus bottom border");
    Check(Near(frame.At(left, center_y), kBlack, 1), label + " focus left border");
    Check(Near(frame.At(left + width - 1, center_y), kBlack, 1), label + " focus right border");
  } else {
    Check(Near(frame.At(center_x, top), kWhite, 1), label + " unfocused top border");
    Check(Near(frame.At(left, center_y), kWhite, 1), label + " unfocused left border");
  }
}

void ExpectFormLabel(const Frame& frame, const wy_rect& rect, int label_left_offset,
                     const std::string& label) {
  const int left = static_cast<int>(std::floor(rect.x)) + label_left_offset;
  const int right = static_cast<int>(std::floor(rect.x + rect.w)) - 8;
  const int center_y = static_cast<int>(std::floor(rect.y + rect.h * 0.5f));
  int dark = 0;
  for (int y = center_y - 8; y <= center_y + 8; ++y) {
    for (int x = left; x <= right; ++x) {
      if (Luma(frame.At(x, y)) <= 120) {
        ++dark;
      }
    }
  }
  Check(dark >= 8, label + " label pixels");
}

void ValidateCheckboxVisual(const Frame& frame, ui::Checkbox& checkbox, float x, float y,
                            float width, float height, Rgb face, Rgb border, bool mark, bool focus,
                            const std::string& label) {
  const wy_rect rect = ExpectRect(checkbox, x, y, width, height, label);
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int ix = left + 12 + (focus ? 1 : 0);
  const int iy = top + 11;
  Check(Near(frame.At(ix + 8, iy), border, 2), label + " indicator top border");
  Check(Near(frame.At(ix, iy + 8), border, 2), label + " indicator left border");
  Check(Near(frame.At(ix + 12, iy + 3), face, 2), label + " indicator face");
  const int face_luma = Luma(face);
  const Contrast inner = CountContrast(frame, ix + 1, iy + 1, ix + 14, iy + 14, face_luma, 30);
  if (mark) {
    Check(inner.brighter >= 8, label + " mark pixels");
    Check(inner.darker <= 4, label + " mark has no dark pixels");
  } else {
    Check(inner.brighter <= 8, label + " unchecked has no bright mark");
    Check(inner.darker <= 8, label + " unchecked has no dark mark");
  }
  ExpectRowBackground(frame, rect, label);
  ExpectFocusRowBorder(frame, rect, focus, label);
  ExpectFormLabel(frame, rect, 36, label);
}

void ValidateRadioVisual(const Frame& frame, ui::Radio& radio, float x, float y, float width,
                         float height, bool selected, bool disabled, bool focus,
                         const std::string& label) {
  const wy_rect rect = ExpectRect(radio, x, y, width, height, label);
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int ix = left + 12 + (focus ? 1 : 0);
  const int iy = top + 11;
  const Rgb ring = disabled ? kDisabledInk : (selected ? kPrimary : kBorderStrong);
  const Rgb center = selected ? (disabled ? kDisabledInk : kPrimary) : kWhite;
  Check(Near(frame.At(ix + 8, iy), ring, 8), label + " ring top");
  Check(Near(frame.At(ix + 8, iy + 8), center, 2), label + " indicator center");
  int nonwhite = 0;
  for (int py = iy; py < iy + 16; ++py) {
    for (int px = ix; px < ix + 16; ++px) {
      const Rgb pixel = frame.At(px, py);
      if (!Near(pixel, kWhite, 4)) {
        ++nonwhite;
      }
    }
  }
  Check(nonwhite >= 50, label + " ring pixels");
  const int ink = CountColor(frame, ix, iy, ix + 15, iy + 15, kPrimary, 3);
  const int disabled_pixels = CountColor(frame, ix, iy, ix + 15, iy + 15, kDisabledInk, 3);
  if (disabled) {
    Check(ink <= 2, label + " disabled has no active ink");
    if (selected) {
      Check(disabled_pixels >= 12, label + " disabled dot pixels");
    }
  } else if (selected) {
    Check(ink >= 8, label + " selected dot pixels");
  } else {
    Check(ink <= 2, label + " unselected has no dot");
  }
  ExpectRowBackground(frame, rect, label);
  ExpectFocusRowBorder(frame, rect, focus, label);
  ExpectFormLabel(frame, rect, 36, label);
}

void ValidateToggleVisual(const Frame& frame, ui::Toggle& toggle, float x, float y, float width,
                          float height, bool checked, bool disabled, bool focus,
                          const std::string& label) {
  const wy_rect rect = ExpectRect(toggle, x, y, width, height, label);
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int tx = left + 12 + (focus ? 1 : 0);
  const int ty = top + 10;
  const Rgb track =
      checked ? (disabled ? kDisabledInk : kPrimary) : (disabled ? kToggleDisabledOff : kToggleOff);
  Check(CountColor(frame, tx, ty, tx + 33, ty + 17, track, 1) >= 250, label + " track fill");
  Check(CountColor(frame, tx, ty, tx + 33, ty + 17, kWhite, 1) >= 100, label + " thumb pixels");
  const bool left_thumb = !checked;
  const Rgb left_pixel = frame.At(tx + 6, ty + 9);
  const Rgb right_pixel = frame.At(tx + 27, ty + 9);
  if (left_thumb) {
    Check(Near(left_pixel, kWhite, 2), label + " thumb on left");
    Check(Near(right_pixel, track, 2), label + " track on right");
  } else {
    Check(Near(left_pixel, track, 2), label + " track on left");
    Check(Near(right_pixel, kWhite, 2), label + " thumb on right");
  }
  ExpectRowBackground(frame, rect, label);
  ExpectFocusRowBorder(frame, rect, focus, label);
  ExpectFormLabel(frame, rect, 54, label);
}

enum class FieldText { kPlaceholder, kValue };

void ExpectFieldBorder(const Frame& frame, const wy_rect& rect, bool disabled, bool focus,
                       const std::string& label) {
  const Rgb border_color = focus ? kBlack : (disabled ? kBorderDiscrete : kBorderStrong);
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int width = static_cast<int>(std::floor(rect.w + 0.5f));
  const int center_y = static_cast<int>(std::floor(rect.y + rect.h * 0.5f));
  Check(Near(frame.At(left + width / 2, top), border_color, 2), label + " top border");
  Check(Near(frame.At(left, center_y), border_color, 2), label + " left border");
  Check(Near(frame.At(left + width - 1, center_y), border_color, 2), label + " right border");
}

void ExpectFieldFace(const Frame& frame, const wy_rect& rect, Rgb expected,
                     const std::string& label) {
  const int left = static_cast<int>(std::floor(rect.x));
  const int center_y = static_cast<int>(std::floor(rect.y + rect.h * 0.5f));
  Check(Near(frame.At(left + 5, center_y), expected, 1), label + " face fill");
  Check(Neutral(frame.At(left + 5, center_y), 1), label + " face is neutral");
}

void ExpectEditorText(const Frame& frame, const wy_rect& rect, FieldText text,
                      const std::string& label) {
  const int left = static_cast<int>(std::floor(rect.x)) + 8;
  const int right = static_cast<int>(std::floor(rect.x + rect.w)) - 8;
  const int top = static_cast<int>(std::floor(rect.y)) + 4;
  const int bottom = static_cast<int>(std::floor(std::min(rect.y + rect.h - 4.0f, rect.y + 64.0f)));
  int dark = 0;
  int muted = 0;
  for (int y = top; y <= bottom; ++y) {
    for (int x = left; x <= right; ++x) {
      const int luma = Luma(frame.At(x, y));
      if (luma <= 80) {
        ++dark;
      } else if (luma >= 80 && luma <= 160) {
        ++muted;
      }
    }
  }
  if (text == FieldText::kPlaceholder) {
    Check(muted >= 20, label + " placeholder text pixels");
  } else {
    Check(dark >= 10, label + " value text pixels");
  }
}

void ValidateInputVisual(const Frame& frame, ui::Input& input, float x, float y, float width,
                         float height, FieldText text, bool disabled, bool focus,
                         const std::string& label) {
  const wy_rect rect = ExpectRect(input, x, y, width, height, label);
  ExpectFieldBorder(frame, rect, disabled, focus, label);
  ExpectFieldFace(frame, rect, disabled ? kControlFace : kWhite, label);
  ExpectEditorText(frame, rect, text, label);
}

void ValidateTextAreaVisual(const Frame& frame, ui::TextArea& area, float x, float y, float width,
                            float height, FieldText text, bool disabled, bool focus,
                            const std::string& label) {
  const wy_rect rect = ExpectRect(area, x, y, width, height, label);
  ExpectFieldBorder(frame, rect, disabled, focus, label);
  ExpectFieldFace(frame, rect, disabled ? kControlFace : kWhite, label);
  ExpectEditorText(frame, rect, text, label);
}

struct RangeMetrics {
  int fill = 0;
  int track = 0;
  int thumb = 0;
  int thumb_min = -1;
  int disabled = 0;
  int text = 0;
};

RangeMetrics ValidateRangeVisual(const Frame& frame, ui::Range& range, float x, float y,
                                 float width, float height, bool disabled, bool focus,
                                 const std::string& label) {
  const wy_rect rect = ExpectRect(range, x, y, width, height, label);
  const int left = static_cast<int>(std::floor(rect.x));
  const int top = static_cast<int>(std::floor(rect.y));
  const int center_y = static_cast<int>(std::floor(rect.y + rect.h * 0.5f));
  if (focus) {
    Check(Near(frame.At(left + static_cast<int>(rect.w * 0.5f), top), kBlack, 2),
          label + " focus top border");
    Check(Near(frame.At(left, center_y), kBlack, 2), label + " focus left border");
  } else {
    Check(Near(frame.At(left + static_cast<int>(rect.w * 0.5f), top), kWhite, 1),
          label + " unfocused top border");
  }
  const int x0 = left + 8;
  const int x1 = left + static_cast<int>(std::floor(rect.w)) - 80;
  RangeMetrics metrics;
  metrics.fill = CountColor(frame, x0, center_y - 2, x1, center_y + 2, kBorderStrong, 1);
  metrics.track = CountColor(frame, x0, center_y - 2, x1, center_y + 2, kBorderDiscrete, 1);
  metrics.disabled = CountColor(frame, x0, center_y - 7, x1, center_y + 7, kDisabledInk, 1);
  // Count antialiased muted ink rather than pixels that happen to reach the
  // exact text color: hinted and unhinted glyph rasterizers differ in how many
  // full-coverage pixels a small caption contains, while both paint the same
  // muted ink color. The darkest neutral pixel still pins that ink color.
  const int muted_luma = Luma(kMutedText);
  int muted_ink = 0;
  int darkest_luma = 255;
  for (int y = center_y - 10; y <= center_y + 10; ++y) {
    for (int x = left + static_cast<int>(rect.w) - 100; x <= left + static_cast<int>(rect.w) - 4;
         ++x) {
      const Rgb color = frame.At(x, y);
      if (!Neutral(color, 4)) {
        continue;
      }
      const int luma = Luma(color);
      darkest_luma = std::min(darkest_luma, luma);
      if (luma >= muted_luma - 4 && luma <= muted_luma + 45) {
        ++muted_ink;
      }
    }
  }
  metrics.text = muted_ink;
  int thumb_min = -1;
  int thumb_max = -1;
  for (int px = x0; px <= x1; ++px) {
    if (CountColor(frame, px, center_y - 7, px, center_y + 7, kPrimary, 1) > 0) {
      if (thumb_min < 0) {
        thumb_min = px;
      }
      thumb_max = px;
    }
  }
  if (thumb_min >= 0) {
    metrics.thumb = thumb_max - thumb_min + 1;
    metrics.thumb_min = thumb_min;
  }
  Check(metrics.text >= 8, label + " value text pixels");
  Check(darkest_luma >= muted_luma - 4 && darkest_luma <= muted_luma + 16,
        label + " value text ink color");
  if (disabled) {
    Check(metrics.fill <= 2, label + " disabled has no active fill");
    Check(metrics.track >= 50, label + " disabled track pixels");
    Check(metrics.disabled >= 100, label + " disabled fill and thumb pixels");
    Check(metrics.thumb <= 2, label + " disabled has no active thumb");
  } else {
    Check(metrics.fill >= 30, label + " active fill pixels");
    Check(metrics.track >= 30, label + " active track pixels");
    Check(metrics.thumb >= 10, label + " active thumb pixels");
    Check(metrics.disabled <= 2, label + " enabled has no disabled pixels");
  }
  return metrics;
}

void TestFormControlVisuals() {
  ui::ApplicationOptions options;
  options.width = 920;
  options.height = 720;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  auto app = ui::Application::create(options);
  CheckOk(app, "form visuals application");
  if (!app.ok()) {
    return;
  }
  ui::WindowOptions window_options;
  window_options.native.width = 920;
  window_options.native.height = 720;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "form visuals window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  auto place = [](ui::Element& element, float x, float y, float width) {
    element.absolute().left(x).top(y).width(width);
  };
  std::vector<std::unique_ptr<ui::Element>> owned;

  auto* cb_un = OwnedElement<ui::Checkbox>(owned, page, "Unchecked", false);
  place(*cb_un, 20.0f, 20.0f, 220.0f);
  auto* cb_ch = OwnedElement<ui::Checkbox>(owned, page, "Checked", true);
  place(*cb_ch, 20.0f, 64.0f, 220.0f);
  auto* cb_in = OwnedElement<ui::Checkbox>(owned, page, "Mixed", false);
  cb_in->indeterminate(true);
  place(*cb_in, 20.0f, 108.0f, 220.0f);
  auto* cb_dis = OwnedElement<ui::Checkbox>(owned, page, "Disabled", true);
  place(*cb_dis, 20.0f, 152.0f, 220.0f);
  cb_dis->disabled(true);

  auto* rd_un = OwnedElement<ui::Radio>(owned, page, "Off", false, 1);
  place(*rd_un, 260.0f, 20.0f, 220.0f);
  auto* rd_ch = OwnedElement<ui::Radio>(owned, page, "On", true, 2);
  place(*rd_ch, 260.0f, 64.0f, 220.0f);
  auto* rd_dis_un = OwnedElement<ui::Radio>(owned, page, "DisOff", false, 3);
  place(*rd_dis_un, 260.0f, 108.0f, 220.0f);
  rd_dis_un->disabled(true);
  auto* rd_dis_ch = OwnedElement<ui::Radio>(owned, page, "DisOn", true, 4);
  place(*rd_dis_ch, 260.0f, 152.0f, 220.0f);
  rd_dis_ch->disabled(true);

  auto* tg_off = OwnedElement<ui::Toggle>(owned, page, "Off", false);
  place(*tg_off, 520.0f, 20.0f, 220.0f);
  auto* tg_on = OwnedElement<ui::Toggle>(owned, page, "On", true);
  place(*tg_on, 520.0f, 64.0f, 220.0f);
  auto* tg_dis_off = OwnedElement<ui::Toggle>(owned, page, "DisOff", false);
  place(*tg_dis_off, 520.0f, 108.0f, 220.0f);
  tg_dis_off->disabled(true);
  auto* tg_dis_on = OwnedElement<ui::Toggle>(owned, page, "DisOn", true);
  place(*tg_dis_on, 520.0f, 152.0f, 220.0f);
  tg_dis_on->disabled(true);

  auto* in_ph = OwnedElement<ui::Input>(owned, page, "Placeholder");
  place(*in_ph, 20.0f, 220.0f, 260.0f);
  auto* in_val = OwnedElement<ui::Input>(owned, page, "Placeholder");
  in_val->value("Hello");
  place(*in_val, 20.0f, 264.0f, 260.0f);
  auto* in_dis = OwnedElement<ui::Input>(owned, page, "Placeholder");
  place(*in_dis, 20.0f, 308.0f, 260.0f);
  in_dis->disabled(true);

  auto* ta_ph = OwnedElement<ui::TextArea>(owned, page, "Notes");
  place(*ta_ph, 320.0f, 220.0f, 260.0f);
  auto* ta_val = OwnedElement<ui::TextArea>(owned, page, "Notes");
  ta_val->value("Line one");
  place(*ta_val, 600.0f, 220.0f, 260.0f);
  auto* ta_dis = OwnedElement<ui::TextArea>(owned, page, "Notes");
  place(*ta_dis, 320.0f, 340.0f, 260.0f);
  ta_dis->disabled(true);

  auto* rg_25 = OwnedElement<ui::Range>(owned, page, 0.25);
  place(*rg_25, 20.0f, 490.0f, 260.0f);
  auto* rg_75 = OwnedElement<ui::Range>(owned, page, 0.75);
  place(*rg_75, 320.0f, 490.0f, 260.0f);
  auto* rg_dis = OwnedElement<ui::Range>(owned, page, 0.5);
  place(*rg_dis, 600.0f, 490.0f, 260.0f);
  rg_dis->disabled(true);

  auto* in_small = OwnedElement<ui::Input>(owned, page, "Small", ui::ControlSize::kSmall);
  place(*in_small, 20.0f, 560.0f, 260.0f);
  auto* in_large = OwnedElement<ui::Input>(owned, page, "Large", ui::ControlSize::kLarge);
  place(*in_large, 20.0f, 604.0f, 260.0f);
  auto* ta_small = OwnedElement<ui::TextArea>(owned, page, "Small", ui::ControlSize::kSmall);
  place(*ta_small, 320.0f, 560.0f, 240.0f);
  auto* ta_large = OwnedElement<ui::TextArea>(owned, page, "Large", ui::ControlSize::kLarge);
  place(*ta_large, 600.0f, 560.0f, 240.0f);

  Frame frame = CaptureFrame(*window, "form static");
  ValidateCheckboxVisual(frame, *cb_un, 20.0f, 20.0f, 220.0f, 38.0f, kWhite, kBorderStrong, false,
                         false, "checkbox/unchecked");
  ValidateCheckboxVisual(frame, *cb_ch, 20.0f, 64.0f, 220.0f, 38.0f, kPrimary, kPrimary, true,
                         false, "checkbox/checked");
  ValidateCheckboxVisual(frame, *cb_in, 20.0f, 108.0f, 220.0f, 38.0f, kBorderStrong, kBorderStrong,
                         true, false, "checkbox/indeterminate");
  ValidateCheckboxVisual(frame, *cb_dis, 20.0f, 152.0f, 220.0f, 38.0f, kDisabledInk, kDisabledInk,
                         true, false, "checkbox/disabled-checked");
  ValidateRadioVisual(frame, *rd_un, 260.0f, 20.0f, 220.0f, 38.0f, false, false, false,
                      "radio/unselected");
  ValidateRadioVisual(frame, *rd_ch, 260.0f, 64.0f, 220.0f, 38.0f, true, false, false,
                      "radio/selected");
  ValidateRadioVisual(frame, *rd_dis_un, 260.0f, 108.0f, 220.0f, 38.0f, false, true, false,
                      "radio/disabled-unselected");
  ValidateRadioVisual(frame, *rd_dis_ch, 260.0f, 152.0f, 220.0f, 38.0f, true, true, false,
                      "radio/disabled-selected");
  ValidateToggleVisual(frame, *tg_off, 520.0f, 20.0f, 220.0f, 38.0f, false, false, false,
                       "toggle/off");
  ValidateToggleVisual(frame, *tg_on, 520.0f, 64.0f, 220.0f, 38.0f, true, false, false,
                       "toggle/on");
  ValidateToggleVisual(frame, *tg_dis_off, 520.0f, 108.0f, 220.0f, 38.0f, false, true, false,
                       "toggle/disabled-off");
  ValidateToggleVisual(frame, *tg_dis_on, 520.0f, 152.0f, 220.0f, 38.0f, true, true, false,
                       "toggle/disabled-on");
  ValidateInputVisual(frame, *in_ph, 20.0f, 220.0f, 260.0f, 38.0f, FieldText::kPlaceholder, false,
                      false, "input/placeholder");
  ValidateInputVisual(frame, *in_val, 20.0f, 264.0f, 260.0f, 38.0f, FieldText::kValue, false, false,
                      "input/value");
  ValidateInputVisual(frame, *in_dis, 20.0f, 308.0f, 260.0f, 38.0f, FieldText::kPlaceholder, true,
                      false, "input/disabled");
  ValidateTextAreaVisual(frame, *ta_ph, 320.0f, 220.0f, 260.0f, 104.5f, FieldText::kPlaceholder,
                         false, false, "textarea/placeholder");
  ValidateTextAreaVisual(frame, *ta_val, 600.0f, 220.0f, 260.0f, 104.5f, FieldText::kValue, false,
                         false, "textarea/value");
  ValidateTextAreaVisual(frame, *ta_dis, 320.0f, 340.0f, 260.0f, 104.5f, FieldText::kPlaceholder,
                         true, false, "textarea/disabled");
  const RangeMetrics range_25 =
      ValidateRangeVisual(frame, *rg_25, 20.0f, 490.0f, 260.0f, 38.0f, false, false, "range/0.25");
  const RangeMetrics range_75 =
      ValidateRangeVisual(frame, *rg_75, 320.0f, 490.0f, 260.0f, 38.0f, false, false, "range/0.75");
  ValidateRangeVisual(frame, *rg_dis, 600.0f, 490.0f, 260.0f, 38.0f, true, false, "range/disabled");
  Check(range_25.thumb_min >= 0 && range_75.thumb_min > range_25.thumb_min + 100,
        "range thumb moves right with value");
  Check(range_75.fill > range_25.fill * 2, "range 0.75 fill grows over 0.25");
  Check(range_25.track > range_75.track * 2, "range 0.25 track grows over 0.75");

  ValidateInputVisual(frame, *in_small, 20.0f, 560.0f, 260.0f, 30.0f, FieldText::kPlaceholder,
                      false, false, "input/small");
  ValidateInputVisual(frame, *in_large, 20.0f, 604.0f, 260.0f, 46.0f, FieldText::kPlaceholder,
                      false, false, "input/large");
  ValidateTextAreaVisual(frame, *ta_small, 320.0f, 560.0f, 240.0f, 82.5f, FieldText::kPlaceholder,
                         false, false, "textarea/small");
  ValidateTextAreaVisual(frame, *ta_large, 600.0f, 560.0f, 240.0f, 126.5f, FieldText::kPlaceholder,
                         false, false, "textarea/large");

  ui::Element* focusable[] = {cb_ch, rd_ch, tg_on, in_ph, ta_ph, rg_25};
  for (ui::Element* element : focusable) {
    element->focus(true);
    Frame focused = CaptureFrame(*window, "form focus");
    if (element == cb_ch) {
      ValidateCheckboxVisual(focused, *cb_ch, 20.0f, 64.0f, 220.0f, 38.0f, kPrimary, kPrimary, true,
                             true, "checkbox/focus");
      ValidateCheckboxVisual(focused, *cb_un, 20.0f, 20.0f, 220.0f, 38.0f, kWhite, kBorderStrong,
                             false, false, "checkbox/unfocused");
    } else if (element == rd_ch) {
      ValidateRadioVisual(focused, *rd_ch, 260.0f, 64.0f, 220.0f, 38.0f, true, false, true,
                          "radio/focus");
      ValidateCheckboxVisual(focused, *cb_ch, 20.0f, 64.0f, 220.0f, 38.0f, kPrimary, kPrimary, true,
                             false, "checkbox/focus-left");
    } else if (element == tg_on) {
      ValidateToggleVisual(focused, *tg_on, 520.0f, 64.0f, 220.0f, 38.0f, true, false, true,
                           "toggle/focus");
      ValidateRadioVisual(focused, *rd_ch, 260.0f, 64.0f, 220.0f, 38.0f, true, false, false,
                          "radio/focus-left");
    } else if (element == in_ph) {
      ValidateInputVisual(focused, *in_ph, 20.0f, 220.0f, 260.0f, 38.0f, FieldText::kPlaceholder,
                          false, true, "input/focus");
      ValidateToggleVisual(focused, *tg_on, 520.0f, 64.0f, 220.0f, 38.0f, true, false, false,
                           "toggle/focus-left");
    } else if (element == ta_ph) {
      ValidateTextAreaVisual(focused, *ta_ph, 320.0f, 220.0f, 260.0f, 104.5f,
                             FieldText::kPlaceholder, false, true, "textarea/focus");
      ValidateInputVisual(focused, *in_ph, 20.0f, 220.0f, 260.0f, 38.0f, FieldText::kPlaceholder,
                          false, false, "input/focus-left");
    } else {
      ValidateRangeVisual(focused, *rg_25, 20.0f, 490.0f, 260.0f, 38.0f, false, true,
                          "range/focus");
      ValidateTextAreaVisual(focused, *ta_ph, 320.0f, 220.0f, 260.0f, 104.5f,
                             FieldText::kPlaceholder, false, false, "textarea/focus-left");
    }
  }
  rg_25->blur();
  Frame unfocused = CaptureFrame(*window, "form unfocused");
  ValidateRangeVisual(unfocused, *rg_25, 20.0f, 490.0f, 260.0f, 38.0f, false, false,
                      "range/unfocused");

  auto center = [](ui::Element& element) {
    const client::Result<wy_rect> layout = element.layout();
    CheckOk(layout, "form pointer layout");
    if (!layout.ok()) {
      return std::pair<float, float>{0.0f, 0.0f};
    }
    return std::pair<float, float>{layout.value().x + layout.value().w * 0.5f,
                                   layout.value().y + layout.value().h * 0.5f};
  };
  const auto input_center = center(*in_ph);
  CheckOk(client::Diagnostics::inject_pointer(window->context(), WY_EVENT_POINTER_MOVE,
                                              input_center.first, input_center.second, 0),
          "input pointer move");
  CheckOk(client::Diagnostics::inject_pointer(window->context(), WY_EVENT_POINTER_DOWN,
                                              input_center.first, input_center.second, 1),
          "input pointer down");
  CheckOk(client::Diagnostics::inject_pointer(window->context(), WY_EVENT_POINTER_UP,
                                              input_center.first, input_center.second, 1),
          "input pointer up");
  Frame pointer_focus = CaptureFrame(*window, "input pointer focus");
  ValidateInputVisual(pointer_focus, *in_ph, 20.0f, 220.0f, 260.0f, 38.0f, FieldText::kPlaceholder,
                      false, true, "input/pointer-focus");
  in_ph->blur();
  Check(window->ui().ok(), "form visuals ui ok");
}

void TestFormStateTransitions() {
  ui::ApplicationOptions options;
  options.width = 640;
  options.height = 520;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  auto app = ui::Application::create(options);
  CheckOk(app, "form transitions application");
  if (!app.ok()) {
    return;
  }
  ui::WindowOptions window_options;
  window_options.native.width = 640;
  window_options.native.height = 520;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "form transitions window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  auto place = [](ui::Element& element, float x, float y, float width) {
    element.absolute().left(x).top(y).width(width);
  };
  std::vector<std::unique_ptr<ui::Element>> owned;

  auto* checkbox = OwnedElement<ui::Checkbox>(owned, page, "Check", false);
  place(*checkbox, 20.0f, 20.0f, 220.0f);
  auto* radio = OwnedElement<ui::Radio>(owned, page, "Radio", false, 7);
  place(*radio, 320.0f, 20.0f, 220.0f);
  auto* toggle = OwnedElement<ui::Toggle>(owned, page, "Toggle", false);
  place(*toggle, 20.0f, 64.0f, 220.0f);
  auto* input = OwnedElement<ui::Input>(owned, page, "Placeholder");
  place(*input, 320.0f, 64.0f, 260.0f);
  auto* area = OwnedElement<ui::TextArea>(owned, page, "Notes");
  place(*area, 20.0f, 150.0f, 260.0f);
  auto* range = OwnedElement<ui::Range>(owned, page, 0.25);
  place(*range, 320.0f, 150.0f, 260.0f);

  Frame frame = CaptureFrame(*window, "transitions initial");
  ValidateCheckboxVisual(frame, *checkbox, 20.0f, 20.0f, 220.0f, 38.0f, kWhite, kBorderStrong,
                         false, false, "transition/checkbox/unchecked");
  ValidateRadioVisual(frame, *radio, 320.0f, 20.0f, 220.0f, 38.0f, false, false, false,
                      "transition/radio/off");
  ValidateToggleVisual(frame, *toggle, 20.0f, 64.0f, 220.0f, 38.0f, false, false, false,
                       "transition/toggle/off");
  ValidateInputVisual(frame, *input, 320.0f, 64.0f, 260.0f, 38.0f, FieldText::kPlaceholder, false,
                      false, "transition/input/placeholder");
  ValidateTextAreaVisual(frame, *area, 20.0f, 150.0f, 260.0f, 104.5f, FieldText::kPlaceholder,
                         false, false, "transition/area/placeholder");
  ValidateRangeVisual(frame, *range, 320.0f, 150.0f, 260.0f, 38.0f, false, false,
                      "transition/range/0.25");

  checkbox->checked(true);
  frame = CaptureFrame(*window, "transitions checkbox checked");
  ValidateCheckboxVisual(frame, *checkbox, 20.0f, 20.0f, 220.0f, 38.0f, kPrimary, kPrimary, true,
                         false, "transition/checkbox/checked");
  checkbox->indeterminate(true);
  checkbox->checked(false);
  frame = CaptureFrame(*window, "transitions checkbox indeterminate");
  ValidateCheckboxVisual(frame, *checkbox, 20.0f, 20.0f, 220.0f, 38.0f, kBorderStrong,
                         kBorderStrong, true, false, "transition/checkbox/indeterminate");
  checkbox->indeterminate(false);
  checkbox->disabled(true);
  frame = CaptureFrame(*window, "transitions checkbox disabled");
  ValidateCheckboxVisual(frame, *checkbox, 20.0f, 20.0f, 220.0f, 38.0f, kWhite, kDisabledInk, false,
                         false, "transition/checkbox/disabled-unchecked");
  checkbox->disabled(false);

  radio->select();
  frame = CaptureFrame(*window, "transitions radio selected");
  ValidateRadioVisual(frame, *radio, 320.0f, 20.0f, 220.0f, 38.0f, true, false, false,
                      "transition/radio/selected");
  radio->disabled(true);
  frame = CaptureFrame(*window, "transitions radio disabled");
  ValidateRadioVisual(frame, *radio, 320.0f, 20.0f, 220.0f, 38.0f, true, true, false,
                      "transition/radio/disabled");

  toggle->toggle();
  frame = CaptureFrame(*window, "transitions toggle on");
  ValidateToggleVisual(frame, *toggle, 20.0f, 64.0f, 220.0f, 38.0f, true, false, false,
                       "transition/toggle/on");
  toggle->disabled(true);
  frame = CaptureFrame(*window, "transitions toggle disabled");
  ValidateToggleVisual(frame, *toggle, 20.0f, 64.0f, 220.0f, 38.0f, true, true, false,
                       "transition/toggle/disabled-on");

  input->value("Hello");
  frame = CaptureFrame(*window, "transitions input value");
  ValidateInputVisual(frame, *input, 320.0f, 64.0f, 260.0f, 38.0f, FieldText::kValue, false, false,
                      "transition/input/value");
  input->disabled(true);
  frame = CaptureFrame(*window, "transitions input disabled");
  ValidateInputVisual(frame, *input, 320.0f, 64.0f, 260.0f, 38.0f, FieldText::kValue, true, false,
                      "transition/input/disabled-value");
  input->disabled(false);
  input->value("");
  frame = CaptureFrame(*window, "transitions input cleared");
  ValidateInputVisual(frame, *input, 320.0f, 64.0f, 260.0f, 38.0f, FieldText::kPlaceholder, false,
                      false, "transition/input/cleared");

  area->value("Line one");
  frame = CaptureFrame(*window, "transitions area value");
  ValidateTextAreaVisual(frame, *area, 20.0f, 150.0f, 260.0f, 104.5f, FieldText::kValue, false,
                         false, "transition/area/value");
  area->disabled(true);
  frame = CaptureFrame(*window, "transitions area disabled");
  ValidateTextAreaVisual(frame, *area, 20.0f, 150.0f, 260.0f, 104.5f, FieldText::kValue, true,
                         false, "transition/area/disabled-value");

  range->value(0.75);
  frame = CaptureFrame(*window, "transitions range 0.75");
  ValidateRangeVisual(frame, *range, 320.0f, 150.0f, 260.0f, 38.0f, false, false,
                      "transition/range/0.75");
  range->disabled(true);
  frame = CaptureFrame(*window, "transitions range disabled");
  ValidateRangeVisual(frame, *range, 320.0f, 150.0f, 260.0f, 38.0f, true, false,
                      "transition/range/disabled");
  Check(window->ui().ok(), "form transitions ui ok");
}

void TestPointerPressFeedback() {
  ui::ApplicationOptions options;
  options.width = 360;
  options.height = 160;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  auto app = ui::Application::create(options);
  CheckOk(app, "pointer feedback application");
  if (!app.ok()) {
    return;
  }
  ui::WindowOptions window_options;
  window_options.native.width = 360;
  window_options.native.height = 160;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "pointer feedback window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  ui::Button button(page, "H", ui::ButtonVariant::kOutline, ui::ControlSize::kMedium);
  button.absolute().left(20.0f).top(20.0f).width(140.0f);
  int activations = 0;
  CheckOk(button.on_activate([&activations](const client::ComponentEvent&) { ++activations; }),
          "pointer feedback activation subscription");

  auto expect_state = [&](const Frame& frame, VisualState state, const std::string& tag) {
    ExpectButtonCell(frame, button, 20.0f, 20.0f, 140.0f, 38.0f, ui::ButtonVariant::kOutline, state,
                     "pointer/" + tag);
  };
  auto center = [&]() {
    const auto layout = button.layout();
    CheckOk(layout, "pointer button layout");
    if (!layout.ok()) {
      return std::pair<float, float>{0.0f, 0.0f};
    }
    return std::pair<float, float>{layout.value().x + layout.value().w * 0.5f,
                                   layout.value().y + layout.value().h * 0.5f};
  };
  auto pointer = [&](int32_t type, float x, float y, uint32_t button_mask) {
    CheckOk(client::Diagnostics::inject_pointer(window->context(), type, x, y, button_mask),
            "pointer feedback injection");
  };

  Frame frame = CaptureFrame(*window, "pointer initial");
  expect_state(frame, VisualState::kNormal, "initial");
  Check(!button.component().get_bool(WY_PROP_FOCUSED).value_or(true),
        "pointer button starts unfocused");
  const auto point = center();

  pointer(WY_EVENT_POINTER_MOVE, point.first, point.second, 0);
  frame = CaptureFrame(*window, "pointer hover");
  expect_state(frame, VisualState::kHover, "hover");

  pointer(WY_EVENT_POINTER_DOWN, point.first, point.second, 1);
  frame = CaptureFrame(*window, "pointer pressed");
  expect_state(frame, VisualState::kPressed, "pressed");
  Check(button.component().get_bool(WY_PROP_FOCUSED).value_or(false),
        "pointer press sets logical focus");
  pointer(WY_EVENT_POINTER_UP, point.first, point.second, 1);
  frame = CaptureFrame(*window, "pointer released");
  expect_state(frame, VisualState::kHover, "released-hover");
  Check(activations == 1, "pointer first activation");

  pointer(WY_EVENT_POINTER_DOWN, point.first, point.second, 1);
  frame = CaptureFrame(*window, "pointer repeated pressed");
  expect_state(frame, VisualState::kPressed, "repeated-pressed");
  pointer(WY_EVENT_POINTER_UP, point.first, point.second, 1);
  Check(activations == 2, "pointer repeated activation");

  pointer(WY_EVENT_POINTER_MOVE, 330.0f, 140.0f, 0);
  frame = CaptureFrame(*window, "pointer leave");
  expect_state(frame, VisualState::kNormal, "leave-normal");
  Check(button.component().get_bool(WY_PROP_FOCUSED).value_or(false),
        "logical focus stays after pointer leave");

  button.focus(true);
  frame = CaptureFrame(*window, "pointer programmatic focus");
  expect_state(frame, VisualState::kFocus, "programmatic-focus");
  pointer(WY_EVENT_POINTER_MOVE, point.first, point.second, 0);
  frame = CaptureFrame(*window, "pointer focused hover");
  expect_state(frame, VisualState::kHover, "focused-hover");
  pointer(WY_EVENT_POINTER_DOWN, point.first, point.second, 1);
  frame = CaptureFrame(*window, "pointer focused pressed");
  expect_state(frame, VisualState::kPressed, "focused-pressed");
  Check(button.component().get_bool(WY_PROP_FOCUSED).value_or(false),
        "focused press keeps logical focus");
  pointer(WY_EVENT_POINTER_UP, point.first, point.second, 1);
  Check(activations == 3, "focused pointer activation");
  pointer(WY_EVENT_POINTER_MOVE, 330.0f, 140.0f, 0);
  frame = CaptureFrame(*window, "pointer focused leave");
  expect_state(frame, VisualState::kNormal, "focused-leave-normal");
  Check(button.component().get_bool(WY_PROP_FOCUSED).value_or(false),
        "focused click leaves logical focus without visible ring");

  button.blur();
  frame = CaptureFrame(*window, "pointer blur");
  expect_state(frame, VisualState::kNormal, "blur-normal");
  Check(!button.component().get_bool(WY_PROP_FOCUSED).value_or(true), "pointer blur clears focus");

  CheckOk(client::Diagnostics::inject_key(window->context(), WY_EVENT_KEY_DOWN, WY_KEY_TAB, 0),
          "keyboard tab inject");
  CheckOk(client::Diagnostics::inject_key(window->context(), WY_EVENT_KEY_UP, WY_KEY_TAB, 0),
          "keyboard tab release");
  frame = CaptureFrame(*window, "pointer keyboard focus");
  expect_state(frame, VisualState::kFocus, "keyboard-focus");
  Check(button.component().get_bool(WY_PROP_FOCUSED).value_or(false),
        "keyboard tab focuses button");
  button.blur();
  Check(window->ui().ok(), "pointer feedback ui ok");
}

}  // namespace

int main() {
  TestButtonVisualMatrix();
  TestIconButtonVisualMatrix();
  TestFormControlVisuals();
  TestFormStateTransitions();
  TestPointerPressFeedback();
  if (failures != 0) {
    std::fprintf(stderr, "%d client visual checks failed\n", failures);
    return 1;
  }
  std::printf("client visual checks passed\n");
  return 0;
}
