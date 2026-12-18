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
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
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

std::vector<wy_component> ChildComponents(wy_context* context, wy_component parent) {
  std::vector<wy_component> children;
  if (context == nullptr || parent == 0) {
    return children;
  }
  const wy_status status = wy_component_query(
      context, parent, WY_QUERY_CHILDREN, nullptr, 0,
      [](void* user, const wy_query_item* item) -> wy_status {
        if (item != nullptr && item->value.kind == WY_VALUE_HANDLE) {
          static_cast<std::vector<wy_component>*>(user)->push_back(
              static_cast<wy_component>(item->value.handle));
        }
        return WY_OK;
      },
      &children);
  if (status != WY_OK) {
    children.clear();
  }
  return children;
}

wy_component FindComponentByDebugName(wy_context* context, wy_component root,
                                      std::string_view debug_name) {
  if (context == nullptr || root == 0 || debug_name.empty()) {
    return 0;
  }
  std::vector<wy_component> stack;
  stack.push_back(root);
  while (!stack.empty()) {
    const wy_component current = stack.back();
    stack.pop_back();
    if (current == 0) {
      continue;
    }
    wy_str name = {};
    if (wy_component_get_str(context, current, WY_PROP_DEBUG_NAME, &name) == WY_OK &&
        client::view(name) == debug_name) {
      return current;
    }
    const std::vector<wy_component> children = ChildComponents(context, current);
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
      stack.push_back(*it);
    }
  }
  return 0;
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
constexpr Rgb kScrollbarThumb{0x9E, 0x9E, 0x9E};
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

wy_rect LayoutRect(ui::Element& element, const std::string& label) {
  const client::Result<wy_rect> result = element.layout();
  CheckOk(result, label + " layout");
  return result.ok() ? result.value() : wy_rect{};
}

void ExpectOverlayAnchorRect(ui::Element& element, float x, float y, float width_or_zero,
                             const std::string& label) {
  const wy_rect rect = LayoutRect(element, label);
  const bool position_ok = std::fabs(rect.x - x) <= 0.05f && std::fabs(rect.y - y) <= 0.05f;
  const bool width_ok = width_or_zero <= 0.0f || std::fabs(rect.w - width_or_zero) <= 0.05f;
  if (!position_ok || !width_ok || rect.w <= 0.0f || rect.h <= 0.0f) {
    std::fprintf(stderr,
                 "client visual check failed: %s anchor expected=(%.2f,%.2f,%s) "
                 "actual=(%.2f,%.2f,%.2f,%.2f)\n",
                 label.c_str(), x, y, width_or_zero > 0.0f ? "fixed-width" : "auto-width", rect.x,
                 rect.y, rect.w, rect.h);
    ++failures;
  }
}

struct OverlayPadding {
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
  float left = 0.0f;
};

OverlayPadding PaddingOf(const ui::Element& element) {
  const wy_style& style = element.style().wy();
  return OverlayPadding{style.padding[0], style.padding[1], style.padding[2], style.padding[3]};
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

struct PixelBox {
  int x0 = 0x3fffffff;
  int y0 = 0x3fffffff;
  int x1 = -1;
  int y1 = -1;
  int count = 0;

  bool valid() const { return x1 >= x0 && y1 >= y0 && count > 0; }
  int width() const { return x1 - x0 + 1; }
  int height() const { return y1 - y0 + 1; }
  double center_x() const {
    return (static_cast<double>(x0) + static_cast<double>(x1) + 1.0) * 0.5;
  }
  double center_y() const {
    return (static_cast<double>(y0) + static_cast<double>(y1) + 1.0) * 0.5;
  }

  void add(int x, int y) {
    if (!valid()) {
      x0 = x1 = x;
      y0 = y1 = y;
    } else {
      x0 = std::min(x0, x);
      y0 = std::min(y0, y);
      x1 = std::max(x1, x);
      y1 = std::max(y1, y);
    }
    ++count;
  }
};

template <typename Predicate>
PixelBox FindPixels(const Frame& frame, int x0, int y0, int x1, int y1, Predicate predicate) {
  PixelBox box;
  x0 = std::max(x0, 0);
  y0 = std::max(y0, 0);
  x1 = std::min(x1, static_cast<int>(frame.width) - 1);
  y1 = std::min(y1, static_cast<int>(frame.height) - 1);
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      if (predicate(frame.At(x, y))) {
        box.add(x, y);
      }
    }
  }
  return box;
}

template <typename Predicate>
std::vector<PixelBox> FindPixelComponents(const Frame& frame, int x0, int y0, int x1, int y1,
                                          Predicate predicate) {
  std::vector<PixelBox> components;
  x0 = std::max(x0, 0);
  y0 = std::max(y0, 0);
  x1 = std::min(x1, static_cast<int>(frame.width) - 1);
  y1 = std::min(y1, static_cast<int>(frame.height) - 1);
  if (x1 < x0 || y1 < y0) {
    return components;
  }
  const int width = x1 - x0 + 1;
  const int height = y1 - y0 + 1;
  std::vector<uint8_t> mask(static_cast<size_t>(width) * height, 0);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if (predicate(frame.At(x0 + x, y0 + y))) {
        mask[static_cast<size_t>(y) * width + x] = 1;
      }
    }
  }
  std::vector<int> stack;
  for (int sy = 0; sy < height; ++sy) {
    for (int sx = 0; sx < width; ++sx) {
      const size_t start = static_cast<size_t>(sy) * width + sx;
      if (mask[start] == 0) {
        continue;
      }
      PixelBox box;
      mask[start] = 0;
      stack.clear();
      stack.push_back(sy * width + sx);
      while (!stack.empty()) {
        const int index = stack.back();
        stack.pop_back();
        const int y = index / width;
        const int x = index % width;
        box.add(x0 + x, y0 + y);
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) {
              continue;
            }
            const int nx = x + dx;
            const int ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
              continue;
            }
            const size_t neighbor = static_cast<size_t>(ny) * width + nx;
            if (mask[neighbor] != 0) {
              mask[neighbor] = 0;
              stack.push_back(ny * width + nx);
            }
          }
        }
      }
      components.push_back(box);
    }
  }
  std::sort(components.begin(), components.end(),
            [](const PixelBox& a, const PixelBox& b) { return a.count > b.count; });
  return components;
}

double LogicalCenterX(const wy_rect& rect) { return static_cast<double>(rect.x) + rect.w * 0.5; }
double LogicalCenterY(const wy_rect& rect) { return static_cast<double>(rect.y) + rect.h * 0.5; }

int PhysicalFloor(float logical, double scale) {
  return static_cast<int>(std::floor(static_cast<double>(logical) * scale));
}

int PhysicalCeil(float logical, double scale) {
  return static_cast<int>(std::ceil(static_cast<double>(logical) * scale));
}

int PhysicalRound(float logical, double scale) {
  return static_cast<int>(std::lround(static_cast<double>(logical) * scale));
}

void ExpectPixelCenter(const PixelBox& box, double expected_x, double expected_y, double tolerance,
                       const std::string& label) {
  if (!box.valid()) {
    Fail(label + " has no matching pixels");
    return;
  }
  const double delta_x = box.center_x() - expected_x;
  const double delta_y = box.center_y() - expected_y;
  if (std::fabs(delta_x) > tolerance || std::fabs(delta_y) > tolerance) {
    std::fprintf(stderr,
                 "client visual check failed: %s center delta=(%+.2f,%+.2f) tolerance=%.2f "
                 "bbox=[%d..%d]x[%d..%d] expected=(%.2f,%.2f) actual=(%.2f,%.2f)\n",
                 label.c_str(), delta_x, delta_y, tolerance, box.x0, box.x1, box.y0, box.y1,
                 expected_x, expected_y, box.center_x(), box.center_y());
    ++failures;
  }
}

void ExpectPixelInside(const PixelBox& box, int x0, int y0, int x1, int y1,
                       const std::string& label) {
  if (!box.valid()) {
    Fail(label + " has no matching pixels");
    return;
  }
  if (box.x0 < x0 || box.y0 < y0 || box.x1 > x1 || box.y1 > y1) {
    std::fprintf(stderr,
                 "client visual check failed: %s bbox=[%d..%d]x[%d..%d] outside "
                 "[%d..%d]x[%d..%d]\n",
                 label.c_str(), box.x0, box.x1, box.y0, box.y1, x0, x1, y0, y1);
    ++failures;
  }
}

void ExpectPixelVerticalCenter(const PixelBox& box, double expected_y, double tolerance,
                               const std::string& label) {
  if (!box.valid()) {
    Fail(label + " has no matching pixels");
    return;
  }
  const double delta_y = box.center_y() - expected_y;
  if (std::fabs(delta_y) > tolerance) {
    std::fprintf(stderr,
                 "client visual check failed: %s vertical delta=%+.2f tolerance=%.2f "
                 "bbox=[%d..%d]x[%d..%d] expected_y=%.2f actual_y=%.2f\n",
                 label.c_str(), delta_y, tolerance, box.x0, box.x1, box.y0, box.y1, expected_y,
                 box.center_y());
    ++failures;
  }
}

void ExpectNotFillColor(const Frame& frame, int x, int y, Rgb fill, const std::string& label) {
  const Rgb actual = frame.At(x, y);
  if (Near(actual, fill, 18) && Luma(actual) < 150) {
    std::fprintf(stderr,
                 "client visual check failed: %s corner pixel=(%d,%d) painted fill=(%d,%d,%d)\n",
                 label.c_str(), x, y, actual.r, actual.g, actual.b);
    ++failures;
  }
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
  const int face_luma = Luma(face);
  const int scan_left = static_cast<int>(std::floor(rect.x)) + 5;
  const int scan_top = static_cast<int>(std::floor(rect.y)) + 4;
  const int scan_right = static_cast<int>(std::floor(rect.x + rect.w)) - 6;
  const int scan_bottom = static_cast<int>(std::floor(rect.y + rect.h)) - 5;
  const PixelBox ink =
      FindPixels(frame, scan_left, scan_top, scan_right, scan_bottom, [&](Rgb color) {
        const int luma = Luma(color);
        return light_label ? (luma - face_luma >= 40) : (face_luma - luma >= 40);
      });
  ExpectPixelCenter(ink, LogicalCenterX(rect), LogicalCenterY(rect), 1.25, label + " label center");
  Check(ink.valid() && ink.x0 > scan_left && ink.x1 < scan_right && ink.y0 > scan_top &&
            ink.y1 < scan_bottom,
        label + " label stays inside interior");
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
  PixelBox glyph;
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
        if (!palette.light_label) {
          glyph.add(x, y);
        }
      } else if (luma - face_luma >= 40) {
        ++brighter;
        if (palette.light_label) {
          glyph.add(x, y);
        }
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
  ExpectPixelCenter(glyph, LogicalCenterX(rect), LogicalCenterY(rect), 1.0,
                    label + " glyph center");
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

void ExpectInputTextGeometry(const Frame& frame, const wy_rect& rect, FieldText text, bool focus,
                             double scale, const std::string& label) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const int scan_left =
      PhysicalFloor(rect.x + ((focus && text == FieldText::kPlaceholder) ? 14.0f : 4.0f), scale);
  const int scan_top = PhysicalFloor(rect.y + 4.0f, scale);
  const int scan_right = PhysicalCeil(rect.x + rect.w - 4.0f, scale) - 1;
  const int scan_bottom = PhysicalCeil(rect.y + rect.h - 4.0f, scale) - 1;
  const PixelBox ink =
      FindPixels(frame, scan_left, scan_top, scan_right, scan_bottom, [&](Rgb color) {
        const int luma = Luma(color);
        if (text == FieldText::kPlaceholder) {
          return luma >= 60 && luma <= 210;
        }
        return luma <= 200;
      });
  ExpectPixelVerticalCenter(ink, LogicalCenterY(rect) * scale, 1.0 * scale,
                            label + " input text vertical center");
  if (ink.valid()) {
    const double left_inset = static_cast<double>(ink.x0) / scale - rect.x;
    const double right_inset =
        static_cast<double>(rect.x + rect.w) - static_cast<double>(ink.x1 + 1) / scale;
    Check(left_inset >= 11.0 && left_inset <= 20.0, label + " input text left alignment");
    Check(right_inset >= 9.0, label + " input text right inset");
  }
  if (focus && text == FieldText::kPlaceholder) {
    const PixelBox caret = FindPixels(frame, PhysicalFloor(rect.x + 8.0f, scale), scan_top,
                                      PhysicalCeil(rect.x + 20.0f, scale) - 1, scan_bottom,
                                      [](Rgb color) { return Luma(color) < 40; });
    Check(caret.valid(), label + " input caret pixels");
    if (caret.valid()) {
      Check(caret.width() <= static_cast<int>(std::ceil(3.0 * scale)),
            label + " input caret width");
      Check(caret.height() >= static_cast<int>(12.0 * scale) &&
                caret.height() <= static_cast<int>(22.0 * scale),
            label + " input caret height");
      ExpectPixelCenter(caret, (static_cast<double>(rect.x) + 13.0) * scale, caret.center_y(),
                        1.5 * scale, label + " input caret horizontal alignment");
      ExpectPixelInside(caret, left + 2, top + 2, right - 3, bottom - 3,
                        label + " input caret inside interior");
      Check(caret.y0 <= ink.y0 + 1 && caret.y1 >= ink.y1, label + " input caret covers line");
    }
  }
}

void ExpectTextAreaTextGeometry(const Frame& frame, const wy_rect& rect, FieldText text, bool focus,
                                double scale, const std::string& label) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const int scan_left =
      PhysicalFloor(rect.x + ((focus && text == FieldText::kPlaceholder) ? 14.0f : 4.0f), scale);
  const int scan_top = PhysicalFloor(rect.y + 4.0f, scale);
  const int scan_right = PhysicalCeil(rect.x + rect.w - 4.0f, scale) - 1;
  const int scan_bottom = PhysicalCeil(rect.y + rect.h - 4.0f, scale) - 1;
  const PixelBox ink =
      FindPixels(frame, scan_left, scan_top, scan_right, scan_bottom, [&](Rgb color) {
        const int luma = Luma(color);
        if (text == FieldText::kPlaceholder) {
          return luma >= 60 && luma <= 210;
        }
        return luma <= 200;
      });
  Check(ink.valid(), label + " textarea text pixels");
  if (ink.valid()) {
    const double left_inset = static_cast<double>(ink.x0) / scale - rect.x;
    const double top_inset = static_cast<double>(ink.y0) / scale - rect.y;
    const double right_inset =
        static_cast<double>(rect.x + rect.w) - static_cast<double>(ink.x1 + 1) / scale;
    const double bottom_inset =
        static_cast<double>(rect.y + rect.h) - static_cast<double>(ink.y1 + 1) / scale;
    Check(left_inset >= 11.0 && left_inset <= 20.0, label + " textarea left padding");
    Check(top_inset >= 12.0 && top_inset <= 24.0, label + " textarea top padding");
    Check(right_inset >= 9.0, label + " textarea right inset");
    Check(bottom_inset >= 9.0, label + " textarea bottom inset");
  }
  if (focus && text == FieldText::kPlaceholder) {
    const PixelBox caret = FindPixels(frame, PhysicalFloor(rect.x + 8.0f, scale), scan_top,
                                      PhysicalCeil(rect.x + 20.0f, scale) - 1, scan_bottom,
                                      [](Rgb color) { return Luma(color) < 40; });
    Check(caret.valid(), label + " textarea caret pixels");
    if (caret.valid()) {
      Check(caret.width() <= static_cast<int>(std::ceil(3.0 * scale)),
            label + " textarea caret width");
      Check(caret.height() >= static_cast<int>(10.0 * scale) &&
                caret.height() <= static_cast<int>(24.0 * scale),
            label + " textarea caret height");
      ExpectPixelCenter(caret, (static_cast<double>(rect.x) + 13.0) * scale, caret.center_y(),
                        1.5 * scale, label + " textarea caret horizontal alignment");
      ExpectPixelInside(caret, left + 2, top + 2, right - 3, bottom - 3,
                        label + " textarea caret inside interior");
      Check(std::fabs(caret.y0 - ink.y0) <= 3.0 * scale,
            label + " textarea caret aligns with text top");
    }
  }
}

void ValidateInputVisual(const Frame& frame, ui::Input& input, float x, float y, float width,
                         float height, FieldText text, bool disabled, bool focus,
                         const std::string& label) {
  const wy_rect rect = ExpectRect(input, x, y, width, height, label);
  ExpectFieldBorder(frame, rect, disabled, focus, label);
  ExpectFieldFace(frame, rect, disabled ? kControlFace : kWhite, label);
  ExpectEditorText(frame, rect, text, label);
  ExpectInputTextGeometry(frame, rect, text, focus, 1.0, label);
}

void ValidateTextAreaVisual(const Frame& frame, ui::TextArea& area, float x, float y, float width,
                            float height, FieldText text, bool disabled, bool focus,
                            const std::string& label) {
  const wy_rect rect = ExpectRect(area, x, y, width, height, label);
  ExpectFieldBorder(frame, rect, disabled, focus, label);
  ExpectFieldFace(frame, rect, disabled ? kControlFace : kWhite, label);
  ExpectEditorText(frame, rect, text, label);
  ExpectTextAreaTextGeometry(frame, rect, text, focus, 1.0, label);
}

wy_rect IndicatorRect(const wy_rect& row, bool focus) {
  const double border = focus ? 1.0 : 0.0;
  const double x = static_cast<double>(row.x) + border + 12.0;
  const double y = static_cast<double>(row.y) + 8.0 + (static_cast<double>(row.h) - 32.0) * 0.5;
  return wy_rect{static_cast<float>(x), static_cast<float>(y), 16.0f, 16.0f};
}

void ExpectRadioGeometry(const Frame& frame, const wy_rect& row, bool selected, bool disabled,
                         bool focus, double scale, const std::string& label) {
  const wy_rect indicator = IndicatorRect(row, focus);
  const double expected_x = LogicalCenterX(indicator) * scale;
  const double expected_y = LogicalCenterY(indicator) * scale;
  const int x0 = PhysicalFloor(indicator.x, scale) - 2;
  const int y0 = PhysicalFloor(indicator.y, scale) - 2;
  const int x1 = PhysicalCeil(indicator.x + indicator.w, scale) + 1;
  const int y1 = PhysicalCeil(indicator.y + indicator.h, scale) + 1;
  auto ring_like = [](Rgb color) { return Luma(color) < 240; };
  const std::vector<PixelBox> components = FindPixelComponents(frame, x0, y0, x1, y1, ring_like);
  Check(!components.empty(), label + " radio ring pixels");
  if (components.empty()) {
    return;
  }
  const PixelBox& ring = components.front();
  ExpectPixelCenter(ring, expected_x, expected_y, 0.75 * scale, label + " radio ring center");
  Check(ring.width() >= 14.0 * scale && ring.width() <= 18.0 * scale &&
            ring.height() >= 14.0 * scale && ring.height() <= 18.0 * scale,
        label + " radio ring diameter");
  PixelBox dot;
  for (size_t index = 1; index < components.size(); ++index) {
    const PixelBox& candidate = components[index];
    if (candidate.count < 4) {
      continue;
    }
    const int margin = static_cast<int>(std::lround(2.0 * scale));
    if (candidate.x0 >= ring.x0 + margin && candidate.x1 <= ring.x1 - margin &&
        candidate.y0 >= ring.y0 + margin && candidate.y1 <= ring.y1 - margin) {
      if (!dot.valid() || candidate.count > dot.count) {
        dot = candidate;
      }
    }
  }
  if (selected) {
    Check(dot.valid(), label + " radio selected dot present");
    if (dot.valid()) {
      ExpectPixelCenter(dot, expected_x, expected_y, 0.75 * scale, label + " radio dot center");
      Check(dot.width() >= 4.5 * scale && dot.width() <= 7.5 * scale &&
                dot.height() >= 4.5 * scale && dot.height() <= 7.5 * scale,
            label + " radio dot diameter");
    }
  } else {
    Check(!dot.valid(), label + " radio unselected has no dot");
  }
  (void)disabled;
}

void ExpectCheckboxGeometry(const Frame& frame, const wy_rect& row, bool checked,
                            bool indeterminate, bool disabled, bool focus, double scale,
                            const std::string& label) {
  const wy_rect indicator = IndicatorRect(row, focus);
  const double expected_x = LogicalCenterX(indicator) * scale;
  const double expected_y = LogicalCenterY(indicator) * scale;
  const int x0 = PhysicalFloor(indicator.x, scale) - 2;
  const int y0 = PhysicalFloor(indicator.y, scale) - 2;
  const int x1 = PhysicalCeil(indicator.x + indicator.w, scale) + 1;
  const int y1 = PhysicalCeil(indicator.y + indicator.h, scale) + 1;
  const PixelBox box =
      FindPixels(frame, x0, y0, x1, y1, [](Rgb color) { return Luma(color) < 242; });
  ExpectPixelCenter(box, expected_x, expected_y, 0.75 * scale, label + " checkbox box center");
  Check(box.valid() && box.width() >= 14.0 * scale && box.width() <= 18.0 * scale &&
            box.height() >= 14.0 * scale && box.height() <= 18.0 * scale,
        label + " checkbox box diameter");
  const bool marked = checked || indeterminate;
  if (!marked) {
    return;
  }
  const int inner_x0 = PhysicalCeil(indicator.x + 2.0, scale);
  const int inner_y0 = PhysicalCeil(indicator.y + 2.0, scale);
  const int inner_x1 = PhysicalFloor(indicator.x + 14.0, scale) - 1;
  const int inner_y1 = PhysicalFloor(indicator.y + 14.0, scale) - 1;
  const std::vector<PixelBox> whites =
      FindPixelComponents(frame, inner_x0, inner_y0, inner_x1, inner_y1,
                          [](Rgb color) { return Luma(color) > 235 && Neutral(color, 6); });
  PixelBox mark;
  for (const PixelBox& candidate : whites) {
    if (candidate.count >= 4 && (!mark.valid() || candidate.count > mark.count)) {
      mark = candidate;
    }
  }
  Check(mark.valid(),
        label + (indeterminate ? " checkbox dash present" : " checkbox mark present"));
  if (mark.valid()) {
    ExpectPixelCenter(mark, expected_x, expected_y, 0.75 * scale,
                      label + (indeterminate ? " checkbox dash center" : " checkbox mark center"));
    ExpectPixelInside(
        mark, PhysicalCeil(indicator.x + 1.0, scale), PhysicalCeil(indicator.y + 1.0, scale),
        PhysicalFloor(indicator.x + 15.0, scale) - 1, PhysicalFloor(indicator.y + 15.0, scale) - 1,
        label + " checkbox mark inside interior");
  }
  (void)disabled;
}

struct ToggleGeometry {
  PixelBox track;
  PixelBox knob;
};

ToggleGeometry ExpectToggleGeometry(const Frame& frame, const wy_rect& row, bool checked,
                                    bool disabled, bool focus, double scale,
                                    const std::string& label) {
  const double border = focus ? 1.0 : 0.0;
  const double track_x = static_cast<double>(row.x) + border + 12.0;
  const double track_y =
      static_cast<double>(row.y) + 8.0 + (static_cast<double>(row.h) - 34.0) * 0.5;
  const double center_x = (track_x + 17.0) * scale;
  const double center_y = (track_y + 9.0) * scale;
  const int x0 = PhysicalFloor(track_x, scale) - 2;
  const int y0 = PhysicalFloor(track_y, scale) - 2;
  const int x1 = PhysicalCeil(track_x + 34.0, scale) + 1;
  const int y1 = PhysicalCeil(track_y + 18.0, scale) + 1;
  ToggleGeometry geometry;
  const std::vector<PixelBox> tracks =
      FindPixelComponents(frame, x0, y0, x1, y1, [](Rgb color) { return Luma(color) < 248; });
  for (const PixelBox& candidate : tracks) {
    if (!geometry.track.valid() || candidate.count > geometry.track.count) {
      geometry.track = candidate;
    }
  }
  ExpectPixelCenter(geometry.track, center_x, center_y, 0.75 * scale,
                    label + " toggle track center");
  Check(geometry.track.valid() && geometry.track.width() >= 32.0 * scale &&
            geometry.track.width() <= 36.0 * scale && geometry.track.height() >= 16.0 * scale &&
            geometry.track.height() <= 20.0 * scale,
        label + " toggle track size");
  const int track_x0 = PhysicalFloor(track_x, scale);
  const int track_y0 = PhysicalFloor(track_y, scale);
  const int track_x1 = PhysicalCeil(track_x + 34.0, scale) - 1;
  const int track_y1 = PhysicalCeil(track_y + 18.0, scale) - 1;
  const std::vector<PixelBox> knobs = FindPixelComponents(
      frame, track_x0, track_y0, track_x1, track_y1, [](Rgb color) { return Luma(color) > 248; });
  for (const PixelBox& candidate : knobs) {
    if (!geometry.knob.valid() || candidate.count > geometry.knob.count) {
      geometry.knob = candidate;
    }
  }
  Check(geometry.knob.valid(), label + " toggle knob present");
  if (geometry.knob.valid()) {
    ExpectPixelCenter(geometry.knob, geometry.knob.center_x(), center_y, 0.75 * scale,
                      label + " toggle knob vertical center");
    if (checked) {
      Check(geometry.knob.center_x() > center_x, label + " toggle knob moves right when on");
    } else {
      Check(geometry.knob.center_x() < center_x, label + " toggle knob stays left when off");
    }
    Check(geometry.knob.width() >= 10.0 * scale && geometry.knob.width() <= 16.0 * scale &&
              geometry.knob.height() >= 10.0 * scale && geometry.knob.height() <= 16.0 * scale,
          label + " toggle knob diameter");
    Check(std::abs(geometry.knob.width() - geometry.knob.height()) <= 2.0 * scale,
          label + " toggle knob is circular");
    ExpectPixelInside(geometry.knob, track_x0, track_y0, track_x1, track_y1,
                      label + " toggle knob inside track");
    const double top_inset = geometry.knob.y0 - geometry.track.y0;
    const double bottom_inset = geometry.track.y1 - geometry.knob.y1;
    Check(std::fabs(top_inset - bottom_inset) <= 0.75 * scale,
          label + " toggle knob vertical inset symmetry");
    const double active_inset =
        checked ? (geometry.track.x1 - geometry.knob.x1) : (geometry.knob.x0 - geometry.track.x0);
    Check(active_inset >= 1.0 * scale && active_inset <= 4.0 * scale,
          label + " toggle knob active end inset");
  }
  (void)disabled;
  return geometry;
}

struct RangeGeometry {
  PixelBox thumb;
  double track_left = 0.0;
  double track_right = 0.0;
};

RangeGeometry ExpectRangeGeometry(const Frame& frame, ui::Range& range, const wy_rect& rect,
                                  double value, double scale, const std::string& label) {
  RangeGeometry result;
  const wy_style& style = range.style().wy();
  const double track_left = static_cast<double>(rect.x) + style.border_width[3] + style.padding[3];
  const double center_y = LogicalCenterY(rect);
  const double center_y_px = center_y * scale;
  const int band_y0 = PhysicalFloor(rect.y + rect.h * 0.5f - 2.5f, scale);
  const int band_y1 = PhysicalCeil(rect.y + rect.h * 0.5f + 2.5f, scale);
  const int row_x0 = PhysicalFloor(rect.x, scale);
  const int row_y0 = PhysicalFloor(rect.y, scale);
  const int row_x1 = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int row_y1 = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const int scan_start = PhysicalFloor(static_cast<float>(track_left), scale);
  int last_nonwhite = -1;
  int white_gap = 0;
  const int gap_limit = std::max(2, static_cast<int>(std::ceil(3.0 * scale)));
  for (int x = scan_start; x <= row_x1; ++x) {
    bool nonwhite = false;
    for (int y = band_y0; y <= band_y1; ++y) {
      if (Luma(frame.At(x, y)) < 248) {
        nonwhite = true;
        break;
      }
    }
    if (nonwhite) {
      last_nonwhite = x;
      white_gap = 0;
    } else if (last_nonwhite >= 0) {
      ++white_gap;
      if (white_gap >= gap_limit) {
        break;
      }
    }
  }
  const double track_right =
      last_nonwhite >= 0 ? static_cast<double>(last_nonwhite + 1) : track_left * scale;
  result.track_left = track_left * scale;
  result.track_right = track_right;
  Check(last_nonwhite >= 0 && track_right > result.track_left,
        label + " range track span detected");

  const std::vector<PixelBox> thumbs = FindPixelComponents(
      frame, row_x0 - static_cast<int>(std::ceil(16.0 * scale)), band_y0 - 8, row_x1, band_y1 + 8,
      [](Rgb color) { return Luma(color) < 80 && Neutral(color, 6); });
  for (const PixelBox& candidate : thumbs) {
    if (!result.thumb.valid() || candidate.count > result.thumb.count) {
      result.thumb = candidate;
    }
  }
  Check(result.thumb.valid(), label + " range thumb pixels");
  if (result.thumb.valid()) {
    ExpectPixelCenter(result.thumb, result.thumb.center_x(), center_y_px, 1.0 * scale,
                      label + " range thumb vertical center");
    ExpectPixelInside(result.thumb, row_x0, row_y0, row_x1, row_y1,
                      label + " range thumb inside row");
    Check(result.thumb.center_x() >= result.track_left - 0.75 * scale &&
              result.thumb.center_x() <= track_right + 0.75 * scale,
          label + " range thumb stays on track");
  }
  if (value > 0.001) {
    const int fill_x1 = result.thumb.valid() ? result.thumb.x0 - 1 : row_x1;
    const PixelBox fill = FindPixels(frame, row_x0, band_y0, fill_x1, band_y1, [](Rgb color) {
      return Near(color, Rgb{0x76, 0x76, 0x76}, 5);
    });
    Check(fill.valid(), label + " range fill pixels");
    if (fill.valid()) {
      Check(std::fabs(static_cast<double>(fill.x0) - result.track_left) <= 1.0 * scale,
            label + " range fill starts at track left");
      Check(std::fabs(fill.center_y() - center_y_px) <= 0.75 * scale,
            label + " range fill on track centerline");
      Check(static_cast<double>(fill.height()) >= 2.5 * scale &&
                static_cast<double>(fill.height()) <= 5.5 * scale,
            label + " range fill height");
      const int corner_x = PhysicalFloor(static_cast<float>(track_left + 0.5), scale);
      const int corner_top = PhysicalFloor(static_cast<float>(center_y - 2.0 + 0.5), scale);
      const int corner_bottom = PhysicalFloor(static_cast<float>(center_y + 2.0 - 0.5), scale);
      ExpectNotFillColor(frame, corner_x, corner_top, Rgb{0x76, 0x76, 0x76},
                         label + " range fill top-left rounded corner");
      ExpectNotFillColor(frame, corner_x, corner_bottom, Rgb{0x76, 0x76, 0x76},
                         label + " range fill bottom-left rounded corner");
    }
  }
  const int text_x0 = static_cast<int>(std::ceil(track_right + 3.0 * scale));
  const int text_x1 = row_x1 - static_cast<int>(std::ceil(4.0 * scale));
  const PixelBox text = FindPixels(frame, text_x0, row_y0 + 2, text_x1, row_y1 - 2, [](Rgb color) {
    return Neutral(color, 6) && Luma(color) >= 60 && Luma(color) <= 180;
  });
  Check(text.valid(), label + " range value text pixels");
  if (text.valid()) {
    ExpectPixelCenter(text, text.center_x(), center_y_px, 1.5 * scale,
                      label + " range value text vertical center");
    Check(text.x0 >= static_cast<int>(track_right + 4.0 * scale),
          label + " range value text clears track");
    Check(text.x1 <= text_x1, label + " range value text inside row");
    Check(!result.thumb.valid() || text.x0 > result.thumb.x1 + static_cast<int>(scale),
          label + " range value text clears thumb");
  }
  return result;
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

void ExpectBadgeGeometry(const Frame& frame, const wy_rect& rect, double scale,
                         const std::string& label) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const int inset_x = std::max(1, PhysicalRound(3.0f, scale));
  const int inset_top = std::max(1, PhysicalRound(2.0f, scale));
  const int inset_bottom = std::max(1, PhysicalRound(3.0f, scale));
  const PixelBox ink =
      FindPixels(frame, left + inset_x, top + inset_top, right - inset_x - 1, bottom - inset_bottom,
                 [](Rgb color) { return Luma(color) < 90; });
  ExpectPixelCenter(ink, LogicalCenterX(rect) * scale, LogicalCenterY(rect) * scale, 1.0 * scale,
                    label + " badge text center");
  ExpectPixelInside(ink, left + 1, top + 1, right - 1, bottom - 1,
                    label + " badge text inside surface");
  if (ink.valid()) {
    Check(ink.width() >= static_cast<int>(4.0 * scale), label + " badge text width");
    Check(ink.height() >= static_cast<int>(6.0 * scale), label + " badge text height");
  }
}

void ExpectProgressHorizontalGeometry(const Frame& frame, const wy_rect& rect, double fraction,
                                      double scale, const std::string& label) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const PixelBox fill = FindPixels(frame, left, top, right, bottom,
                                   [](Rgb color) { return Near(color, Rgb{0x76, 0x76, 0x76}, 5); });
  if (fraction <= 0.001) {
    Check(!fill.valid(), label + " zero progress has no fill");
    return;
  }
  Check(fill.valid(), label + " progress fill pixels");
  if (!fill.valid()) {
    return;
  }
  ExpectPixelInside(fill, left + 1, top + 1, right - 1, bottom - 1,
                    label + " progress fill inside track");
  ExpectPixelCenter(fill, fill.center_x(), LogicalCenterY(rect) * scale, 0.75 * scale,
                    label + " progress fill vertical center");
  const double inner_height = (static_cast<double>(rect.h) - 2.0) * scale;
  const double inner_width = (static_cast<double>(rect.w) - 2.0) * scale;
  Check(std::fabs(static_cast<double>(fill.height()) - inner_height) <= 1.5 * scale,
        label + " progress fill height");
  const double expected_left = (static_cast<double>(rect.x) + 1.0) * scale;
  Check(std::fabs(static_cast<double>(fill.x0) - expected_left) <= 1.0 * scale,
        label + " progress fill left inset");
  const double expected_right = expected_left + fraction * inner_width;
  Check(std::fabs(static_cast<double>(fill.x1 + 1) - expected_right) <= 1.5 * scale,
        label + " progress fill fraction width");
  const int corner_left = PhysicalFloor(static_cast<float>(rect.x + 1.5), scale);
  const int corner_top = PhysicalFloor(static_cast<float>(rect.y + 1.5), scale);
  const int corner_bottom = PhysicalFloor(static_cast<float>(rect.y + rect.h - 1.5), scale);
  ExpectNotFillColor(frame, corner_left, corner_top, Rgb{0x76, 0x76, 0x76},
                     label + " progress top-left rounded corner");
  ExpectNotFillColor(frame, corner_left, corner_bottom, Rgb{0x76, 0x76, 0x76},
                     label + " progress bottom-left rounded corner");
  if (fraction >= 0.999) {
    const int corner_right = PhysicalFloor(static_cast<float>(rect.x + rect.w - 1.5), scale);
    ExpectNotFillColor(frame, corner_right, corner_top, Rgb{0x76, 0x76, 0x76},
                       label + " progress top-right rounded corner");
    ExpectNotFillColor(frame, corner_right, corner_bottom, Rgb{0x76, 0x76, 0x76},
                       label + " progress bottom-right rounded corner");
  }
}

void ExpectProgressVerticalGeometry(const Frame& frame, const wy_rect& rect, double fraction,
                                    double scale, const std::string& label) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const PixelBox fill = FindPixels(frame, left, top, right, bottom,
                                   [](Rgb color) { return Near(color, Rgb{0x76, 0x76, 0x76}, 5); });
  Check(fill.valid(), label + " vertical progress fill pixels");
  if (!fill.valid()) {
    return;
  }
  ExpectPixelInside(fill, left + 1, top + 1, right - 1, bottom - 1,
                    label + " vertical progress fill inside track");
  const double inner_left = (static_cast<double>(rect.x) + 1.0) * scale;
  const double inner_right = (static_cast<double>(rect.x + rect.w) - 1.0) * scale;
  const double inner_top = (static_cast<double>(rect.y) + 1.0) * scale;
  const double inner_bottom = (static_cast<double>(rect.y + rect.h) - 1.0) * scale;
  Check(std::fabs(static_cast<double>(fill.x0) - inner_left) <= 1.5 * scale &&
            std::fabs(static_cast<double>(fill.x1 + 1) - inner_right) <= 1.5 * scale,
        label + " vertical progress fill width");
  const double expected_height = fraction * (static_cast<double>(rect.h) - 2.0) * scale;
  Check(std::fabs(static_cast<double>(fill.height()) - expected_height) <= 1.5 * scale,
        label + " vertical progress fill height");
  const double top_gap = (static_cast<double>(fill.y0) - inner_top) / scale;
  const double bottom_gap = (inner_bottom - static_cast<double>(fill.y1 + 1)) / scale;
  Check(std::min(top_gap, bottom_gap) <= 1.5,
        label + " vertical progress fill anchored to track end");
}

void ExpectSpinnerGeometry(const Frame& frame, const wy_rect& rect, double scale,
                           const std::string& label) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const PixelBox ink = FindPixels(frame, left - 2, top - 2, right + 2, bottom + 2,
                                  [](Rgb color) { return Luma(color) < 252; });
  ExpectPixelCenter(ink, LogicalCenterX(rect) * scale, LogicalCenterY(rect) * scale, 0.75 * scale,
                    label + " spinner center");
  if (!ink.valid()) {
    return;
  }
  Check(ink.x0 <= left + static_cast<int>(1.5 * scale) &&
            ink.x1 >= right - static_cast<int>(1.5 * scale) &&
            ink.y0 <= top + static_cast<int>(1.5 * scale) &&
            ink.y1 >= bottom - static_cast<int>(1.5 * scale),
        label + " spinner fills its box");
  ExpectPixelInside(ink, left - 1, top - 1, right + 1, bottom + 1,
                    label + " spinner stays within bounds");
  int quadrants[4] = {0, 0, 0, 0};
  const double center_x = LogicalCenterX(rect) * scale;
  const double center_y = LogicalCenterY(rect) * scale;
  for (int y = ink.y0; y <= ink.y1; ++y) {
    for (int x = ink.x0; x <= ink.x1; ++x) {
      if (Luma(frame.At(x, y)) < 252) {
        const int index = (y >= center_y ? 2 : 0) + (x >= center_x ? 1 : 0);
        ++quadrants[index];
      }
    }
  }
  const int minimum = *std::min_element(quadrants, quadrants + 4);
  Check(minimum > 0 && minimum * 6 >= ink.count, label + " spinner symmetric quadrants");
}

void ExpectScrollbarGeometry(const Frame& frame, const wy_rect& rect, bool vertical, double value,
                             double scale, const std::string& label) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const PixelBox thumb = FindPixels(frame, left, top, right, bottom,
                                    [](Rgb color) { return Near(color, kScrollbarThumb, 5); });
  Check(thumb.valid(), label + " scrollbar thumb pixels");
  if (!thumb.valid()) {
    return;
  }
  ExpectPixelInside(thumb, left, top, right, bottom, label + " scrollbar thumb inside track");
  const double inner_length = (vertical ? rect.h : rect.w) * scale;
  const double thumb_length = vertical ? thumb.height() : thumb.width();
  Check(std::fabs(thumb_length - 0.2 * inner_length) <= 1.5 * scale,
        label + " scrollbar thumb length");
  const double offset = vertical ? (thumb.y0 - rect.y * scale) : (thumb.x0 - rect.x * scale);
  Check(std::fabs(offset - value * 0.8 * inner_length) <= 1.5 * scale,
        label + " scrollbar thumb offset");
  const double cross_start = vertical ? (thumb.x0 - rect.x * scale) : (thumb.y0 - rect.y * scale);
  const double cross_size = vertical ? thumb.width() : thumb.height();
  const double expected_cross = (vertical ? rect.w : rect.h) * scale;
  Check(std::fabs(cross_start) <= 1.5 * scale &&
            std::fabs(cross_size - expected_cross) <= 1.5 * scale,
        label + " scrollbar thumb cross axis");
  if (value <= 0.001 || value >= 0.999) {
    const bool at_start = value <= 0.001;
    if (vertical) {
      const int y = at_start ? top : bottom;
      ExpectNotFillColor(frame, left, y, kScrollbarThumb,
                         label + " scrollbar rounded endpoint corner");
      ExpectNotFillColor(frame, right, y, kScrollbarThumb,
                         label + " scrollbar rounded endpoint corner");
    } else {
      const int x = at_start ? left : right;
      ExpectNotFillColor(frame, x, top, kScrollbarThumb,
                         label + " scrollbar rounded endpoint corner");
      ExpectNotFillColor(frame, x, bottom, kScrollbarThumb,
                         label + " scrollbar rounded endpoint corner");
    }
  }
}

void ExpectListGeometry(const Frame& frame, const wy_rect& rect, float item_height, int rows,
                        double scale, const std::string& label) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  for (int row = 0; row < rows; ++row) {
    const double row_top = static_cast<double>(rect.y) + 1.0 + row * item_height;
    const double row_center = row_top + item_height * 0.5;
    const int y0 = PhysicalFloor(static_cast<float>(row_top), scale) + 1;
    const int y1 = PhysicalFloor(static_cast<float>(row_top + item_height), scale) - 2;
    const PixelBox ink = FindPixels(frame, left + 1, y0, right - 1, y1, [](Rgb color) {
      return Luma(color) < 180 && Neutral(color, 6);
    });
    const std::string row_label = label + " row " + std::to_string(row);
    Check(ink.valid(), row_label + " text pixels");
    if (!ink.valid()) {
      continue;
    }
    ExpectPixelInside(ink, left + 1, top + 1, right - 1, bottom - 1,
                      row_label + " text inside list");
    const double left_inset = static_cast<double>(ink.x0) / scale - rect.x;
    const double right_inset =
        static_cast<double>(rect.x + rect.w) - static_cast<double>(ink.x1 + 1) / scale;
    Check(left_inset >= 8.0, row_label + " text left padding");
    Check(right_inset >= 8.0, row_label + " text right padding");
    Check(std::fabs(ink.center_y() / scale - row_center) <= 2.0,
          row_label + " text vertical center");
  }
}

void ExpectOverlayContentGeometry(const Frame& frame, const wy_rect& rect, float pad_left,
                                  float pad_right, float pad_top, float pad_bottom, bool two_lines,
                                  double scale, const std::string& label, float footer_top = 0.0f) {
  const int left = PhysicalFloor(rect.x, scale);
  const int top = PhysicalFloor(rect.y, scale);
  const int right = PhysicalCeil(rect.x + rect.w, scale) - 1;
  const int bottom = PhysicalCeil(rect.y + rect.h, scale) - 1;
  const int sample_x = PhysicalFloor(static_cast<float>(rect.x + 3.0), scale);
  const int sample_y = PhysicalFloor(static_cast<float>(rect.y + rect.h * 0.5f), scale);
  const Rgb background = frame.At(sample_x, sample_y);
  const int background_luma = Luma(background);
  Check(Neutral(background, 6), label + " surface is neutral");
  const int inset = std::max(1, PhysicalRound(2.0f, scale));
  const auto is_ink = [&](Rgb color) { return std::abs(Luma(color) - background_luma) >= 60; };
  // All visible content, including footer controls, stays inside the overlay
  // padding box.
  const PixelBox content =
      FindPixels(frame, left + inset, top + inset, right - inset, bottom - inset, is_ink);
  Check(content.valid() && content.count >= 12, label + " readable internal content");
  if (content.valid()) {
    ExpectPixelInside(content, left + 1, top + 1, right - 1, bottom - 1,
                      label + " internal content inside box");
    const double left_inset = static_cast<double>(content.x0) / scale - rect.x;
    const double right_inset =
        static_cast<double>(rect.x + rect.w) - static_cast<double>(content.x1 + 1) / scale;
    const double top_inset = static_cast<double>(content.y0) / scale - rect.y;
    const double bottom_inset =
        static_cast<double>(rect.y + rect.h) - static_cast<double>(content.y1 + 1) / scale;
    Check(left_inset >= pad_left, label + " internal content left padding");
    Check(right_inset >= pad_right, label + " internal content right padding");
    Check(top_inset >= pad_top, label + " internal content top padding");
    Check(bottom_inset >= pad_bottom, label + " internal content bottom padding");
  }
  const bool has_footer = footer_top > rect.y;
  const int text_bottom = has_footer
                              ? std::min(bottom - inset, PhysicalFloor(footer_top, scale) - inset)
                              : bottom - inset;
  const PixelBox ink =
      FindPixels(frame, left + inset, top + inset, right - inset, text_bottom, is_ink);
  Check(ink.valid() && ink.count >= 12, label + " readable internal text");
  if (!ink.valid()) {
    return;
  }
  ExpectPixelInside(ink, left + 1, top + 1, right - 1, bottom - 1,
                    label + " internal text inside box");
  const double left_inset = static_cast<double>(ink.x0) / scale - rect.x;
  const double right_inset =
      static_cast<double>(rect.x + rect.w) - static_cast<double>(ink.x1 + 1) / scale;
  const double top_inset = static_cast<double>(ink.y0) / scale - rect.y;
  const double bottom_inset =
      static_cast<double>(rect.y + rect.h) - static_cast<double>(ink.y1 + 1) / scale;
  Check(left_inset >= pad_left, label + " internal text left padding");
  Check(right_inset >= pad_right, label + " internal text right padding");
  Check(top_inset >= pad_top, label + " internal text top padding");
  Check(bottom_inset >= pad_bottom, label + " internal text bottom padding");
  if (two_lines) {
    const float text_top = rect.y + pad_top;
    const float text_limit = has_footer ? footer_top : rect.y + rect.h - pad_bottom;
    const int split = PhysicalFloor((text_top + std::max(text_top, text_limit)) * 0.5f, scale);
    const PixelBox upper =
        FindPixels(frame, left + inset, top + inset, right - inset, split - 1, is_ink);
    const PixelBox lower =
        FindPixels(frame, left + inset, split, right - inset, text_bottom, is_ink);
    Check(upper.valid() && upper.height() >= static_cast<int>(8.0 * scale),
          label + " title line present");
    Check(lower.valid() && lower.height() >= static_cast<int>(8.0 * scale),
          label + " message line present");
    if (upper.valid() && lower.valid()) {
      Check(std::fabs(static_cast<double>(upper.x0 - lower.x0)) <= 2.0 * scale,
            label + " title and message left align");
      Check(lower.y0 >= upper.y1 + static_cast<int>(2.0 * scale),
            label + " title and message do not overlap");
    }
  }
}

struct OverlayControlGeometry {
  wy_rect confirm;
  wy_rect cancel;
  wy_rect close;
  wy_rect dismiss;
  bool has_confirm = false;
  bool has_cancel = false;
  bool has_close = false;
  bool has_dismiss = false;
  float footer_top = 0.0f;
};

void ExpectButtonHasLabel(const Frame& frame, const wy_rect& rect, Rgb face, bool light_label,
                          const std::string& label) {
  const int left = static_cast<int>(std::floor(rect.x)) + 4;
  const int top = static_cast<int>(std::floor(rect.y)) + 4;
  const int right = static_cast<int>(std::floor(rect.x + rect.w)) - 5;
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

OverlayControlGeometry ExpectOverlayControls(client::Context& context, ui::Element& overlay,
                                             const wy_rect& outer, const std::string& label) {
  OverlayControlGeometry controls;
  wy_context* native_context = context.native_handle();
  const wy_component confirm_handle =
      FindComponentByDebugName(native_context, overlay.handle(), "modal.confirm");
  const wy_component cancel_handle =
      FindComponentByDebugName(native_context, overlay.handle(), "modal.cancel");
  const wy_component close_handle =
      FindComponentByDebugName(native_context, overlay.handle(), "modal.close");
  const wy_component dismiss_handle =
      FindComponentByDebugName(native_context, overlay.handle(), "notification.dismiss");
  auto rect_for = [&](wy_component handle, wy_rect* out, bool* present,
                      const std::string& control_label) {
    if (handle == 0) {
      return;
    }
    *present = true;
    const auto layout = client::Component::view(context, handle).layout();
    CheckOk(layout, label + " " + control_label + " layout");
    if (!layout.ok()) {
      return;
    }
    *out = layout.value();
    const wy_rect& rect = *out;
    Check(rect.w > 0.0f && rect.h > 0.0f && rect.x >= outer.x - 0.05f &&
              rect.y >= outer.y - 0.05f && rect.x + rect.w <= outer.x + outer.w + 0.05f &&
              rect.y + rect.h <= outer.y + outer.h + 0.05f,
          label + " " + control_label + " stays inside overlay content");
  };
  rect_for(confirm_handle, &controls.confirm, &controls.has_confirm, "confirm button");
  rect_for(cancel_handle, &controls.cancel, &controls.has_cancel, "cancel button");
  rect_for(close_handle, &controls.close, &controls.has_close, "close button");
  rect_for(dismiss_handle, &controls.dismiss, &controls.has_dismiss, "dismiss button");
  if (controls.has_confirm && controls.has_cancel) {
    Check(controls.cancel.x >= controls.confirm.x + controls.confirm.w - 0.05f,
          label + " cancel follows confirm in footer");
    Check(std::fabs(controls.cancel.y - controls.confirm.y) <= 0.05f,
          label + " footer buttons share a row");
    Check(controls.confirm.y > outer.y + outer.h * 0.35f,
          label + " footer buttons sit below the text area");
    controls.footer_top = controls.confirm.y;
  } else if (controls.has_dismiss) {
    Check(controls.dismiss.y > outer.y + outer.h * 0.35f,
          label + " dismiss button sits below the message");
    controls.footer_top = controls.dismiss.y;
  }
  return controls;
}

void TestChoiceGeometryAcceptance() {
  ui::ApplicationOptions options;
  options.width = 1180;
  options.height = 250;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  auto app = ui::Application::create(options);
  CheckOk(app, "choice geometry application");
  if (!app.ok()) {
    return;
  }
  ui::WindowOptions window_options;
  window_options.native.width = 1180;
  window_options.native.height = 250;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "choice geometry window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  std::vector<std::unique_ptr<ui::Element>> owned;
  const ui::ControlSize sizes[] = {ui::ControlSize::kSmall, ui::ControlSize::kMedium,
                                   ui::ControlSize::kLarge};
  const char* size_names[] = {"small", "medium", "large"};
  const float heights[] = {30.0f, 38.0f, 46.0f};
  ui::Radio* radios[3][2] = {};
  ui::Radio* disabled_radios[3] = {};
  ui::Checkbox* checkboxes[3][2] = {};
  ui::Toggle* toggles[3][2] = {};
  ui::Toggle* disabled_toggles[3] = {};
  const float column_x[] = {20.0f, 160.0f, 300.0f, 440.0f, 580.0f, 720.0f, 860.0f, 1000.0f};
  for (int row = 0; row < 3; ++row) {
    const float y = 20.0f + row * 60.0f;
    auto* radio = OwnedElement<ui::Radio>(owned, page, "R", true, 10 + row, sizes[row]);
    radio->absolute().left(column_x[0]).top(y).width(130.0f);
    radios[row][0] = radio;
    auto* radio_off = OwnedElement<ui::Radio>(owned, page, "R", false, 20 + row, sizes[row]);
    radio_off->absolute().left(column_x[1]).top(y).width(130.0f);
    radios[row][1] = radio_off;
    auto* radio_disabled = OwnedElement<ui::Radio>(owned, page, "R", true, 30 + row, sizes[row]);
    radio_disabled->disabled(true);
    radio_disabled->absolute().left(column_x[2]).top(y).width(130.0f);
    disabled_radios[row] = radio_disabled;
    auto* checkbox = OwnedElement<ui::Checkbox>(owned, page, "C", true, sizes[row]);
    checkbox->absolute().left(column_x[3]).top(y).width(130.0f);
    checkboxes[row][0] = checkbox;
    auto* mixed = OwnedElement<ui::Checkbox>(owned, page, "C", false, sizes[row]);
    mixed->indeterminate(true);
    mixed->absolute().left(column_x[4]).top(y).width(130.0f);
    checkboxes[row][1] = mixed;
    auto* toggle_off = OwnedElement<ui::Toggle>(owned, page, "T", false, sizes[row]);
    toggle_off->absolute().left(column_x[5]).top(y).width(130.0f);
    toggles[row][0] = toggle_off;
    auto* toggle_on = OwnedElement<ui::Toggle>(owned, page, "T", true, sizes[row]);
    toggle_on->absolute().left(column_x[6]).top(y).width(130.0f);
    toggles[row][1] = toggle_on;
    auto* toggle_disabled = OwnedElement<ui::Toggle>(owned, page, "T", true, sizes[row]);
    toggle_disabled->disabled(true);
    toggle_disabled->absolute().left(column_x[7]).top(y).width(130.0f);
    disabled_toggles[row] = toggle_disabled;
  }
  Frame frame = CaptureFrame(*window, "choice geometry");
  for (int row = 0; row < 3; ++row) {
    const float y = 20.0f + row * 60.0f;
    const std::string prefix = std::string("choice/") + size_names[row];
    const wy_rect radio_row =
        ExpectRect(*radios[row][0], column_x[0], y, 130.0f, heights[row], prefix + "/radio");
    ExpectRadioGeometry(frame, radio_row, true, false, false, 1.0, prefix + "/radio-selected");
    const wy_rect radio_off_row =
        ExpectRect(*radios[row][1], column_x[1], y, 130.0f, heights[row], prefix + "/radio-off");
    ExpectRadioGeometry(frame, radio_off_row, false, false, false, 1.0, prefix + "/radio-off");
    const wy_rect disabled_radio_row = ExpectRect(*disabled_radios[row], column_x[2], y, 130.0f,
                                                  heights[row], prefix + "/radio-disabled");
    ExpectRadioGeometry(frame, disabled_radio_row, true, true, false, 1.0,
                        prefix + "/radio-disabled");
    const wy_rect checkbox_row =
        ExpectRect(*checkboxes[row][0], column_x[3], y, 130.0f, heights[row], prefix + "/checkbox");
    ExpectCheckboxGeometry(frame, checkbox_row, true, false, false, false, 1.0,
                           prefix + "/checkbox-checked");
    const wy_rect mixed_row = ExpectRect(*checkboxes[row][1], column_x[4], y, 130.0f, heights[row],
                                         prefix + "/checkbox-mixed");
    ExpectCheckboxGeometry(frame, mixed_row, false, true, false, false, 1.0,
                           prefix + "/checkbox-mixed");
    const wy_rect toggle_off_row =
        ExpectRect(*toggles[row][0], column_x[5], y, 130.0f, heights[row], prefix + "/toggle-off");
    const ToggleGeometry off = ExpectToggleGeometry(frame, toggle_off_row, false, false, false, 1.0,
                                                    prefix + "/toggle-off");
    const wy_rect toggle_on_row =
        ExpectRect(*toggles[row][1], column_x[6], y, 130.0f, heights[row], prefix + "/toggle-on");
    const ToggleGeometry on =
        ExpectToggleGeometry(frame, toggle_on_row, true, false, false, 1.0, prefix + "/toggle-on");
    const wy_rect toggle_disabled_row = ExpectRect(*disabled_toggles[row], column_x[7], y, 130.0f,
                                                   heights[row], prefix + "/toggle-disabled");
    ExpectToggleGeometry(frame, toggle_disabled_row, true, true, false, 1.0,
                         prefix + "/toggle-disabled");
    if (off.knob.valid() && on.knob.valid()) {
      const double off_offset = off.knob.center_x() - off.track.center_x();
      const double on_offset = on.knob.center_x() - on.track.center_x();
      Check(std::fabs(off_offset + on_offset) <= 0.75, prefix + "/toggle knob mirror travel");
      const double off_inset = off.knob.x0 - off.track.x0;
      const double on_inset = on.track.x1 - on.knob.x1;
      Check(std::fabs(off_inset - on_inset) <= 0.75, prefix + "/toggle knob mirror inset");
    }
  }
  // Focus indicator geometry is checked in a separate scene where one element is focused.
  ui::ApplicationOptions focus_options;
  focus_options.width = 620;
  focus_options.height = 90;
  focus_options.headless = true;
  focus_options.renderer = WY_RENDERER_SOFTWARE;
  auto focus_app = ui::Application::create(focus_options);
  CheckOk(focus_app, "choice focus application");
  if (focus_app.ok()) {
    ui::WindowOptions focus_window_options;
    focus_window_options.native.width = 620;
    focus_window_options.native.height = 90;
    focus_window_options.native.hidden = true;
    auto focus_window = focus_app->create_window(focus_window_options);
    CheckOk(focus_window, "choice focus window");
    if (focus_window.ok()) {
      auto focus_root = focus_window->root();
      ui::Container focus_page(focus_root);
      focus_page.width_percent(100.0f).height_percent(100.0f);
      std::vector<std::unique_ptr<ui::Element>> focus_owned;
      auto* focus_radio =
          OwnedElement<ui::Radio>(focus_owned, focus_page, "R", true, 77, ui::ControlSize::kMedium);
      focus_radio->absolute().left(20.0f).top(20.0f).width(160.0f);
      auto* focus_checkbox = OwnedElement<ui::Checkbox>(focus_owned, focus_page, "C", true);
      focus_checkbox->absolute().left(200.0f).top(20.0f).width(160.0f);
      auto* focus_toggle = OwnedElement<ui::Toggle>(focus_owned, focus_page, "T", true);
      focus_toggle->absolute().left(380.0f).top(20.0f).width(160.0f);
      focus_radio->focus(true);
      Frame radio_frame = CaptureFrame(*focus_window, "choice focus radio");
      ExpectRadioGeometry(
          radio_frame, ExpectRect(*focus_radio, 20.0f, 20.0f, 160.0f, 38.0f, "choice/focus-radio"),
          true, false, true, 1.0, "choice/focus-radio");
      focus_checkbox->focus(true);
      Frame checkbox_frame = CaptureFrame(*focus_window, "choice focus checkbox");
      ExpectCheckboxGeometry(
          checkbox_frame,
          ExpectRect(*focus_checkbox, 200.0f, 20.0f, 160.0f, 38.0f, "choice/focus-checkbox"), true,
          false, false, true, 1.0, "choice/focus-checkbox");
      focus_toggle->focus(true);
      Frame toggle_frame = CaptureFrame(*focus_window, "choice focus toggle");
      ExpectToggleGeometry(
          toggle_frame,
          ExpectRect(*focus_toggle, 380.0f, 20.0f, 160.0f, 38.0f, "choice/focus-toggle"), true,
          false, true, 1.0, "choice/focus-toggle");
      Check(focus_window->ui().ok(), "choice focus ui ok");
    }
  }
  Check(window->ui().ok(), "choice geometry ui ok");
}

void TestRangeGeometryAcceptance() {
  ui::ApplicationOptions options;
  options.width = 360;
  options.height = 380;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  auto app = ui::Application::create(options);
  CheckOk(app, "range geometry application");
  if (!app.ok()) {
    return;
  }
  ui::WindowOptions window_options;
  window_options.native.width = 360;
  window_options.native.height = 380;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "range geometry window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  const double values[] = {0.0, 0.25, 0.5, 0.75, 1.0};
  std::vector<std::unique_ptr<ui::Element>> owned;
  std::vector<ui::Range*> ranges;
  for (int index = 0; index < 5; ++index) {
    auto* range = OwnedElement<ui::Range>(owned, page, values[index]);
    range->absolute().left(20.0f).top(20.0f + index * 55.0f).width(260.0f);
    ranges.push_back(range);
  }
  Frame frame = CaptureFrame(*window, "range geometry");
  RangeGeometry metrics[5];
  for (int index = 0; index < 5; ++index) {
    const wy_rect rect = ExpectRect(*ranges[index], 20.0f, 20.0f + index * 55.0f, 260.0f, 38.0f,
                                    "range-geometry/" + std::to_string(values[index]));
    metrics[index] = ExpectRangeGeometry(frame, *ranges[index], rect, values[index], 1.0,
                                         "range-geometry/" + std::to_string(values[index]));
  }
  if (metrics[0].thumb.valid() && metrics[1].thumb.valid() && metrics[2].thumb.valid() &&
      metrics[3].thumb.valid() && metrics[4].thumb.valid()) {
    const double track_mid = (metrics[2].track_left + metrics[2].track_right) * 0.5;
    const double thumb_25 = metrics[1].thumb.center_x();
    const double thumb_50 = metrics[2].thumb.center_x();
    const double thumb_75 = metrics[3].thumb.center_x();
    Check(std::fabs(thumb_50 - track_mid) <= 1.5, "range geometry 0.5 thumb centers on track");
    Check(std::fabs((thumb_25 + thumb_75) * 0.5 - track_mid) <= 2.0,
          "range geometry 0.25/0.75 thumbs symmetric around track center");
    Check(std::fabs((thumb_75 - thumb_25) - 2.0 * (thumb_50 - thumb_25)) <= 2.0,
          "range geometry thumb travel is linear");
  }
  Check(window->ui().ok(), "range geometry ui ok");
}

void RunRangeDragScenario(float content_scale, const std::string& tag) {
  ui::ApplicationOptions options;
  options.width = 420;
  options.height = 200;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  options.content_scale = content_scale;
  auto app = ui::Application::create(options);
  CheckOk(app, "range drag application " + tag);
  if (!app.ok()) {
    return;
  }
  ui::WindowOptions window_options;
  window_options.native.width = 420;
  window_options.native.height = 200;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "range drag window " + tag);
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  std::vector<std::unique_ptr<ui::Element>> owned;
  auto* range = OwnedElement<ui::Range>(owned, page, 0.25);
  range->absolute().left(20.0f).top(20.0f).width(260.0f);
  auto* disabled = OwnedElement<ui::Range>(owned, page, 0.5);
  disabled->absolute().left(20.0f).top(90.0f).width(260.0f);
  disabled->disabled(true);

  auto pointer = [&](int32_t type, double x, double y) {
    const uint32_t button = type == WY_EVENT_POINTER_MOVE ? 0u : 1u;
    CheckOk(client::Diagnostics::inject_pointer(window->context(), type, static_cast<float>(x),
                                                static_cast<float>(y), button),
            "range drag pointer " + tag);
  };
  auto expect_value = [&](double expected, const std::string& label) {
    const double actual = range->value();
    if (std::fabs(actual - expected) > 0.011) {
      std::fprintf(stderr,
                   "client visual check failed: range drag value %s %s expected=%.3f actual=%.3f\n",
                   label.c_str(), tag.c_str(), expected, actual);
      ++failures;
    }
  };
  Frame frame = CaptureFrame(*window, "range drag initial " + tag);
  const wy_rect rect = ExpectRect(*range, 20.0f, 20.0f, 260.0f, 38.0f, "range drag rect " + tag);
  const RangeGeometry initial =
      ExpectRangeGeometry(frame, *range, rect, 0.25, content_scale, "range drag initial " + tag);
  if (!initial.thumb.valid()) {
    return;
  }
  const double track_left = initial.track_left;
  const double track_right = initial.track_right;
  const double track_width = track_right - track_left;
  const double thumb_px = 14.0 * content_scale;
  Check(track_width > thumb_px + 60.0 * content_scale, "range drag track wide enough " + tag);
  const double logical_left = track_left / content_scale;
  const double logical_travel = (track_width - thumb_px) / content_scale;
  auto fraction_x = [&](double fraction) { return logical_left + 7.0 + fraction * logical_travel; };
  const float center_y = rect.y + rect.h * 0.5f;

  auto validate_sync = [&](double value, const std::string& label) {
    Frame current = CaptureFrame(*window, "range drag " + label + " " + tag);
    const RangeGeometry geometry = ExpectRangeGeometry(current, *range, rect, value, content_scale,
                                                       "range drag " + label + " " + tag);
    if (!geometry.thumb.valid()) {
      return;
    }
    const double expected_center = track_left + thumb_px * 0.5 + value * (track_width - thumb_px);
    Check(std::fabs(geometry.thumb.center_x() - expected_center) <= 2.0 * content_scale,
          "range drag thumb follows value " + label + " " + tag);
    if (value >= 0.05) {
      const int band_y0 = PhysicalFloor(rect.y + rect.h * 0.5f - 2.0f, content_scale);
      const int band_y1 = PhysicalCeil(rect.y + rect.h * 0.5f + 2.0f, content_scale);
      const int fill_x0 = static_cast<int>(std::floor(track_left));
      const int fill_x1 = std::max(fill_x0, geometry.thumb.x0 - 1);
      const PixelBox fill = FindPixels(current, fill_x0, band_y0, fill_x1, band_y1,
                                       [](Rgb color) { return Near(color, kBorderStrong, 5); });
      Check(fill.valid(), "range drag fill present " + label + " " + tag);
      if (fill.valid()) {
        Check(std::fabs(static_cast<double>(fill.x0) - track_left) <= 1.5 * content_scale,
              "range drag fill starts at track left " + label + " " + tag);
        Check(static_cast<double>(fill.x1 + 1) >= geometry.thumb.x0 - 3.0 * content_scale,
              "range drag fill connects to thumb " + label + " " + tag);
      }
    }
  };

  // Clicking the real track ends maps to min/max even though the host row
  // continues past the track with a value-text child.
  pointer(WY_EVENT_POINTER_DOWN, track_left / content_scale + 2.0, center_y);
  expect_value(0.0, "track-left-endpoint");
  pointer(WY_EVENT_POINTER_UP, track_left / content_scale + 2.0, center_y);
  validate_sync(0.0, "at-min");
  pointer(WY_EVENT_POINTER_DOWN, track_right / content_scale - 2.0, center_y);
  expect_value(1.0, "track-right-endpoint");
  pointer(WY_EVENT_POINTER_UP, track_right / content_scale - 2.0, center_y);
  validate_sync(1.0, "at-max");

  // Click the real track midpoint, then drag repeatedly in both directions
  // while holding the pointer. Moving outside the control but inside the
  // window must keep tracking the originally pressed Range.
  pointer(WY_EVENT_POINTER_DOWN, fraction_x(0.5), center_y);
  expect_value(0.5, "down-mid");
  validate_sync(0.5, "at-mid");
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.85), center_y);
  expect_value(0.85, "move-right");
  validate_sync(0.85, "at-85");
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.20), center_y);
  expect_value(0.20, "move-left");
  validate_sync(0.20, "at-20");
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.65), center_y);
  expect_value(0.65, "move-right-again");
  pointer(WY_EVENT_POINTER_MOVE, 320.0, 180.0);
  expect_value(1.0, "outside-right");
  pointer(WY_EVENT_POINTER_MOVE, 5.0, 180.0);
  expect_value(0.0, "outside-left");
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.35), center_y);
  expect_value(0.35, "move-back");
  validate_sync(0.35, "at-35");
  pointer(WY_EVENT_POINTER_UP, fraction_x(0.35), center_y);
  expect_value(0.35, "after-up");
  pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.75), center_y);
  expect_value(0.35, "after-up-move");

  // Re-grab the thumb off-center: pressing must not jump, and dragging must
  // preserve the pointer-to-thumb offset.
  range->value(0.50);
  Frame thumb_frame = CaptureFrame(*window, "range drag thumb reset " + tag);
  const RangeGeometry thumb_geometry = ExpectRangeGeometry(
      thumb_frame, *range, rect, 0.50, content_scale, "range drag thumb reset " + tag);
  Check(thumb_geometry.thumb.valid(), "range drag thumb detected " + tag);
  if (thumb_geometry.thumb.valid()) {
    const double thumb_cx = thumb_geometry.thumb.center_x() / content_scale;
    const double press_x = thumb_cx + 5.0;
    pointer(WY_EVENT_POINTER_DOWN, press_x, center_y);
    expect_value(0.50, "thumb-no-jump");
    pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.65) + 5.0, center_y);
    expect_value(0.65, "thumb-drag");
    validate_sync(0.65, "thumb-at-65");
    pointer(WY_EVENT_POINTER_UP, fraction_x(0.65) + 5.0, center_y);
    pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.30), center_y);
    expect_value(0.65, "thumb-after-up-move");
  }

  // Clicking the value-text child and interacting with a disabled Range must
  // not change the value.
  range->value(0.40);
  Frame text_frame = CaptureFrame(*window, "range drag value text " + tag);
  const int row_y0 = PhysicalFloor(rect.y, content_scale);
  const int row_x1 = PhysicalCeil(rect.x + rect.w, content_scale) - 1;
  const int row_y1 = PhysicalCeil(rect.y + rect.h, content_scale) - 1;
  const int text_x0 = static_cast<int>(std::ceil(track_right + 3.0 * content_scale));
  const PixelBox text = FindPixels(
      text_frame, text_x0, row_y0 + 2, row_x1, row_y1 - 2,
      [](Rgb color) { return Neutral(color, 6) && Luma(color) >= 60 && Luma(color) <= 180; });
  Check(text.valid(), "range drag value text detected " + tag);
  if (text.valid()) {
    const double text_x = text.center_x() / content_scale;
    const double text_y = text.center_y() / content_scale;
    pointer(WY_EVENT_POINTER_DOWN, text_x, text_y);
    pointer(WY_EVENT_POINTER_UP, text_x, text_y);
    expect_value(0.40, "value-text-click");
    pointer(WY_EVENT_POINTER_MOVE, fraction_x(0.80), text_y);
    expect_value(0.40, "value-text-after-move");
  }
  const wy_rect disabled_rect =
      ExpectRect(*disabled, 20.0f, 90.0f, 260.0f, 38.0f, "range drag disabled rect " + tag);
  pointer(WY_EVENT_POINTER_DOWN, disabled_rect.x + disabled_rect.w * 0.5f,
          disabled_rect.y + disabled_rect.h * 0.5f);
  pointer(WY_EVENT_POINTER_MOVE, disabled_rect.x + disabled_rect.w * 0.25f,
          disabled_rect.y + disabled_rect.h * 0.5f);
  pointer(WY_EVENT_POINTER_UP, disabled_rect.x + disabled_rect.w * 0.25f,
          disabled_rect.y + disabled_rect.h * 0.5f);
  Check(std::fabs(disabled->value() - 0.5) <= 1.0e-6, "range disabled ignores pointer " + tag);
  Check(window->ui().ok(), "range drag ui ok " + tag);
}

void TestRangePointerDragAcceptance() {
  RunRangeDragScenario(1.0f, "1x");
  RunRangeDragScenario(1.5f, "1.5x");
}

void TestDisplayGeometryAcceptance() {
  {
    ui::ApplicationOptions options;
    options.width = 960;
    options.height = 380;
    options.headless = true;
    options.renderer = WY_RENDERER_SOFTWARE;
    auto app = ui::Application::create(options);
    CheckOk(app, "display geometry application");
    if (!app.ok()) {
      return;
    }
    ui::WindowOptions window_options;
    window_options.native.width = 960;
    window_options.native.height = 380;
    window_options.native.hidden = true;
    auto window = app->create_window(window_options);
    CheckOk(window, "display geometry window");
    if (!window.ok()) {
      return;
    }
    auto root = window->root();
    ui::Container page(root);
    page.width_percent(100.0f).height_percent(100.0f);
    std::vector<std::unique_ptr<ui::Element>> owned;
    auto* badge9 = OwnedElement<ui::Badge>(owned, page, "9");
    badge9->absolute().left(20.0f).top(20.0f).width(40.0f);
    auto* badge99 = OwnedElement<ui::Badge>(owned, page, "99");
    badge99->absolute().left(80.0f).top(20.0f).width(40.0f);
    auto* badge_text = OwnedElement<ui::Badge>(owned, page, "Saved");
    badge_text->absolute().left(140.0f).top(20.0f).width(80.0f);

    auto* progress_parent_25 = OwnedElement<ui::Container>(owned, page);
    progress_parent_25->absolute().left(20.0f).top(60.0f).width(240.0f).height(12.0f);
    auto* progress_25 = OwnedElement<ui::ProgressBar>(owned, *progress_parent_25, 0.25);
    auto* progress_parent_50 = OwnedElement<ui::Container>(owned, page);
    progress_parent_50->absolute().left(280.0f).top(60.0f).width(240.0f).height(12.0f);
    auto* progress_50 = OwnedElement<ui::ProgressBar>(owned, *progress_parent_50, 0.5);
    auto* progress_parent_100 = OwnedElement<ui::Container>(owned, page);
    progress_parent_100->absolute().left(540.0f).top(60.0f).width(240.0f).height(12.0f);
    auto* progress_100 = OwnedElement<ui::ProgressBar>(owned, *progress_parent_100, 1.0);
    auto* progress_parent_0 = OwnedElement<ui::Container>(owned, page);
    progress_parent_0->absolute().left(20.0f).top(90.0f).width(240.0f).height(12.0f);
    auto* progress_0 = OwnedElement<ui::ProgressBar>(owned, *progress_parent_0, 0.0);
    auto* progress_parent_vertical = OwnedElement<ui::Container>(owned, page);
    progress_parent_vertical->absolute().left(20.0f).top(130.0f).width(12.0f).height(180.0f);
    auto* progress_vertical = OwnedElement<ui::ProgressBar>(owned, *progress_parent_vertical, 0.5);
    progress_vertical->vertical(true);
    auto* spinner_small = OwnedElement<ui::Spinner>(owned, page, 28.0f);
    spinner_small->absolute().left(80.0f).top(130.0f);
    auto* spinner_large = OwnedElement<ui::Spinner>(owned, page, 48.0f);
    spinner_large->absolute().left(130.0f).top(130.0f);

    auto* scroll_parent_0 = OwnedElement<ui::Container>(owned, page);
    scroll_parent_0->absolute().left(240.0f).top(130.0f).width(8.0f).height(160.0f);
    auto* scroll_0 =
        OwnedElement<ui::ScrollBar>(owned, *scroll_parent_0, true, 0.0, 0.0, 1.0, 8.0f);
    auto* scroll_parent_mid = OwnedElement<ui::Container>(owned, page);
    scroll_parent_mid->absolute().left(270.0f).top(130.0f).width(8.0f).height(160.0f);
    auto* scroll_mid =
        OwnedElement<ui::ScrollBar>(owned, *scroll_parent_mid, true, 0.5, 0.0, 1.0, 8.0f);
    auto* scroll_parent_end = OwnedElement<ui::Container>(owned, page);
    scroll_parent_end->absolute().left(300.0f).top(130.0f).width(8.0f).height(160.0f);
    auto* scroll_end =
        OwnedElement<ui::ScrollBar>(owned, *scroll_parent_end, true, 1.0, 0.0, 1.0, 8.0f);
    auto* horizontal_parent_mid = OwnedElement<ui::Container>(owned, page);
    horizontal_parent_mid->absolute().left(360.0f).top(130.0f).width(160.0f).height(8.0f);
    auto* horizontal_mid =
        OwnedElement<ui::ScrollBar>(owned, *horizontal_parent_mid, false, 0.5, 0.0, 1.0, 8.0f);
    auto* horizontal_parent_0 = OwnedElement<ui::Container>(owned, page);
    horizontal_parent_0->absolute().left(360.0f).top(150.0f).width(160.0f).height(8.0f);
    auto* horizontal_0 =
        OwnedElement<ui::ScrollBar>(owned, *horizontal_parent_0, false, 0.0, 0.0, 1.0, 8.0f);
    auto* horizontal_parent_1 = OwnedElement<ui::Container>(owned, page);
    horizontal_parent_1->absolute().left(360.0f).top(170.0f).width(160.0f).height(8.0f);
    auto* horizontal_1 =
        OwnedElement<ui::ScrollBar>(owned, *horizontal_parent_1, false, 1.0, 0.0, 1.0, 8.0f);

    Frame frame = CaptureFrame(*window, "display geometry");
    ExpectBadgeGeometry(frame, ExpectRect(*badge9, 20.0f, 20.0f, 40.0f, 20.0f, "display/badge9"),
                        1.0, "display/badge9");
    ExpectBadgeGeometry(frame, ExpectRect(*badge99, 80.0f, 20.0f, 40.0f, 20.0f, "display/badge99"),
                        1.0, "display/badge99");
    ExpectBadgeGeometry(frame,
                        ExpectRect(*badge_text, 140.0f, 20.0f, 80.0f, 20.0f, "display/badgeText"),
                        1.0, "display/badgeText");
    ExpectProgressHorizontalGeometry(
        frame, ExpectRect(*progress_25, 20.0f, 60.0f, 240.0f, 12.0f, "display/progress25"), 0.25,
        1.0, "display/progress25");
    ExpectProgressHorizontalGeometry(
        frame, ExpectRect(*progress_50, 280.0f, 60.0f, 240.0f, 12.0f, "display/progress50"), 0.5,
        1.0, "display/progress50");
    ExpectProgressHorizontalGeometry(
        frame, ExpectRect(*progress_100, 540.0f, 60.0f, 240.0f, 12.0f, "display/progress100"), 1.0,
        1.0, "display/progress100");
    ExpectProgressHorizontalGeometry(
        frame, ExpectRect(*progress_0, 20.0f, 90.0f, 240.0f, 12.0f, "display/progress0"), 0.0, 1.0,
        "display/progress0");
    ExpectProgressVerticalGeometry(
        frame,
        ExpectRect(*progress_vertical, 20.0f, 130.0f, 12.0f, 180.0f, "display/progressVertical"),
        0.5, 1.0, "display/progressVertical");
    ExpectSpinnerGeometry(
        frame, ExpectRect(*spinner_small, 80.0f, 130.0f, 28.0f, 28.0f, "display/spinnerSmall"), 1.0,
        "display/spinnerSmall");
    ExpectSpinnerGeometry(
        frame, ExpectRect(*spinner_large, 130.0f, 130.0f, 48.0f, 48.0f, "display/spinnerLarge"),
        1.0, "display/spinnerLarge");
    ExpectScrollbarGeometry(frame,
                            ExpectRect(*scroll_0, 240.0f, 130.0f, 8.0f, 160.0f, "display/scroll0"),
                            true, 0.0, 1.0, "display/scroll0");
    ExpectScrollbarGeometry(
        frame, ExpectRect(*scroll_mid, 270.0f, 130.0f, 8.0f, 160.0f, "display/scrollMid"), true,
        0.5, 1.0, "display/scrollMid");
    ExpectScrollbarGeometry(
        frame, ExpectRect(*scroll_end, 300.0f, 130.0f, 8.0f, 160.0f, "display/scrollEnd"), true,
        1.0, 1.0, "display/scrollEnd");
    ExpectScrollbarGeometry(
        frame,
        ExpectRect(*horizontal_mid, 360.0f, 130.0f, 160.0f, 8.0f, "display/scrollHorizontalMid"),
        false, 0.5, 1.0, "display/scrollHorizontalMid");
    ExpectScrollbarGeometry(
        frame, ExpectRect(*horizontal_0, 360.0f, 150.0f, 160.0f, 8.0f, "display/scrollHorizontal0"),
        false, 0.0, 1.0, "display/scrollHorizontal0");
    ExpectScrollbarGeometry(
        frame, ExpectRect(*horizontal_1, 360.0f, 170.0f, 160.0f, 8.0f, "display/scrollHorizontal1"),
        false, 1.0, 1.0, "display/scrollHorizontal1");
    Check(window->ui().ok(), "display geometry ui ok");
  }
  {
    ui::ApplicationOptions options;
    options.width = 840;
    options.height = 380;
    options.headless = true;
    options.renderer = WY_RENDERER_SOFTWARE;
    auto app = ui::Application::create(options);
    CheckOk(app, "list overlay geometry application");
    if (!app.ok()) {
      return;
    }
    ui::WindowOptions window_options;
    window_options.native.width = 840;
    window_options.native.height = 380;
    window_options.native.hidden = true;
    auto window = app->create_window(window_options);
    CheckOk(window, "list overlay geometry window");
    if (!window.ok()) {
      return;
    }
    auto root = window->root();
    ui::Container page(root);
    page.width_percent(100.0f).height_percent(100.0f);
    std::vector<std::unique_ptr<ui::Element>> owned;
    auto* list = OwnedElement<ui::List>(owned, page, 120.0f, 28.0f);
    list->absolute().left(20.0f).top(20.0f).width(240.0f);
    list->append_item("Alpha").append_item("Beta").append_item("Gamma");
    auto* area = OwnedElement<ui::ScrollArea>(owned, page, 80.0f);
    area->absolute().left(300.0f).top(20.0f).width(200.0f);
    auto* area_content = OwnedElement<ui::Container>(owned, *area);
    area_content->absolute().left(0.0f).top(0.0f).width_percent(100.0f).height(120.0f);
    area_content->background(client::Color::rgb(0x202020));
    area->max_offset(100.0).offset(20.0);
    auto* modal = OwnedElement<ui::Modal>(owned, page, "Confirm", "Continue?");
    modal->absolute().left(20.0f).top(160.0f);
    modal->open(true);
    auto* notification = OwnedElement<ui::Notification>(owned, page, "Saved");
    notification->absolute().left(460.0f).top(160.0f);
    notification->show();
    auto* tooltip = OwnedElement<ui::Tooltip>(owned, page, "Tooltip text");
    tooltip->absolute().left(460.0f).top(260.0f);
    tooltip->show();

    Frame frame = CaptureFrame(*window, "list overlay geometry");
    const wy_rect list_rect = ExpectRect(*list, 20.0f, 20.0f, 240.0f, 120.0f, "geometry/list");
    ExpectListGeometry(frame, list_rect, 28.0f, 3, 1.0, "geometry/list");

    const wy_rect area_rect =
        ExpectRect(*area, 300.0f, 20.0f, 200.0f, 80.0f, "geometry/scrollArea");
    const int area_left = PhysicalFloor(area_rect.x, 1.0);
    const int area_top = PhysicalFloor(area_rect.y, 1.0);
    const int area_right = PhysicalCeil(area_rect.x + area_rect.w, 1.0) - 1;
    const int area_bottom = PhysicalCeil(area_rect.y + area_rect.h, 1.0) - 1;
    const int center_x = (area_left + area_right) / 2;
    const int center_y = (area_top + area_bottom) / 2;
    Check(Neutral(frame.At(center_x, area_top), 8) && Luma(frame.At(center_x, area_top)) >= 180,
          "geometry/scrollArea top border preserved");
    Check(
        Neutral(frame.At(center_x, area_bottom), 8) && Luma(frame.At(center_x, area_bottom)) >= 180,
        "geometry/scrollArea bottom border preserved");
    Check(Neutral(frame.At(area_left, center_y), 8) && Luma(frame.At(area_left, center_y)) >= 180,
          "geometry/scrollArea left border preserved");
    Check(Neutral(frame.At(area_right, center_y), 8) && Luma(frame.At(area_right, center_y)) >= 180,
          "geometry/scrollArea right border preserved");
    const PixelBox dark = FindPixels(frame, area_left - 6, area_top - 6, area_right + 6,
                                     area_bottom + 6, [](Rgb color) { return Luma(color) < 80; });
    ExpectPixelInside(dark, area_left, area_top, area_right, area_bottom,
                      "geometry/scrollArea content stays clipped");

    ExpectOverlayAnchorRect(*modal, 20.0f, 160.0f, 420.0f, "geometry/modal");
    ExpectOverlayAnchorRect(*notification, 460.0f, 160.0f, 320.0f, "geometry/notification");
    ExpectOverlayAnchorRect(*tooltip, 460.0f, 260.0f, 0.0f, "geometry/tooltip");
    const wy_rect modal_rect = LayoutRect(*modal, "geometry/modal");
    const OverlayPadding modal_pad = PaddingOf(*modal);
    const OverlayControlGeometry modal_controls =
        ExpectOverlayControls(window->context(), *modal, modal_rect, "geometry/modal");
    Check(modal_controls.has_confirm && modal_controls.has_cancel && modal_controls.has_close,
          "geometry/modal built-in close/confirm/cancel controls present");
    ExpectOverlayContentGeometry(frame, modal_rect, modal_pad.left, modal_pad.right, modal_pad.top,
                                 modal_pad.bottom, true, 1.0, "geometry/modal",
                                 modal_controls.footer_top);
    if (modal_controls.has_confirm) {
      ExpectButtonFace(frame, modal_controls.confirm, kPrimary, "geometry/modal confirm face");
      ExpectButtonHasLabel(frame, modal_controls.confirm, kPrimary, true,
                           "geometry/modal confirm label");
    }
    if (modal_controls.has_cancel) {
      ExpectButtonFace(frame, modal_controls.cancel, kControlFace, "geometry/modal cancel face");
      ExpectButtonHasLabel(frame, modal_controls.cancel, kControlFace, false,
                           "geometry/modal cancel label");
    }
    const wy_rect notification_rect = LayoutRect(*notification, "geometry/notification");
    const OverlayPadding notification_pad = PaddingOf(*notification);
    const OverlayControlGeometry notification_controls = ExpectOverlayControls(
        window->context(), *notification, notification_rect, "geometry/notification");
    Check(notification_controls.has_dismiss, "geometry/notification dismiss control present");
    ExpectOverlayContentGeometry(frame, notification_rect, notification_pad.left,
                                 notification_pad.right, notification_pad.top,
                                 notification_pad.bottom, false, 1.0, "geometry/notification",
                                 notification_controls.footer_top);
    if (notification_controls.has_dismiss) {
      ExpectButtonFace(frame, notification_controls.dismiss, kControlFace,
                       "geometry/notification dismiss face");
      ExpectButtonHasLabel(frame, notification_controls.dismiss, kControlFace, false,
                           "geometry/notification dismiss label");
    }
    const wy_rect tooltip_rect = LayoutRect(*tooltip, "geometry/tooltip");
    const OverlayPadding tooltip_pad = PaddingOf(*tooltip);
    ExpectOverlayContentGeometry(frame, tooltip_rect, tooltip_pad.left, tooltip_pad.right,
                                 tooltip_pad.top, tooltip_pad.bottom, false, 1.0,
                                 "geometry/tooltip");
    Check(window->ui().ok(), "list overlay geometry ui ok");
  }
}

void TestFractionalScaleGeometryAcceptance() {
  constexpr double kScale = 1.5;
  {
    ui::ApplicationOptions options;
    options.width = 640;
    options.height = 340;
    options.headless = true;
    options.renderer = WY_RENDERER_SOFTWARE;
    options.content_scale = 1.5f;
    auto app = ui::Application::create(options);
    CheckOk(app, "fractional scale application");
    if (!app.ok()) {
      return;
    }
    ui::WindowOptions window_options;
    window_options.native.width = 640;
    window_options.native.height = 340;
    window_options.native.hidden = true;
    auto window = app->create_window(window_options);
    CheckOk(window, "fractional scale window");
    if (!window.ok()) {
      return;
    }
    auto root = window->root();
    ui::Container page(root);
    page.width_percent(100.0f).height_percent(100.0f);
    std::vector<std::unique_ptr<ui::Element>> owned;
    auto* radio = OwnedElement<ui::Radio>(owned, page, "R", true, 41);
    radio->absolute().left(20.0f).top(20.0f).width(150.0f);
    auto* checkbox = OwnedElement<ui::Checkbox>(owned, page, "C", true);
    checkbox->absolute().left(190.0f).top(20.0f).width(150.0f);
    auto* toggle = OwnedElement<ui::Toggle>(owned, page, "T", true);
    toggle->absolute().left(360.0f).top(20.0f).width(150.0f);
    auto* badge = OwnedElement<ui::Badge>(owned, page, "99");
    badge->absolute().left(540.0f).top(20.0f).width(40.0f);
    auto* range = OwnedElement<ui::Range>(owned, page, 0.5);
    range->absolute().left(20.0f).top(80.0f).width(260.0f);
    auto* button = OwnedElement<ui::Button>(owned, page, "Save", ui::ButtonVariant::kOutline,
                                            ui::ControlSize::kMedium);
    button->absolute().left(300.0f).top(80.0f).width(130.0f);
    auto* icon = OwnedElement<ui::IconButton>(owned, page, "+");
    icon->size(ui::ControlSize::kMedium);
    icon->absolute().left(460.0f).top(80.0f);
    auto* input = OwnedElement<ui::Input>(owned, page, "Placeholder");
    input->absolute().left(20.0f).top(140.0f).width(260.0f);
    auto* text_area = OwnedElement<ui::TextArea>(owned, page, "Notes");
    text_area->absolute().left(20.0f).top(200.0f).width(260.0f);
    auto* progress_parent = OwnedElement<ui::Container>(owned, page);
    progress_parent->absolute().left(300.0f).top(140.0f).width(240.0f).height(12.0f);
    auto* progress = OwnedElement<ui::ProgressBar>(owned, *progress_parent, 0.5);
    auto* vertical_parent = OwnedElement<ui::Container>(owned, page);
    vertical_parent->absolute().left(580.0f).top(140.0f).width(12.0f).height(160.0f);
    auto* vertical_progress = OwnedElement<ui::ProgressBar>(owned, *vertical_parent, 0.5);
    vertical_progress->vertical(true);
    auto* spinner = OwnedElement<ui::Spinner>(owned, page, 28.0f);
    spinner->absolute().left(300.0f).top(170.0f);

    Frame frame = CaptureFrame(*window, "fractional scale geometry");
    Check(frame.width == 960 && frame.height == 510, "fractional scale frame dimensions");
    const wy_rect radio_rect = ExpectRect(*radio, 20.0f, 20.0f, 150.0f, 38.0f, "scale/radio");
    ExpectRadioGeometry(frame, radio_rect, true, false, false, kScale, "scale/radio");
    const wy_rect checkbox_rect =
        ExpectRect(*checkbox, 190.0f, 20.0f, 150.0f, 38.0f, "scale/checkbox");
    ExpectCheckboxGeometry(frame, checkbox_rect, true, false, false, false, kScale,
                           "scale/checkbox");
    const wy_rect toggle_rect = ExpectRect(*toggle, 360.0f, 20.0f, 150.0f, 38.0f, "scale/toggle");
    ExpectToggleGeometry(frame, toggle_rect, true, false, false, kScale, "scale/toggle");
    ExpectBadgeGeometry(frame, ExpectRect(*badge, 540.0f, 20.0f, 40.0f, 20.0f, "scale/badge"),
                        kScale, "scale/badge");
    const wy_rect range_rect = ExpectRect(*range, 20.0f, 80.0f, 260.0f, 38.0f, "scale/range");
    const RangeGeometry range_metrics =
        ExpectRangeGeometry(frame, *range, range_rect, 0.5, kScale, "scale/range");
    if (range_metrics.thumb.valid()) {
      const double track_mid = (range_metrics.track_left + range_metrics.track_right) * 0.5;
      Check(std::fabs(range_metrics.thumb.center_x() - track_mid) <= 1.5 * kScale,
            "scale/range 0.5 thumb centers on track");
    }
    const wy_rect button_rect = ExpectRect(*button, 300.0f, 80.0f, 130.0f, 38.0f, "scale/button");
    {
      const int scan_left = PhysicalFloor(button_rect.x + 6.0f, kScale);
      const int scan_top = PhysicalFloor(button_rect.y + 4.0f, kScale);
      const int scan_right = PhysicalCeil(button_rect.x + button_rect.w - 6.0f, kScale) - 1;
      const int scan_bottom = PhysicalCeil(button_rect.y + button_rect.h - 5.0f, kScale) - 1;
      const int face_luma = Luma(kControlFace);
      const PixelBox label_ink =
          FindPixels(frame, scan_left, scan_top, scan_right, scan_bottom,
                     [&](Rgb color) { return face_luma - Luma(color) >= 40; });
      ExpectPixelCenter(label_ink, LogicalCenterX(button_rect) * kScale,
                        LogicalCenterY(button_rect) * kScale, 1.25 * kScale,
                        "scale/button label center");
      ExpectPixelInside(label_ink, scan_left + 1, scan_top + 1, scan_right - 1, scan_bottom - 1,
                        "scale/button label inside interior");
    }
    const wy_rect icon_rect = ExpectRect(*icon, 460.0f, 80.0f, 38.0f, 38.0f, "scale/icon");
    {
      const int left = PhysicalFloor(icon_rect.x, kScale);
      const int top = PhysicalFloor(icon_rect.y, kScale);
      const int size = PhysicalRound(icon_rect.w, kScale);
      const int cx = left + size / 2;
      const int cy = top + size / 2;
      const int radius = size / 2;
      const int face_luma = Luma(kControlFace);
      PixelBox glyph;
      for (int y = top; y < top + size; ++y) {
        for (int x = left; x < left + size; ++x) {
          const int dx = x - cx;
          const int dy = y - cy;
          if (dx * dx + dy * dy > (radius - 6) * (radius - 6)) {
            continue;
          }
          if (face_luma - Luma(frame.At(x, y)) >= 40) {
            glyph.add(x, y);
          }
        }
      }
      ExpectPixelCenter(glyph, LogicalCenterX(icon_rect) * kScale,
                        LogicalCenterY(icon_rect) * kScale, 1.0 * kScale,
                        "scale/icon glyph center");
    }
    ExpectInputTextGeometry(frame, ExpectRect(*input, 20.0f, 140.0f, 260.0f, 38.0f, "scale/input"),
                            FieldText::kPlaceholder, false, kScale, "scale/input");
    const wy_rect text_area_rect =
        ExpectRect(*text_area, 20.0f, 200.0f, 260.0f, 104.5f, "scale/textarea");
    ExpectTextAreaTextGeometry(frame, text_area_rect, FieldText::kPlaceholder, false, kScale,
                               "scale/textarea");
    ExpectProgressHorizontalGeometry(
        frame, ExpectRect(*progress, 300.0f, 140.0f, 240.0f, 12.0f, "scale/progress"), 0.5, kScale,
        "scale/progress");
    ExpectProgressVerticalGeometry(
        frame,
        ExpectRect(*vertical_progress, 580.0f, 140.0f, 12.0f, 160.0f, "scale/progressVertical"),
        0.5, kScale, "scale/progressVertical");
    ExpectSpinnerGeometry(frame,
                          ExpectRect(*spinner, 300.0f, 170.0f, 28.0f, 28.0f, "scale/spinner"),
                          kScale, "scale/spinner");
    Check(window->ui().ok(), "fractional scale ui ok");
  }
  {
    ui::ApplicationOptions options;
    options.width = 640;
    options.height = 280;
    options.headless = true;
    options.renderer = WY_RENDERER_SOFTWARE;
    options.content_scale = 1.5f;
    auto app = ui::Application::create(options);
    CheckOk(app, "fractional list application");
    if (!app.ok()) {
      return;
    }
    ui::WindowOptions window_options;
    window_options.native.width = 640;
    window_options.native.height = 280;
    window_options.native.hidden = true;
    auto window = app->create_window(window_options);
    CheckOk(window, "fractional list window");
    if (!window.ok()) {
      return;
    }
    auto root = window->root();
    ui::Container page(root);
    page.width_percent(100.0f).height_percent(100.0f);
    std::vector<std::unique_ptr<ui::Element>> owned;
    auto* list = OwnedElement<ui::List>(owned, page, 84.0f, 28.0f);
    list->absolute().left(20.0f).top(20.0f).width(240.0f);
    list->append_item("Alpha").append_item("Beta").append_item("Gamma");
    auto* area = OwnedElement<ui::ScrollArea>(owned, page, 80.0f);
    area->absolute().left(300.0f).top(20.0f).width(200.0f);
    auto* area_content = OwnedElement<ui::Container>(owned, *area);
    area_content->absolute().left(0.0f).top(0.0f).width_percent(100.0f).height(120.0f);
    area_content->background(client::Color::rgb(0x202020));
    area->max_offset(100.0).offset(20.0);
    auto* scroll_0_parent = OwnedElement<ui::Container>(owned, page);
    scroll_0_parent->absolute().left(530.0f).top(20.0f).width(8.0f).height(100.0f);
    auto* scroll_0 =
        OwnedElement<ui::ScrollBar>(owned, *scroll_0_parent, true, 0.0, 0.0, 1.0, 8.0f);
    auto* scroll_mid_parent = OwnedElement<ui::Container>(owned, page);
    scroll_mid_parent->absolute().left(550.0f).top(20.0f).width(8.0f).height(100.0f);
    auto* scroll_mid =
        OwnedElement<ui::ScrollBar>(owned, *scroll_mid_parent, true, 0.5, 0.0, 1.0, 8.0f);
    auto* horizontal_parent = OwnedElement<ui::Container>(owned, page);
    horizontal_parent->absolute().left(180.0f).top(106.0f).width(160.0f).height(8.0f);
    auto* horizontal_mid =
        OwnedElement<ui::ScrollBar>(owned, *horizontal_parent, false, 0.5, 0.0, 1.0, 8.0f);
    auto* modal = OwnedElement<ui::Modal>(owned, page, "Confirm", "Continue?");
    modal->absolute().left(20.0f).top(140.0f);
    modal->open(true);
    auto* notification = OwnedElement<ui::Notification>(owned, page, "Saved");
    notification->absolute().left(460.0f).top(140.0f);
    notification->show();
    auto* tooltip = OwnedElement<ui::Tooltip>(owned, page, "Tooltip text");
    tooltip->absolute().left(460.0f).top(240.0f);
    tooltip->show();

    Frame frame = CaptureFrame(*window, "fractional list geometry");
    Check(frame.width == 960 && frame.height == 420, "fractional list frame dimensions");
    const wy_rect list_rect = ExpectRect(*list, 20.0f, 20.0f, 240.0f, 84.0f, "scale/list");
    ExpectListGeometry(frame, list_rect, 28.0f, 3, kScale, "scale/list");
    const wy_rect area_rect = ExpectRect(*area, 300.0f, 20.0f, 200.0f, 80.0f, "scale/scrollArea");
    const int area_left = PhysicalFloor(area_rect.x, kScale);
    const int area_top = PhysicalFloor(area_rect.y, kScale);
    const int area_right = PhysicalCeil(area_rect.x + area_rect.w, kScale) - 1;
    const int area_bottom = PhysicalCeil(area_rect.y + area_rect.h, kScale) - 1;
    const int center_x = (area_left + area_right) / 2;
    const int center_y = (area_top + area_bottom) / 2;
    Check(Neutral(frame.At(center_x, area_top), 8) && Luma(frame.At(center_x, area_top)) >= 180,
          "scale/scrollArea top border preserved");
    Check(
        Neutral(frame.At(center_x, area_bottom), 8) && Luma(frame.At(center_x, area_bottom)) >= 180,
        "scale/scrollArea bottom border preserved");
    Check(Neutral(frame.At(area_left, center_y), 8) && Luma(frame.At(area_left, center_y)) >= 180,
          "scale/scrollArea left border preserved");
    Check(Neutral(frame.At(area_right, center_y), 8) && Luma(frame.At(area_right, center_y)) >= 180,
          "scale/scrollArea right border preserved");
    const PixelBox dark = FindPixels(frame, area_left - 9, area_top - 9, area_right + 9,
                                     area_bottom + 9, [](Rgb color) { return Luma(color) < 80; });
    ExpectPixelInside(dark, area_left, area_top, area_right, area_bottom,
                      "scale/scrollArea content stays clipped");
    ExpectScrollbarGeometry(frame,
                            ExpectRect(*scroll_0, 530.0f, 20.0f, 8.0f, 100.0f, "scale/scroll0"),
                            true, 0.0, kScale, "scale/scroll0");
    ExpectScrollbarGeometry(frame,
                            ExpectRect(*scroll_mid, 550.0f, 20.0f, 8.0f, 100.0f, "scale/scrollMid"),
                            true, 0.5, kScale, "scale/scrollMid");
    ExpectScrollbarGeometry(
        frame, ExpectRect(*horizontal_mid, 180.0f, 106.0f, 160.0f, 8.0f, "scale/scrollHorizontal"),
        false, 0.5, kScale, "scale/scrollHorizontal");
    ExpectOverlayAnchorRect(*modal, 20.0f, 140.0f, 420.0f, "scale/modal");
    ExpectOverlayAnchorRect(*notification, 460.0f, 140.0f, 320.0f, "scale/notification");
    ExpectOverlayAnchorRect(*tooltip, 460.0f, 240.0f, 0.0f, "scale/tooltip");
    const wy_rect modal_rect = LayoutRect(*modal, "scale/modal");
    const OverlayPadding modal_pad = PaddingOf(*modal);
    const OverlayControlGeometry modal_controls =
        ExpectOverlayControls(window->context(), *modal, modal_rect, "scale/modal");
    Check(modal_controls.has_confirm && modal_controls.has_cancel && modal_controls.has_close,
          "scale/modal built-in close/confirm/cancel controls present");
    ExpectOverlayContentGeometry(frame, modal_rect, modal_pad.left, modal_pad.right, modal_pad.top,
                                 modal_pad.bottom, true, kScale, "scale/modal",
                                 modal_controls.footer_top);
    const wy_rect notification_rect = LayoutRect(*notification, "scale/notification");
    const OverlayPadding notification_pad = PaddingOf(*notification);
    const OverlayControlGeometry notification_controls = ExpectOverlayControls(
        window->context(), *notification, notification_rect, "scale/notification");
    Check(notification_controls.has_dismiss, "scale/notification dismiss control present");
    ExpectOverlayContentGeometry(frame, notification_rect, notification_pad.left,
                                 notification_pad.right, notification_pad.top,
                                 notification_pad.bottom, false, kScale, "scale/notification",
                                 notification_controls.footer_top);
    const wy_rect tooltip_rect = LayoutRect(*tooltip, "scale/tooltip");
    const OverlayPadding tooltip_pad = PaddingOf(*tooltip);
    ExpectOverlayContentGeometry(frame, tooltip_rect, tooltip_pad.left, tooltip_pad.right,
                                 tooltip_pad.top, tooltip_pad.bottom, false, kScale,
                                 "scale/tooltip");
    Check(window->ui().ok(), "fractional list ui ok");
  }
}

class VisualListModel final : public ui::ListModel {
 public:
  uint32_t count() const override { return 24; }
  ui::ListItem item(uint32_t index) const override {
    ui::ListItem result;
    result.text = "Virtual row " + std::to_string(index);
    result.a11y_name = result.text;
    result.height = 24.0f;
    result.role = client::A11yRole::kListItem;
    return result;
  }
};

struct ScannedInkLine {
  int top = 0;
  int bottom = 0;
  int left = 0;
  int right = 0;
  int pixels = 0;
};

std::vector<ScannedInkLine> ScanDarkLines(const Frame& frame, int x0, int y0, int x1, int y1,
                                          int luma_threshold = 110) {
  std::vector<ScannedInkLine> lines;
  x0 = std::max(0, x0);
  y0 = std::max(0, y0);
  x1 = std::min(static_cast<int>(frame.width) - 1, x1);
  y1 = std::min(static_cast<int>(frame.height) - 1, y1);
  if (x1 < x0 || y1 < y0) {
    return lines;
  }
  ScannedInkLine current;
  bool active = false;
  for (int y = y0; y <= y1; ++y) {
    int first = -1;
    int last = -1;
    int count = 0;
    for (int x = x0; x <= x1; ++x) {
      if (Luma(frame.At(x, y)) < luma_threshold) {
        if (first < 0) {
          first = x;
        }
        last = x;
        ++count;
      }
    }
    if (count > 0) {
      if (!active) {
        current = ScannedInkLine{y, y, first, last, count};
        active = true;
      } else {
        current.bottom = y;
        current.left = std::min(current.left, first);
        current.right = std::max(current.right, last);
        current.pixels += count;
      }
    } else if (active) {
      lines.push_back(current);
      active = false;
    }
  }
  if (active) {
    lines.push_back(current);
  }
  return lines;
}

PixelBox FindThumbPixels(const Frame& frame, const wy_rect& host, double scale) {
  const float track_x = host.x + host.w - 1.0f - 8.0f - 1.0f;
  const int x0 = PhysicalFloor(track_x, scale);
  const int x1 = PhysicalCeil(track_x + 8.0f, scale) - 1;
  const int y0 = PhysicalFloor(host.y + 2.0f, scale);
  const int y1 = PhysicalCeil(host.y + host.h - 2.0f, scale) - 1;
  return FindPixels(frame, x0, y0, x1, y1,
                    [](Rgb color) { return Near(color, kScrollbarThumb, 8); });
}

PixelBox FindTrackPixels(const Frame& frame, const wy_rect& host, double scale,
                         const PixelBox* thumb = nullptr) {
  const float track_x = host.x + host.w - 1.0f - 8.0f - 1.0f;
  const int x0 = PhysicalFloor(track_x, scale);
  const int x1 = PhysicalCeil(track_x + 8.0f, scale) - 1;
  const int y0 = PhysicalFloor(host.y + 2.0f, scale);
  const int y1 = PhysicalCeil(host.y + host.h - 2.0f, scale) - 1;
  // Chrome-like default scrollbar tracks are transparent; scan the track area
  // outside the thumb (and its antialias fringe) for any visible track fill.
  PixelBox box;
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      if (thumb != nullptr && thumb->valid() && x >= thumb->x0 - 2 && x <= thumb->x1 + 2 &&
          y >= thumb->y0 - 2 && y <= thumb->y1 + 2) {
        continue;
      }
      if (Near(frame.At(x, y), kControlFace, 8)) {
        box.add(x, y);
      }
    }
  }
  return box;
}

void TestTextAreaAndScrollbarVisualAcceptance() {
  for (double scale : {1.0, 1.5}) {
    ui::ApplicationOptions options;
    options.width = 620;
    options.height = 400;
    options.headless = true;
    options.renderer = WY_RENDERER_SOFTWARE;
    options.content_scale = static_cast<float>(scale);
    auto app = ui::Application::create(options);
    CheckOk(app, "textarea visual application");
    if (!app.ok()) {
      return;
    }
    ui::WindowOptions window_options;
    window_options.native.width = 620;
    window_options.native.height = 400;
    window_options.native.hidden = true;
    auto window = app->create_window(window_options);
    CheckOk(window, "textarea visual window");
    if (!window.ok()) {
      return;
    }
    auto root = window->root();
    ui::Container page(root);
    page.width_percent(100.0f).height_percent(100.0f);
    std::vector<std::unique_ptr<ui::Element>> owned;

    auto* area = OwnedElement<ui::TextArea>(owned, page, "Notes");
    area->absolute().left(18.0f).top(18.0f).width(260.0f);
    area->focus(true);
    CheckOk(client::Diagnostics::inject_text(window->context(), "alpha"), "area inject alpha");
    CheckOk(client::Diagnostics::inject_key(window->context(), WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0),
            "area inject enter");
    CheckOk(client::Diagnostics::inject_text(window->context(), "beta"), "area inject beta");
    auto* short_area = OwnedElement<ui::TextArea>(owned, page, "Notes");
    short_area->absolute().left(300.0f).top(18.0f).width(200.0f);
    short_area->value("short");
    Frame frame = CaptureFrame(*window, "textarea two-line");
    const std::string tag = "scale" + std::to_string(scale);
    const wy_rect area_rect =
        ExpectRect(*area, 18.0f, 18.0f, 260.0f, 104.5f, "area visual rect " + tag);
    const auto area_value = area->value();
    Check(area_value.ok() && area_value.value() == "alpha\nbeta", "area two-line value " + tag);
    const wy_rect short_rect =
        ExpectRect(*short_area, 300.0f, 18.0f, 200.0f, 104.5f, "short area rect " + tag);
    const float content_x0 = area_rect.x + 13.0f;
    const float content_y0 = area_rect.y + 13.0f;
    const float content_x1 = area_rect.x + area_rect.w - 13.0f;
    const float content_y1 = area_rect.y + area_rect.h - 13.0f;
    const std::vector<ScannedInkLine> lines = ScanDarkLines(
        frame, PhysicalFloor(content_x0 + 1.0f, scale), PhysicalFloor(content_y0 + 1.0f, scale),
        PhysicalCeil(content_x1 - 1.0f, scale) - 1, PhysicalCeil(content_y1 - 1.0f, scale) - 1);
    Check(lines.size() >= 2, "area two-line pixels present " + tag);
    if (lines.size() >= 2) {
      const double left0 = static_cast<double>(lines[0].left) / scale;
      const double left1 = static_cast<double>(lines[1].left) / scale;
      Check(left0 >= content_x0 - 1.0 && left0 <= content_x0 + 12.0 && left1 >= content_x0 - 1.0 &&
                left1 <= content_x0 + 12.0,
            "area newline lines start at left content edge " + tag);
      Check(std::fabs(left0 - left1) <= 2.5, "area newline lines share left alignment " + tag);
      Check(lines[1].top > lines[0].bottom, "area newline second line sits below first " + tag);
      Check(lines[1].top - lines[0].top >= PhysicalRound(12.0f, scale) &&
                lines[1].top - lines[0].top <= PhysicalRound(30.0f, scale),
            "area newline line spacing " + tag);
    }
    // No scrollbar thumb/track in either two-line area when content fits.
    Check(!FindThumbPixels(frame, area_rect, scale).valid(),
          "area hides scrollbar when content fits " + tag);
    Check(!FindTrackPixels(frame, area_rect, scale).valid(),
          "area hides scrollbar track when content fits " + tag);
    Check(!FindThumbPixels(frame, short_rect, scale).valid(), "short area hides scrollbar " + tag);

    // Overflow: scrolling reveals thumb + track and clips text to content box.
    const char* long_text =
        "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho "
        "sigma tau upsilon phi chi psi omega and more words to overflow the viewport "
        "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho "
        "sigma tau upsilon phi chi psi omega and more words to guarantee vertical scrolling in "
        "every font backend and at fractional scales";
    area->value(long_text);
    area->focus(true);
    CheckOk(area->component().invoke_i64(WY_ACTION_SET_CARET,
                                         static_cast<int64_t>(std::strlen(long_text))),
            "area set caret end " + tag);
    Frame overflow_frame = CaptureFrame(*window, "textarea overflow " + tag);
    const PixelBox thumb = FindThumbPixels(overflow_frame, area_rect, scale);
    const PixelBox track = FindTrackPixels(overflow_frame, area_rect, scale, &thumb);
    Check(thumb.valid() && thumb.count > 20, "area overflow scrollbar thumb visible " + tag);
    Check(!track.valid(), "area overflow scrollbar track stays transparent " + tag);
    if (thumb.valid()) {
      const double thumb_height = static_cast<double>(thumb.height()) / scale;
      const double thumb_width = static_cast<double>(thumb.width()) / scale;
      const double thumb_top = static_cast<double>(thumb.y0) / scale;
      const double thumb_left = static_cast<double>(thumb.x0) / scale;
      Check(thumb_height >= 14.0 && thumb_height <= area_rect.h - 20.0,
            "area scrollbar thumb height reflects viewport/content " + tag);
      Check(std::fabs(thumb_width - 8.0) <= 1.0,
            "area scrollbar thumb uses the unified 8px thickness " + tag);
      Check(thumb_top > area_rect.y + 10.0f,
            "area scrollbar thumb moved with scroll offset " + tag);
      Check(thumb_left > area_rect.x + area_rect.w - 16.0f,
            "area scrollbar thumb sits inside right edge " + tag);
    }
    const std::vector<ScannedInkLine> overflow_lines = ScanDarkLines(
        overflow_frame, PhysicalFloor(content_x0 + 1.0f, scale),
        PhysicalFloor(content_y0 + 1.0f, scale), PhysicalCeil(content_x1 - 1.0f, scale) - 1,
        PhysicalCeil(content_y1 - 1.0f, scale) - 1);
    Check(overflow_lines.size() >= 2, "area wrapped lines visible " + tag);
    for (const ScannedInkLine& line : overflow_lines) {
      const double line_left = static_cast<double>(line.left) / scale;
      Check(line_left >= content_x0 - 1.0 && line_left <= content_x0 + 12.0,
            "area wrapped line left-to-right start position " + tag);
    }
    // Text must not paint over the top/bottom padding bands.
    const int clip_top = PhysicalFloor(area_rect.y + 3.0f, scale);
    const int clip_bottom = PhysicalCeil(area_rect.y + area_rect.h - 3.0f, scale) - 1;
    const int pad_band = std::max(1, PhysicalRound(7.0f, scale));
    const int scan_x0 = PhysicalFloor(area_rect.x + 5.0f, scale);
    const int scan_x1 = PhysicalFloor(area_rect.x + area_rect.w - 18.0f, scale);
    const PixelBox top_padding =
        FindPixels(overflow_frame, scan_x0, clip_top, scan_x1, clip_top + pad_band - 1,
                   [](Rgb color) { return Luma(color) < 110; });
    const PixelBox bottom_padding =
        FindPixels(overflow_frame, scan_x0, clip_bottom - pad_band + 1, scan_x1, clip_bottom,
                   [](Rgb color) { return Luma(color) < 110; });
    Check(!top_padding.valid(), "area scrolled text clipped from top padding " + tag);
    Check(!bottom_padding.valid(), "area scrolled text clipped from bottom padding " + tag);

    // Long unbroken word wraps greedily across lines, not one glyph per line.
    area->value("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
    CheckOk(area->component().invoke_i64(WY_ACTION_SET_CARET, 62), "area long word caret " + tag);
    Frame long_word_frame = CaptureFrame(*window, "textarea long word " + tag);
    const std::vector<ScannedInkLine> word_lines = ScanDarkLines(
        long_word_frame, PhysicalFloor(content_x0 + 1.0f, scale),
        PhysicalFloor(content_y0 + 1.0f, scale), PhysicalCeil(content_x1 - 1.0f, scale) - 1,
        PhysicalCeil(content_y1 - 1.0f, scale) - 1);
    Check(word_lines.size() >= 2 && word_lines.size() <= 4,
          "long word wraps into bounded line count " + tag);
    if (!word_lines.empty()) {
      double widest = 0.0;
      for (const ScannedInkLine& line : word_lines) {
        widest = std::max(widest, static_cast<double>(line.right - line.left) / scale);
      }
      Check(widest >= 60.0, "long word lines fill available width " + tag);
    }

    // List, provider-backed virtual List, and native ScrollArea scrollbars.
    auto* list = OwnedElement<ui::List>(owned, page, 90.0f, 24.0f);
    list->absolute().left(18.0f).top(150.0f).width(220.0f);
    for (int index = 0; index < 20; ++index) {
      list->append_item("list row " + std::to_string(index));
    }
    auto* virtual_list = OwnedElement<ui::List>(owned, page, 90.0f, 24.0f);
    virtual_list->absolute().left(260.0f).top(150.0f).width(220.0f);
    auto model = std::make_shared<VisualListModel>();
    virtual_list->data_source(model);
    auto* scroll_area = OwnedElement<ui::ScrollArea>(owned, page, 70.0f);
    scroll_area->absolute().left(18.0f).top(260.0f).width(220.0f);
    for (int index = 0; index < 12; ++index) {
      auto* row = OwnedElement<ui::Text>(owned, *scroll_area, "area row " + std::to_string(index));
      row->height(24.0f);
    }
    auto* short_list = OwnedElement<ui::List>(owned, page, 60.0f, 24.0f);
    short_list->absolute().left(260.0f).top(260.0f).width(180.0f);
    short_list->append_item("one").append_item("two");
    Frame lists_frame = CaptureFrame(*window, "scrollable indicators " + tag);
    const wy_rect list_rect =
        ExpectRect(*list, 18.0f, 150.0f, 220.0f, 90.0f, "list visual rect " + tag);
    const wy_rect virtual_rect =
        ExpectRect(*virtual_list, 260.0f, 150.0f, 220.0f, 90.0f, "virtual list visual rect " + tag);
    const wy_rect area_rect_scroll =
        ExpectRect(*scroll_area, 18.0f, 260.0f, 220.0f, 70.0f, "scrollarea visual rect " + tag);
    const wy_rect short_list_rect =
        ExpectRect(*short_list, 260.0f, 260.0f, 180.0f, 60.0f, "short list visual rect " + tag);
    const PixelBox list_thumb = FindThumbPixels(lists_frame, list_rect, scale);
    const PixelBox virtual_thumb = FindThumbPixels(lists_frame, virtual_rect, scale);
    const PixelBox area_thumb = FindThumbPixels(lists_frame, area_rect_scroll, scale);
    Check(list_thumb.valid(), "List scrollbar thumb visible " + tag);
    Check(!FindTrackPixels(lists_frame, list_rect, scale, &list_thumb).valid(),
          "List scrollbar track stays transparent " + tag);
    Check(virtual_thumb.valid(), "virtual List scrollbar thumb visible " + tag);
    Check(!FindTrackPixels(lists_frame, virtual_rect, scale, &virtual_thumb).valid(),
          "virtual List scrollbar track stays transparent " + tag);
    Check(area_thumb.valid(), "ScrollArea scrollbar thumb visible " + tag);
    Check(!FindTrackPixels(lists_frame, area_rect_scroll, scale, &area_thumb).valid(),
          "ScrollArea scrollbar track stays transparent " + tag);
    Check(!FindThumbPixels(lists_frame, short_list_rect, scale).valid(),
          "short List hides scrollbar " + tag);
    // Dragging the List thumb scrolls the list.
    if (list_thumb.valid()) {
      const float thumb_x = static_cast<float>(list_thumb.center_x() / scale);
      const float thumb_y = static_cast<float>(list_thumb.center_y() / scale);
      const float bottom_y = list_rect.y + list_rect.h - 7.0f;
      Check(client::Diagnostics::inject_pointer(window->context(), WY_EVENT_POINTER_DOWN, thumb_x,
                                                thumb_y, 1)
                .ok(),
            "List thumb pointer down " + tag);
      Check(client::Diagnostics::inject_pointer(window->context(), WY_EVENT_POINTER_MOVE, thumb_x,
                                                bottom_y, 1)
                .ok(),
            "List thumb pointer move " + tag);
      Check(client::Diagnostics::inject_pointer(window->context(), WY_EVENT_POINTER_UP, thumb_x,
                                                bottom_y, 1)
                .ok(),
            "List thumb pointer up " + tag);
      CheckOk(window->commit(WY_COMMIT_FORCE), "List thumb drag commit " + tag);
      Check(list->offset() > 0.0, "List thumb drag updates offset " + tag);
    }
    Check(window->ui().ok(), "textarea visual ui ok " + tag);
  }
}

void TestModalCenteringVisualAcceptance() {
  for (double scale : {1.0, 1.5}) {
    ui::ApplicationOptions options;
    options.width = 520;
    options.height = 420;
    options.headless = true;
    options.renderer = WY_RENDERER_SOFTWARE;
    options.content_scale = static_cast<float>(scale);
    auto app = ui::Application::create(options);
    CheckOk(app, "modal visual application");
    if (!app.ok()) {
      return;
    }
    ui::WindowOptions window_options;
    window_options.native.width = 520;
    window_options.native.height = 420;
    window_options.native.hidden = true;
    auto window = app->create_window(window_options);
    CheckOk(window, "modal visual window");
    if (!window.ok()) {
      return;
    }
    auto root = window->root();
    ui::Container page(root);
    page.width_percent(100.0f).height_percent(100.0f);
    std::vector<std::unique_ptr<ui::Element>> owned;
    auto* nested = OwnedElement<ui::Container>(owned, page);
    nested->absolute().left(40.0f).top(50.0f).width(200.0f).height(120.0f);
    auto* modal = OwnedElement<ui::Modal>(owned, *nested, "Confirm", "Continue?");
    modal->open(true);
    const std::string tag = "scale" + std::to_string(scale);
    Frame frame = CaptureFrame(*window, "modal centered " + tag);
    const wy_rect rect = LayoutRect(*modal, "modal centered rect " + tag);
    const float expected_x = (520.0f - rect.w) * 0.5f;
    const float expected_y = (420.0f - rect.h) * 0.5f;
    Check(std::fabs(rect.x - expected_x) <= 0.1f && std::fabs(rect.y - expected_y) <= 0.1f,
          "modal default center in viewport " + tag);
    if (std::fabs(rect.x - expected_x) > 0.1f || std::fabs(rect.y - expected_y) > 0.1f) {
      std::fprintf(stderr, "modal centering visual: %s expected=(%.2f,%.2f) actual=(%.2f,%.2f)\n",
                   tag.c_str(), expected_x, expected_y, rect.x, rect.y);
    }
    const OverlayPadding pad = PaddingOf(*modal);
    const OverlayControlGeometry controls =
        ExpectOverlayControls(window->context(), *modal, rect, "modal centered controls " + tag);
    Check(controls.has_confirm && controls.has_cancel && controls.has_close,
          "modal centered built-in close/confirm/cancel controls present " + tag);
    ExpectOverlayContentGeometry(frame, rect, pad.left, pad.right, pad.top, pad.bottom, true, scale,
                                 "modal centered content " + tag, controls.footer_top);
    const PixelBox ink =
        FindPixels(frame, 0, 0, static_cast<int>(frame.width) - 1,
                   static_cast<int>(frame.height) - 1, [](Rgb color) { return Luma(color) < 100; });
    Check(ink.valid(), "modal title/message ink present " + tag);
    if (ink.valid()) {
      Check(ink.x0 >= PhysicalFloor(rect.x, scale) && ink.y0 >= PhysicalFloor(rect.y, scale) &&
                ink.x1 <= PhysicalCeil(rect.x + rect.w, scale) - 1 &&
                ink.y1 <= PhysicalCeil(rect.y + rect.h, scale) - 1,
            "modal ink inside centered rect " + tag);
    }
    Check(wy_context_resize(window->context().native_handle(), 800, 600,
                            static_cast<int32_t>(std::lround(800.0 * scale)),
                            static_cast<int32_t>(std::lround(600.0 * scale)),
                            static_cast<float>(scale)) == WY_OK,
          "modal visual resize " + tag);
    Frame resized = CaptureFrame(*window, "modal resized " + tag);
    const wy_rect resized_rect = LayoutRect(*modal, "modal resized rect " + tag);
    Check(std::fabs(resized_rect.x - (800.0f - resized_rect.w) * 0.5f) <= 0.1f &&
              std::fabs(resized_rect.y - (600.0f - resized_rect.h) * 0.5f) <= 0.1f,
          "modal recenters after viewport resize " + tag);
    const OverlayControlGeometry resized_controls = ExpectOverlayControls(
        window->context(), *modal, resized_rect, "modal resized controls " + tag);
    Check(resized_controls.has_confirm && resized_controls.has_cancel && resized_controls.has_close,
          "modal resized built-in close/confirm/cancel controls present " + tag);
    ExpectOverlayContentGeometry(resized, resized_rect, pad.left, pad.right, pad.top, pad.bottom,
                                 true, scale, "modal resized content " + tag,
                                 resized_controls.footer_top);
    auto* fixed = OwnedElement<ui::Modal>(owned, page, "Fixed", "Explicit");
    fixed->absolute().left(20.0f).top(160.0f);
    fixed->open(true);
    Frame explicit_frame = CaptureFrame(*window, "modal explicit " + tag);
    (void)explicit_frame;
    const wy_rect fixed_rect = LayoutRect(*fixed, "modal explicit rect " + tag);
    Check(std::fabs(fixed_rect.x - 20.0f) <= 0.1f && std::fabs(fixed_rect.y - 160.0f) <= 0.1f,
          "modal explicit override preserved " + tag);
    Check(window->ui().ok(), "modal visual ui ok " + tag);
  }
}

}  // namespace

int main() {
  TestButtonVisualMatrix();
  TestIconButtonVisualMatrix();
  TestFormControlVisuals();
  TestFormStateTransitions();
  TestPointerPressFeedback();
  TestChoiceGeometryAcceptance();
  TestRangeGeometryAcceptance();
  TestRangePointerDragAcceptance();
  TestDisplayGeometryAcceptance();
  TestFractionalScaleGeometryAcceptance();
  TestTextAreaAndScrollbarVisualAcceptance();
  TestModalCenteringVisualAcceptance();
  if (failures != 0) {
    std::fprintf(stderr, "%d client visual checks failed\n", failures);
    return 1;
  }
  std::printf("client visual checks passed\n");
  return 0;
}
