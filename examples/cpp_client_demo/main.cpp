// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Official C++ client capability showcase.
//
// This demo is a plain capability probe for the public API surface:
//   - the top navigation bar links to the project GitHub page and switches the
//     whole page between English and Chinese;
//   - the slim left sidebar groups component categories first and keeps the
//     full API reference categories as a secondary expandable section;
//   - component categories open live interactive demos of native base
//     components built only with wenyi::client:: values and wenyi::ui::
//     components;
//   - API-only categories and the optional category API reference mode keep
//     the complete public catalog reachable.
//
// There is no theme, no design-system layer, no custom palette, no card
// decoration, no private framework access and no local drawing. The catalog is
// generated from the public headers by tools/generate_demo_api_catalog.py and
// checked by tools/check_demo_api_coverage.py.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <spawn.h>
#include <unistd.h>
extern char** environ;
#endif

#include "api_catalog.hpp"
#include "github_icon.hpp"
#include "wenyi/client/client.hpp"
#include "wenyi/ui/ui.hpp"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

#if defined(_WIN32)
extern "C" __declspec(dllimport) std::intptr_t __stdcall ShellExecuteW(
    void* hwnd, const wchar_t* operation, const wchar_t* file, const wchar_t* parameters,
    const wchar_t* directory, int show_command);
#endif

using namespace wenyi;

struct Options {
  bool headless = false;
  bool scroll_probe = false;
  bool api_reference = false;
  bool interaction_probe = false;
  bool multi_window_probe = false;
  int frames = 0;
  double seconds = 0.0;
  std::string capture;
  std::string tree;
  std::string category;
  std::string language = "en";
  float scale = 0.0f;
  float scroll = 0.0f;
  std::string renderer = "auto";
  std::string gpu_driver;
};

Options ParseOptions(int argc, char** argv) {
  Options options;
  for (int index = 1; index < argc; ++index) {
    const std::string_view arg = argv[index] == nullptr ? "" : argv[index];
    const auto next = [&](const char* fallback) {
      if (index + 1 < argc && argv[index + 1] != nullptr) {
        return std::string(argv[++index]);
      }
      return std::string(fallback);
    };
    if (arg == "--headless") {
      options.headless = true;
    } else if (arg == "--scroll-probe") {
      options.scroll_probe = true;
    } else if (arg == "--api-reference") {
      options.api_reference = true;
    } else if (arg == "--interaction-probe") {
      options.interaction_probe = true;
    } else if (arg == "--multi-window-probe") {
      options.multi_window_probe = true;
    } else if (arg == "--frames") {
      options.frames = std::max(0, std::atoi(next("0").c_str()));
    } else if (arg == "--seconds") {
      options.seconds = std::max(0.0, std::atof(next("0").c_str()));
    } else if (arg == "--capture") {
      options.capture = next("");
    } else if (arg == "--tree") {
      options.tree = next("");
    } else if (arg == "--category") {
      options.category = next("");
    } else if (arg == "--language") {
      options.language = next("en");
    } else if (arg == "--scale") {
      options.scale = std::max(0.0f, static_cast<float>(std::atof(next("0").c_str())));
    } else if (arg == "--scroll") {
      options.scroll = std::max(0.0f, static_cast<float>(std::atof(next("0").c_str())));
    } else if (arg == "--renderer") {
      options.renderer = next("auto");
    } else if (arg == "--gpu-driver") {
      options.gpu_driver = next("");
    }
  }
  return options;
}

std::vector<std::string> SplitLines(const char* text) {
  std::vector<std::string> lines;
  if (text == nullptr) {
    return lines;
  }
  std::string current;
  for (const char* cursor = text; *cursor != '\0'; ++cursor) {
    if (*cursor == '\n') {
      if (!current.empty()) {
        lines.push_back(current);
        current.clear();
      }
    } else {
      current.push_back(*cursor);
    }
  }
  if (!current.empty()) {
    lines.push_back(current);
  }
  return lines;
}

std::string FormatNumber(double value, int precision) {
  char buffer[64] = {};
  std::snprintf(buffer, sizeof(buffer), "%.*f", precision, value);
  return std::string(buffer);
}

class DemoListModel final : public ui::ListModel {
 public:
  explicit DemoListModel(bool chinese) : chinese_(chinese) {}

  uint32_t count() const override { return 24; }

  ui::ListItem item(uint32_t index) const override {
    ui::ListItem result;
    result.text = std::string(chinese_ ? "列表项 " : "List item ") + std::to_string(index + 1);
    result.a11y_name = result.text;
    result.height = 24.0f;
    result.role = client::A11yRole::kListItem;
    return result;
  }

 private:
  bool chinese_ = false;
};

// Every inline demo owns one DemoState. State and subscriptions must never be
// shared between demos on a category page.
struct DemoState {
  explicit DemoState(bool chinese) : name(chinese ? "世界" : "World") {}

  ui::State<int> clicks{0};
  ui::State<std::string> name;
  ui::State<std::string> notes;
  ui::State<bool> checked{false};
  ui::State<double> progress{0.35};
  ui::State<int64_t> count{0};
  ui::State<bool> selected{false};
  std::string action;
};

struct DemoProbeAction {
  std::string key;
  ui::Element* control = nullptr;
  std::function<bool()> verify;
};

struct DemoTooltipBinding {
  ui::Tooltip* tooltip = nullptr;
  ui::Element* anchor = nullptr;
  bool hover_opened = false;
  std::function<void()> refresh;
};

struct ScrollViewStatusEntry {
  ui::ScrollView* scroll = nullptr;
  ui::Text* status = nullptr;
  bool horizontal = false;
};

struct ScrollAreaStatusEntry {
  ui::ScrollArea* scroll = nullptr;
  ui::Text* status = nullptr;
  bool horizontal = false;
};

// Plain native content of the second top-level window opened by the demo.
// It owns only public ui wrappers; the window scene owns the native nodes.
class SecondaryWindowContent {
 public:
  SecondaryWindowContent(ui::Window& window, std::function<void()> on_close, bool chinese)
      : root_(window.root()),
        panel_(root_, panel_style()),
        title_(panel_, TitleText(chinese), ui::TextRole::kTitle),
        body_(panel_, BodyText(chinese), ui::TextRole::kBody),
        status_(panel_, StatusText(chinese), ui::TextRole::kCaption),
        row_(panel_, row_style()),
        close_button_(row_, CloseLabel(chinese)) {
    title_.width_percent(100.0f);
    body_.width_percent(100.0f);
    status_.width_percent(100.0f);
    close_button_.a11y(client::A11yRole::kButton, CloseLabel(chinese));
    (void)close_button_.on_activate(
        [on_close = std::move(on_close)](const client::ComponentEvent&) {
          if (on_close) {
            on_close();
          }
        });
  }

  void apply_language(bool chinese) {
    title_.text(TitleText(chinese));
    body_.text(BodyText(chinese));
    status_.text(StatusText(chinese));
    close_button_.label(CloseLabel(chinese));
  }

  bool activate_close() {
    const client::Result<void> result = close_button_.activate();
    return result.ok();
  }

  static const char* WindowTitle(bool chinese) {
    return chinese ? "wenyi 第二个窗口" : "wenyi second window";
  }

 private:
  static client::Style panel_style() {
    return client::Style{}
        .display(client::Display::kColumn)
        .padding(16.0f)
        .gap(10.0f)
        .width_percent(100.0f)
        .flex_shrink(0.0f);
  }

  static client::Style row_style() {
    return client::Style{}
        .display(client::Display::kRow)
        .align_items(client::Align::kCenter)
        .gap(8.0f)
        .width_percent(100.0f)
        .flex_shrink(0.0f);
  }

  static const char* TitleText(bool chinese) {
    return chinese ? "第二个原生窗口" : "Second native window";
  }

  static const char* BodyText(bool chinese) {
    return chinese
               ? "此窗口由 Application::create_window 创建，是独立的原生顶层窗口，不是窗口内浮层。"
               : "Created with Application::create_window as a separate native top-level window, "
                 "not an in-window overlay.";
  }

  static const char* StatusText(bool chinese) {
    return chinese
               ? "Tooltip、Modal、Notification 与 Overlay "
                 "辅助层仍是同一窗口内的场景树浮层；此窗口是真实多窗口。"
               : "Tooltip, Modal, Notification and the Overlay helper remain in-window scene-tree "
                 "overlays; this is a real second window.";
  }

  static const char* CloseLabel(bool chinese) { return chinese ? "关闭窗口" : "Close window"; }

  ui::Element root_;
  ui::Column panel_;
  ui::Text title_;
  ui::Text body_;
  ui::Text status_;
  ui::Row row_;
  ui::Button close_button_;
};

class ApiBrowser {
 public:
  explicit ApiBrowser(ui::Element& root, ui::Window* window, ui::Application* application)
      : root_(&root), window_(window), app_(application) {
    BuildChrome();
    BuildSidebar();
    BuildDetail();
    ShowOverview();
  }

  ~ApiBrowser() {
    secondary_content_.reset();
    secondary_window_.reset();
    if (texture_context_ != nullptr && github_texture_ != 0) {
      wy_texture_release(texture_context_, github_texture_);
    }
    if (pattern_texture_context_ != nullptr && pattern_texture_ != 0) {
      wy_texture_release(pattern_texture_context_, pattern_texture_);
    }
  }

  void toggle_language() { ToggleLanguage(); }

  void open_secondary_window() { OpenSecondaryWindow(); }

  void close_secondary_window() { CloseSecondaryWindow(); }

  ui::Window* secondary_window() { return secondary_window_.get(); }

  bool secondary_window_open() const { return secondary_window_ != nullptr; }

  bool trigger_secondary_close_button() {
    return secondary_content_ != nullptr && secondary_content_->activate_close();
  }

  void tick(double dt) {
    for (ui::Spinner* spinner : page_spinners_) {
      spinner->tick(dt);
    }
    for (ui::ProgressBar* progress : page_progress_bars_) {
      progress->tick(dt);
    }
    for (ui::Notification* notification : page_notifications_) {
      notification->tick(dt);
    }
    for (auto& scroll : page_scroll_views_) {
      scroll->sync();
    }
    for (auto& entry : page_scroll_status_) {
      const std::string label =
          entry.horizontal ? T("Horizontal offset: ", "水平偏移：") : T("Offset: ", "偏移：");
      const std::string text = label + FormatNumber(entry.scroll->offset(), 0) +
                               T(" / max ", " / 最大 ") + FormatNumber(entry.scroll->maximum(), 0) +
                               T(" | wheel/thumb drag/buttons", " | 滚轮/拖动拇指/按钮");
      SetTextIfChanged(entry.status, text);
    }
    for (auto& entry : page_scroll_area_status_) {
      const std::string label =
          entry.horizontal ? T("Horizontal offset: ", "水平偏移：") : T("Offset: ", "偏移：");
      const std::string text = label + FormatNumber(entry.scroll->offset(), 0) +
                               T(" / max ", " / 最大 ") +
                               FormatNumber(entry.scroll->max_offset(), 0) +
                               T(" | wheel/keys/buttons", " | 滚轮/按键/按钮");
      SetTextIfChanged(entry.status, text);
    }
    if (sidebar_scroll_ != nullptr) {
      sidebar_scroll_->sync();
    }
    if (detail_scroll_ != nullptr) {
      detail_scroll_->sync();
    }
    for (DemoTooltipBinding& binding : demo_tooltip_bindings_) {
      if (binding.tooltip == nullptr || binding.anchor == nullptr) {
        continue;
      }
      const bool hovered = binding.anchor->component().get_bool(WY_PROP_HOVERED).value_or(false);
      if (hovered && !binding.tooltip->open()) {
        const int64_t delay = binding.tooltip->component().get_i64(WY_PROP_DELAY_MS).value_or(0);
        if (delay <= 0) {
          binding.tooltip->show();
          binding.hover_opened = binding.tooltip->open();
        } else {
          binding.tooltip->tick(dt);
          if (binding.tooltip->open()) {
            binding.hover_opened = true;
          }
        }
      } else if (!hovered && binding.hover_opened) {
        binding.tooltip->hide();
        binding.hover_opened = false;
      }
      if (binding.refresh) {
        binding.refresh();
      }
    }
    for (auto& refresh : page_tick_refreshers_) {
      if (refresh) {
        refresh();
      }
    }
    TickSecondaryWindow();
  }

  void scroll_page(float offset) {
    if (detail_scroll_ != nullptr) {
      detail_scroll_->scroll_to(offset);
      detail_scroll_->sync();
    }
  }

  static void SetTextIfChanged(ui::Text* text, const std::string& value) {
    if (text != nullptr && text->valid() && text->text() != value) {
      text->text(value);
    }
  }

  // Headless evidence can open a category by category name or entry id.
  void open_category(std::string_view key) {
    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      if (key == category.name) {
        current_category_.clear();
        ShowCategory(category.name);
        return;
      }
    }
    for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
      if (key == wenyi_demo::kApiEntries[index].id) {
        current_category_.clear();
        ShowCategory(wenyi_demo::kApiEntries[index].category);
        return;
      }
    }
  }

  void set_api_reference_mode(bool value) {
    if (current_category_.empty() || !CategoryHasDemo(current_category_)) {
      return;
    }
    api_reference_mode_ = value;
    ShowCategory(current_category_);
  }

  bool scroll_probe() {
    bool scrolled = false;
    if (detail_scroll_ != nullptr) {
      detail_scroll_->sync();
      detail_scroll_->scroll_to(detail_scroll_->maximum());
      detail_scroll_->sync();
      scrolled = scrolled || detail_scroll_->offset() > 0.0f;
    }
    if (sidebar_scroll_ != nullptr) {
      sidebar_scroll_->sync();
      sidebar_scroll_->scroll_to(sidebar_scroll_->maximum());
      sidebar_scroll_->sync();
      scrolled = scrolled || sidebar_scroll_->offset() > 0.0f;
    }
    return scrolled;
  }

  std::string summary() const {
    return "clicks=" + std::to_string(summary_clicks_) + " name=" + summary_name_ +
           " progress=" + std::to_string(summary_progress_);
  }

  // Exercises the real public-API controls through pointer, key, text and wheel
  // injection, drives every live demo's registered real controls, and walks
  // every category page in both page modes and languages.
  bool interaction_probe() {
    wy_context* ctx = root_ == nullptr ? nullptr : root_->ui().context().native_handle();
    if (ctx == nullptr || window_ == nullptr) {
      std::fprintf(stderr, "interaction probe failed: missing context\n");
      return false;
    }
    const auto check = [](bool condition, const char* label) {
      if (!condition) {
        std::fprintf(stderr, "interaction probe failed: %s\n", label);
      }
      return condition;
    };
    const auto open_category_for = [this](const char* entry_id) {
      const wenyi_demo::ApiEntry* entry = FindEntry(entry_id);
      if (entry == nullptr) {
        return false;
      }
      current_category_.clear();
      ShowCategory(entry->category);
      return true;
    };
    const auto commit = [this]() { return window_->commit(WY_COMMIT_FORCE).ok(); };
    const auto tick_host = [this](double dt) {
      tick(dt);
      return root_->ui().ok();
    };
    const auto sync_detail = [this]() {
      if (detail_scroll_ != nullptr) {
        detail_scroll_->sync();
      }
    };
    const auto find_by_debug = [this](ui::Element& subtree,
                                      const char* debug_name) -> wy_component {
      if (!subtree.valid()) {
        return 0;
      }
      std::vector<wy_component> stack;
      stack.push_back(subtree.handle());
      while (!stack.empty()) {
        const wy_component current = stack.back();
        stack.pop_back();
        client::Component view = client::Component::view(root_->ui().context(), current);
        const auto name = view.get_str(WY_PROP_DEBUG_NAME);
        if (name.ok() && name.value() == debug_name) {
          return current;
        }
        std::vector<wy_component> children;
        if (view.query(
                    WY_QUERY_CHILDREN, nullptr, 0,
                    [](void* user, const wy_query_item* item) -> wy_status {
                      if (item != nullptr && item->value.kind == WY_VALUE_HANDLE) {
                        static_cast<std::vector<wy_component>*>(user)->push_back(
                            static_cast<wy_component>(item->value.handle));
                      }
                      return WY_OK;
                    },
                    &children)
                .ok()) {
          for (auto it = children.rbegin(); it != children.rend(); ++it) {
            stack.push_back(*it);
          }
        }
      }
      return 0;
    };
    const auto scroll_to_show = [this, &sync_detail](ui::Element& element) -> bool {
      if (detail_scroll_ == nullptr) {
        return false;
      }
      const auto rect = element.layout();
      const auto viewport = detail_scroll_->viewport().layout();
      if (!rect.ok() || !viewport.ok()) {
        return false;
      }
      sync_detail();
      const float raw_center = rect.value().y + rect.value().h * 0.5f;
      const float visual_center = raw_center - detail_scroll_->offset();
      const float vp_top = viewport.value().y;
      const float vp_bottom = vp_top + viewport.value().h;
      if (visual_center >= vp_top + 24.0f && visual_center <= vp_bottom - 24.0f) {
        return true;
      }
      const float target = raw_center - (vp_top + viewport.value().h * 0.5f);
      detail_scroll_->scroll_to(std::clamp(target, 0.0f, detail_scroll_->maximum()));
      sync_detail();
      return true;
    };
    const auto click_page_at = [this, ctx, &commit, &scroll_to_show](ui::Element& element, float fx,
                                                                     float fy) -> bool {
      if (!commit() || !scroll_to_show(element)) {
        return false;
      }
      const auto rect = element.layout();
      if (!rect.ok()) {
        return false;
      }
      const float x = rect.value().x + rect.value().w * fx;
      const float y = rect.value().y + rect.value().h * fy - detail_scroll_->offset();
      return wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, y, 1) == WY_OK &&
             wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, y, 1) == WY_OK;
    };
    const auto click_page = [&click_page_at](ui::Element& element) -> bool {
      return click_page_at(element, 0.5f, 0.5f);
    };
    const auto click_scene = [this, ctx, &commit](wy_component handle) -> bool {
      if (handle == 0 || !commit()) {
        return false;
      }
      const auto rect = client::Component::view(root_->ui().context(), handle).layout();
      if (!rect.ok() || rect.value().w <= 0.0f || rect.value().h <= 0.0f) {
        return false;
      }
      const float x = rect.value().x + rect.value().w * 0.5f;
      const float y = rect.value().y + rect.value().h * 0.5f;
      return wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, y, 1) == WY_OK &&
             wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, y, 1) == WY_OK;
    };
    const auto drag_pointer = [ctx](float x0, float y0, float x1, float y1) {
      return wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x0, y0, 1) == WY_OK &&
             wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x1, y1, 1) == WY_OK &&
             wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x1, y1, 1) == WY_OK;
    };
    const auto key = [ctx](int32_t key_code, uint32_t modifiers = 0) {
      return wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, key_code, modifiers) == WY_OK;
    };
    const auto query_caret_top = [](ui::Element& element, int64_t offset) -> float {
      wy_value argument = wy_value_i64(offset);
      float top = 0.0f;
      (void)element.component().query(
          WY_QUERY_CARET_RECT, &argument, 1,
          [](void* user, const wy_query_item* item) -> wy_status {
            if (item != nullptr && item->value.kind == WY_VALUE_RECT) {
              *static_cast<float*>(user) = item->value.rect.y;
              return WY_QUERY_STOP;
            }
            return WY_OK;
          },
          &top);
      return top;
    };
    const auto status_has = [this](ui::Text* status, const char* en, const char* zh) {
      return status != nullptr && status->text().find(T(en, zh)) != std::string::npos;
    };
    const auto status_has_text = [](ui::Text* status, const std::string& needle) {
      return status != nullptr && status->text().find(needle) != std::string::npos;
    };
    const auto value_string = [](ui::Input& input) {
      const auto value = input.value();
      return value.ok() ? value.value() : std::string();
    };
    const auto area_string = [](ui::TextArea& area) {
      const auto value = area.value();
      return value.ok() ? value.value() : std::string();
    };

    // ------------------------------------------------------------------ Controls
    if (!check(open_category_for("wenyi::ui::Button"), "open controls category") ||
        !check(commit(), "commit controls category") ||
        !check(probe_button_ != nullptr && probe_button_state_ != nullptr &&
                   probe_buttons_.size() == 12 && probe_button_focus_ != nullptr &&
                   probe_button_disable_ != nullptr && probe_icon_glyph_ != nullptr &&
                   probe_icon_texture_ != nullptr && probe_icon_buttons_.size() == 9 &&
                   probe_input_ != nullptr && probe_text_area_ != nullptr,
               "controls probe handles")) {
      return false;
    }
    {
      bool variants[4] = {false, false, false, false};
      bool sizes[3] = {false, false, false};
      for (ui::Button* button : probe_buttons_) {
        switch (button->variant()) {
          case ui::ButtonVariant::kSolid:
            variants[0] = true;
            break;
          case ui::ButtonVariant::kSoft:
            variants[1] = true;
            break;
          case ui::ButtonVariant::kOutline:
            variants[2] = true;
            break;
          case ui::ButtonVariant::kGhost:
            variants[3] = true;
            break;
        }
        switch (button->size()) {
          case ui::ControlSize::kSmall:
            sizes[0] = true;
            break;
          case ui::ControlSize::kMedium:
            sizes[1] = true;
            break;
          case ui::ControlSize::kLarge:
            sizes[2] = true;
            break;
        }
      }
      if (!check(variants[0] && variants[1] && variants[2] && variants[3],
                 "button variants cover") ||
          !check(sizes[0] && sizes[1] && sizes[2], "button sizes cover")) {
        return false;
      }
    }
    if (!check(click_page(*probe_button_focus_), "button focus control click") ||
        !check(probe_button_->is_focused(), "button focused via control") ||
        !check(status_has_text(probe_button_status_,
                               std::string(T("focused: ", "已聚焦：")) + YesNo(true)),
               "button focus status")) {
      return false;
    }
    if (!check(click_page(*probe_button_disable_), "button disable checkbox click") ||
        !check(probe_button_->disabled(), "button disabled via control")) {
      return false;
    }
    const int button_clicks_before = probe_button_state_->clicks.get();
    if (!check(click_page(*probe_button_), "disabled button click injection") ||
        !check(probe_button_state_->clicks.get() == button_clicks_before,
               "disabled button ignores pointer activation")) {
      return false;
    }
    if (!check(click_page(*probe_button_disable_), "button re-enable checkbox click") ||
        !check(!probe_button_->disabled(), "button re-enabled via control")) {
      return false;
    }
    for (ui::Button* button : probe_buttons_) {
      const int before = probe_button_state_->clicks.get();
      if (!check(click_page(*button), "button variant/size click") ||
          !check(probe_button_state_->clicks.get() == before + 1,
                 "button variant/size activation count")) {
        return false;
      }
    }
    {
      bool variants[4] = {false, false, false, false};
      bool sizes[3] = {false, false, false};
      for (ui::IconButton* button : probe_icon_buttons_) {
        switch (button->variant()) {
          case ui::ButtonVariant::kSolid:
            variants[0] = true;
            break;
          case ui::ButtonVariant::kSoft:
            variants[1] = true;
            break;
          case ui::ButtonVariant::kOutline:
            variants[2] = true;
            break;
          case ui::ButtonVariant::kGhost:
            variants[3] = true;
            break;
        }
        switch (button->control_size()) {
          case ui::ControlSize::kSmall:
            sizes[0] = true;
            break;
          case ui::ControlSize::kMedium:
            sizes[1] = true;
            break;
          case ui::ControlSize::kLarge:
            sizes[2] = true;
            break;
        }
      }
      if (!check(variants[0] && variants[1] && variants[2] && variants[3],
                 "icon button variants cover") ||
          !check(sizes[0] && sizes[1] && sizes[2], "icon button sizes cover")) {
        return false;
      }
    }
    if (!check(probe_icon_texture_->component().get_handle(WY_PROP_ICON).value_or(0) != 0,
               "icon button texture handle bound") ||
        !check(status_has_text(probe_icon_status_,
                               std::string(T("texture: ", "纹理：")) + YesNo(true)),
               "icon button texture status")) {
      return false;
    }
    for (size_t index = 0; index < probe_icon_buttons_.size(); ++index) {
      if (!check(click_page(*probe_icon_buttons_[index]), "icon button center click") ||
          !check(status_has_text(probe_icon_status_, std::string(T("Clicks: ", "点击次数：")) +
                                                         std::to_string(index + 1)),
                 "icon button count status")) {
        return false;
      }
    }
    if (!check(click_page(*probe_icon_focus_), "icon focus control click") ||
        !check(probe_icon_glyph_->is_focused(), "icon button focused via control") ||
        !check(status_has_text(probe_icon_status_,
                               std::string(T("focused: ", "已聚焦：")) + YesNo(true)),
               "icon button focus status")) {
      return false;
    }
    if (!check(click_page(*probe_icon_disable_), "icon disable checkbox click") ||
        !check(probe_icon_glyph_->disabled() && probe_icon_texture_->disabled(),
               "icon buttons disabled via control") ||
        !check(status_has_text(probe_icon_status_,
                               std::string(T("disabled: ", "已禁用：")) + YesNo(true)),
               "icon button disabled status")) {
      return false;
    }
    if (!check(click_page(*probe_icon_glyph_), "disabled icon center click injection") ||
        !check(status_has_text(probe_icon_status_, std::string(T("Clicks: ", "点击次数：")) +
                                                       std::to_string(probe_icon_buttons_.size())),
               "disabled icon ignores pointer activation")) {
      return false;
    }
    if (!check(click_page(*probe_icon_disable_), "icon re-enable checkbox click") ||
        !check(!probe_icon_glyph_->disabled(), "icon buttons re-enabled via control") ||
        !check(status_has_text(probe_icon_status_,
                               std::string(T("disabled: ", "已禁用：")) + YesNo(false)),
               "icon button enabled status")) {
      return false;
    }
    if (!check(click_page(*probe_icon_glyph_), "icon glyph center click") ||
        !check(
            status_has_text(probe_icon_status_, std::string(T("Clicks: ", "点击次数：")) +
                                                    std::to_string(probe_icon_buttons_.size() + 1)),
            "icon glyph center click count status") ||
        !check(status_has_text(probe_icon_status_,
                               std::string(T("last: ", " | 最近：")) + T("glyph", "字形")),
               "icon glyph center click action status") ||
        !check(status_has_text(probe_icon_status_,
                               std::string(T("focused: ", "已聚焦：")) + YesNo(true)),
               "icon glyph center click focus status")) {
      return false;
    }

    if (!check(click_page(*probe_input_clear_), "input clear button click") ||
        !check(value_string(*probe_input_).empty(), "input clear result") ||
        !check(click_page(*probe_input_focus_), "input focus button click") ||
        !check(probe_input_->is_focused(), "input focused via control")) {
      return false;
    }
    if (!check(wy_context_inject_text(ctx, "Hi", 2) == WY_OK, "input inject text") ||
        !check(value_string(*probe_input_) == "Hi", "input value after text") ||
        !check(key(WY_KEY_BACKSPACE), "input inject backspace") ||
        !check(value_string(*probe_input_) == "H", "input value after backspace") ||
        !check(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2) == WY_OK,
               "input inject ime editing")) {
      return false;
    }
    const auto input_composition = probe_input_->component().get_str(WY_PROP_COMPOSITION_TEXT);
    if (!check(input_composition.ok() && input_composition.value() == "ni",
               "input ime composition") ||
        !check(probe_input_ime_status_ != nullptr &&
                   probe_input_ime_status_->text().find("ni") != std::string::npos &&
                   probe_input_ime_status_->text().find(
                       T("IME/text event: idle", "输入法/文本事件：空闲")) == std::string::npos,
               "input ime status")) {
      return false;
    }
    if (!check(click_page(*probe_input_clear_), "input clear after ime") ||
        !check(value_string(*probe_input_).empty(), "input clear after ime result") ||
        !check(click_page(*probe_input_focus_), "input focus for undo") ||
        !check(wy_context_inject_text(ctx, "Hi", 2) == WY_OK, "input text for undo")) {
      return false;
    }
    if (!check(click_page(*probe_input_undo_), "input undo button click") ||
        !check(value_string(*probe_input_).empty(), "input undo restores empty") ||
        !check(status_has_text(probe_input_status_,
                               std::string(T("undo", "撤销")) + T(": ", "：") + T("ok", "成功")),
               "input undo status") ||
        !check(click_page(*probe_input_redo_), "input redo button click") ||
        !check(value_string(*probe_input_) == "Hi", "input redo restores text") ||
        !check(status_has_text(probe_input_status_,
                               std::string(T("redo", "重做")) + T(": ", "：") + T("ok", "成功")),
               "input redo status")) {
      return false;
    }
    {
      struct ActionControl {
        ui::Button* control;
        const char* en;
        const char* zh;
      };
      const ActionControl actions[] = {{probe_input_copy_, "copy", "复制"},
                                       {probe_input_cut_, "cut", "剪切"},
                                       {probe_input_paste_, "paste", "粘贴"}};
      for (const ActionControl& action : actions) {
        if (!check(click_page(*action.control), "input edit action click") ||
            !check(status_has_text(probe_input_status_,
                                   std::string(T(action.en, action.zh)) + T(": ", "：")),
                   "input edit action status")) {
          return false;
        }
      }
    }
    if (!check(click_page(*probe_input_clear_), "input clear before flags") ||
        !check(click_page(*probe_input_read_only_), "input read-only checkbox click") ||
        !check(probe_input_->read_only(), "input read-only via control") ||
        !check(click_page(*probe_input_focus_), "input focus read-only") ||
        !check(wy_context_inject_text(ctx, "Z", 1) == WY_OK, "input read-only inject") ||
        !check(value_string(*probe_input_).empty(), "input read-only blocks text") ||
        !check(click_page(*probe_input_read_only_), "input read-only off click") ||
        !check(!probe_input_->read_only(), "input read-only cleared")) {
      return false;
    }
    if (!check(click_page(*probe_input_disabled_), "input disabled checkbox click") ||
        !check(probe_input_->disabled(), "input disabled via control") ||
        !check(status_has_text(probe_input_status_,
                               std::string(T("disabled: ", "已禁用：")) + YesNo(true)),
               "input disabled status") ||
        !check(click_page(*probe_input_disabled_), "input enabled checkbox click") ||
        !check(!probe_input_->disabled(), "input re-enabled via control")) {
      return false;
    }
    if (!check(click_page(*probe_input_focus_), "input focus for secure") ||
        !check(wy_context_inject_text(ctx, "Secret", 6) == WY_OK, "input secure text") ||
        !check(value_string(*probe_input_) == "Secret", "input secure value") ||
        !check(click_page(*probe_input_secure_), "input secure checkbox click") ||
        !check(probe_input_->secure(), "input secure via control") ||
        !check(status_has_text(probe_input_status_, T("(masked)", "（已隐藏）")),
               "input secure masks status") ||
        !check(click_page(*probe_input_secure_), "input secure off click") ||
        !check(!probe_input_->secure(), "input secure cleared")) {
      return false;
    }
    if (!check(click_page(*probe_input_max_), "input max length checkbox click") ||
        !check(probe_input_->max_length() == 8, "input max length set") ||
        !check(status_has_text(probe_input_status_, std::string(T("max: ", "最大长度：")) + "8"),
               "input max length status") ||
        !check(click_page(*probe_input_focus_), "input focus for max length") ||
        !check(wy_context_inject_text(ctx, "XYZ", 3) == WY_OK, "input max length inject") ||
        !check(value_string(*probe_input_).size() <= 8, "input max length enforces limit") ||
        !check(click_page(*probe_input_max_), "input max length off click") ||
        !check(probe_input_->max_length() == 0, "input max length cleared")) {
      return false;
    }
    {
      ui::Button* size_controls[] = {probe_input_size_small_, probe_input_size_medium_,
                                     probe_input_size_large_};
      const ui::ControlSize size_values[] = {ui::ControlSize::kSmall, ui::ControlSize::kMedium,
                                             ui::ControlSize::kLarge};
      for (size_t index = 0; index < 3; ++index) {
        if (!check(click_page(*size_controls[index]), "input size control click") ||
            !check(probe_input_->size() == size_values[index], "input size via control") ||
            !check(status_has_text(probe_input_status_, SizeText(size_values[index])),
                   "input size status")) {
          return false;
        }
      }
    }

    if (!check(click_page(*probe_area_clear_), "text area clear button click") ||
        !check(area_string(*probe_text_area_).empty(), "text area clear result") ||
        !check(click_page(*probe_area_focus_), "text area focus button click") ||
        !check(probe_text_area_->is_focused(), "text area focused via control")) {
      return false;
    }
    if (!check(wy_context_inject_text(ctx, "ab", 2) == WY_OK, "text area inject text") ||
        !check(area_string(*probe_text_area_) == "ab", "text area value after text") ||
        !check(key(WY_KEY_ENTER), "text area inject enter") ||
        !check(area_string(*probe_text_area_) == "ab\n", "text area enter inserts newline") ||
        !check(status_has_text(probe_area_status_, std::string(T("lines: ", "行数：")) + "2"),
               "text area line count status") ||
        !check(key(WY_KEY_BACKSPACE), "text area inject backspace") ||
        !check(area_string(*probe_text_area_) == "ab", "text area value after backspace") ||
        !check(click_page(*probe_area_fill_), "text area fill button click") ||
        !check(area_string(*probe_text_area_).find('\n') != std::string::npos,
               "text area fill lines") ||
        !check(commit(), "text area fill commit") ||
        !check(status_has_text(probe_area_status_, std::string(T("lines: ", "行数：")) + "14"),
               "text area filled line status")) {
      return false;
    }
    if (!check(click_page(*probe_area_focus_), "text area focus for scroll") ||
        !check(commit(), "text area focus commit")) {
      return false;
    }
    {
      const auto rect = probe_text_area_->layout();
      if (!check(rect.ok(), "text area scroll layout")) {
        return false;
      }
      const float scene_x = rect.value().x + rect.value().w * 0.5f;
      const float scene_y = rect.value().y + rect.value().h * 0.5f - detail_scroll_->offset();
      const float caret_before = query_caret_top(*probe_text_area_, 0);
      if (!check(caret_before > 0.0f, "text area caret metrics before scroll") ||
          !check(wy_context_inject_wheel(ctx, scene_x, scene_y, 0.0f, 48.0f, 0) == WY_OK,
                 "text area wheel scroll") ||
          !check(commit(), "text area wheel commit")) {
        return false;
      }
      const float caret_wheel = query_caret_top(*probe_text_area_, 0);
      if (!check(caret_wheel < caret_before, "text area wheel scrolls overflow") ||
          !check(key(WY_KEY_PAGE_DOWN), "text area page down key") ||
          !check(commit(), "text area page down commit")) {
        return false;
      }
      const float caret_page = query_caret_top(*probe_text_area_, 0);
      if (!check(caret_page < caret_wheel, "text area PageDown scrolls overflow")) {
        return false;
      }
    }
    if (!check(click_page(*probe_area_clear_), "text area clear before undo") ||
        !check(area_string(*probe_text_area_).empty(), "text area cleared") ||
        !check(click_page(*probe_area_undo_), "text area undo button click") ||
        !check(!area_string(*probe_text_area_).empty(), "text area undo restores text") ||
        !check(status_has_text(probe_area_status_,
                               std::string(T("undo", "撤销")) + T(": ", "：") + T("ok", "成功")),
               "text area undo status") ||
        !check(click_page(*probe_area_redo_), "text area redo button click") ||
        !check(area_string(*probe_text_area_).empty(), "text area redo restores empty") ||
        !check(status_has_text(probe_area_status_,
                               std::string(T("redo", "重做")) + T(": ", "：") + T("ok", "成功")),
               "text area redo status")) {
      return false;
    }
    if (!check(click_page(*probe_area_fill_), "text area fill read-only") ||
        !check(commit(), "text area fill read-only commit") ||
        !check(click_page(*probe_area_read_only_), "text area read-only click") ||
        !check(probe_text_area_->read_only(), "text area read-only via control") ||
        !check(click_page(*probe_area_focus_), "text area focus read-only")) {
      return false;
    }
    {
      const std::string before = area_string(*probe_text_area_);
      if (!check(!before.empty(), "text area read-only setup") ||
          !check(wy_context_inject_text(ctx, "Z", 1) == WY_OK, "text area read-only inject") ||
          !check(area_string(*probe_text_area_) == before, "text area read-only blocks text") ||
          !check(click_page(*probe_area_read_only_), "text area read-only off click") ||
          !check(!probe_text_area_->read_only(), "text area read-only cleared")) {
        return false;
      }
    }
    if (!check(click_page(*probe_area_disabled_), "text area disabled click") ||
        !check(probe_text_area_->disabled(), "text area disabled via control") ||
        !check(status_has_text(probe_area_status_,
                               std::string(T("disabled: ", "已禁用：")) + YesNo(true)),
               "text area disabled status") ||
        !check(click_page(*probe_area_disabled_), "text area enabled click") ||
        !check(!probe_text_area_->disabled(), "text area re-enabled")) {
      return false;
    }
    if (!check(click_page(*probe_area_secure_), "text area secure click") ||
        !check(probe_text_area_->secure(), "text area secure via control") ||
        !check(status_has(probe_area_status_, "secure: ", "隐藏："), "text area secure status") ||
        !check(click_page(*probe_area_secure_), "text area secure off click") ||
        !check(!probe_text_area_->secure(), "text area secure cleared") ||
        !check(click_page(*probe_area_max_), "text area max length click") ||
        !check(probe_text_area_->max_length() == 24, "text area max length set") ||
        !check(status_has_text(probe_area_status_, "24"), "text area max length status") ||
        !check(click_page(*probe_area_max_), "text area max off click") ||
        !check(probe_text_area_->max_length() == 0, "text area max length cleared")) {
      return false;
    }
    {
      struct ActionControl {
        ui::Button* control;
        const char* en;
        const char* zh;
      };
      const ActionControl actions[] = {{probe_area_copy_, "copy", "复制"},
                                       {probe_area_cut_, "cut", "剪切"},
                                       {probe_area_paste_, "paste", "粘贴"}};
      for (const ActionControl& action : actions) {
        if (!check(click_page(*action.control), "text area edit action click") ||
            !check(status_has_text(probe_area_status_,
                                   std::string(T(action.en, action.zh)) + T(": ", "：")),
                   "text area edit action status")) {
          return false;
        }
      }
    }
    {
      ui::Button* size_controls[] = {probe_area_size_small_, probe_area_size_medium_,
                                     probe_area_size_large_};
      const ui::ControlSize size_values[] = {ui::ControlSize::kSmall, ui::ControlSize::kMedium,
                                             ui::ControlSize::kLarge};
      for (size_t index = 0; index < 3; ++index) {
        if (!check(click_page(*size_controls[index]), "text area size control click") ||
            !check(probe_text_area_->size() == size_values[index], "text area size via control") ||
            !check(status_has_text(probe_area_status_, SizeText(size_values[index])),
                   "text area size status")) {
          return false;
        }
      }
    }
    if (!check(click_page(*probe_area_clear_), "text area final clear") ||
        !check(area_string(*probe_text_area_).empty(), "text area final clear result")) {
      return false;
    }
    if (!check(root_->ui().ok(), "controls ui state")) {
      return false;
    }

    // --------------------------------------------------------------------- Form
    if (!check(open_category_for("wenyi::ui::Checkbox"), "open form category") ||
        !check(commit(), "commit form category") ||
        !check(
            probe_checkbox_ != nullptr && probe_checkbox_indeterminate_ != nullptr &&
                probe_checkbox_disable_ != nullptr && probe_checkbox_disabled_option_ != nullptr &&
                probe_checkbox_size_small_ != nullptr && probe_checkbox_size_medium_ != nullptr &&
                probe_checkbox_size_large_ != nullptr && probe_radio_b_ != nullptr &&
                probe_radio_disabled_ != nullptr && probe_radio_size_small_ != nullptr &&
                probe_radio_size_medium_ != nullptr && probe_radio_size_large_ != nullptr &&
                probe_radios_.size() >= 7 && probe_toggle_ != nullptr &&
                probe_toggle_disabled_ != nullptr && probe_toggle_disable_control_ != nullptr &&
                probe_toggle_small_ != nullptr && probe_toggle_medium_ != nullptr &&
                probe_toggle_large_ != nullptr && probe_range_ != nullptr &&
                probe_range_decrease_ != nullptr && probe_range_increase_ != nullptr &&
                probe_range_set_mid_ != nullptr && probe_range_toggle_bounds_ != nullptr &&
                probe_range_disable_ != nullptr && probe_range_size_small_ != nullptr &&
                probe_range_size_medium_ != nullptr && probe_range_size_large_ != nullptr,
            "form probe handles")) {
      return false;
    }
    if (!check(!probe_checkbox_->checked(), "checkbox initial state") ||
        !check(click_page(*probe_checkbox_), "checkbox pointer click") ||
        !check(probe_checkbox_->checked(), "checkbox toggled state") ||
        !check(status_has_text(probe_checkbox_status_,
                               std::string(T("Checked: ", "已勾选：")) + TrueFalse(true)),
               "checkbox status") ||
        !check(click_page(*probe_checkbox_indeterminate_), "checkbox indeterminate click") ||
        !check(probe_checkbox_->indeterminate(), "checkbox indeterminate via control") ||
        !check(status_has_text(probe_checkbox_status_,
                               std::string(T("indeterminate: ", " | 不确定：")) + YesNo(true)),
               "checkbox indeterminate status") ||
        !check(click_page(*probe_checkbox_disable_), "checkbox disable click") ||
        !check(probe_checkbox_->disabled(), "checkbox disabled via control") ||
        !check(click_page(*probe_checkbox_disabled_option_), "disabled checkbox click") ||
        !check(!probe_checkbox_disabled_option_->checked(), "disabled checkbox ignores click") ||
        !check(click_page(*probe_checkbox_disable_), "checkbox enable click") ||
        !check(!probe_checkbox_->disabled(), "checkbox re-enabled")) {
      return false;
    }
    if (!check(click_page(*probe_checkbox_size_small_), "small checkbox click") ||
        !check(probe_checkbox_size_small_->checked() &&
                   probe_checkbox_size_small_->size() == ui::ControlSize::kSmall,
               "small checkbox toggle") ||
        !check(click_page(*probe_checkbox_size_medium_), "medium checkbox click") ||
        !check(!probe_checkbox_size_medium_->checked() &&
                   probe_checkbox_size_medium_->size() == ui::ControlSize::kMedium,
               "medium checkbox toggle") ||
        !check(click_page(*probe_checkbox_size_large_), "large checkbox click") ||
        !check(probe_checkbox_size_large_->checked() &&
                   probe_checkbox_size_large_->size() == ui::ControlSize::kLarge,
               "large checkbox toggle")) {
      return false;
    }
    if (!check(probe_radios_[0]->selected() && probe_radios_[4]->selected(),
               "radio initial group selection") ||
        !check(click_page(*probe_radio_b_), "radio pointer click") ||
        !check(probe_radio_b_->selected() && !probe_radios_[0]->selected(),
               "radio group selection") ||
        !check(status_has_text(probe_radio_status_, "B"), "radio selected status") ||
        !check(click_page(*probe_radio_size_large_), "radio size large click") ||
        !check(probe_radio_size_large_->selected() && !probe_radio_size_small_->selected(),
               "radio size group selection") ||
        !check(status_has_text(probe_radio_status_, SizeText(ui::ControlSize::kLarge)),
               "radio size status") ||
        !check(click_page(*probe_radio_disabled_), "disabled radio click") ||
        !check(!probe_radio_disabled_->selected(), "disabled radio ignores click") ||
        !check(click_page(*probe_radios_[2]), "radio third option click") ||
        !check(probe_radios_[2]->selected(), "radio third option selected")) {
      return false;
    }
    if (!check(click_page(*probe_toggle_), "toggle pointer click") ||
        !check(probe_toggle_->checked(), "toggle toggled state") ||
        !check(status_has_text(probe_toggle_status_,
                               std::string(T("Toggle: ", "开关：")) + TrueFalse(true)),
               "toggle status") ||
        !check(click_page(*probe_toggle_small_), "small toggle click") ||
        !check(!probe_toggle_small_->checked() &&
                   probe_toggle_small_->size() == ui::ControlSize::kSmall,
               "small toggle toggled") ||
        !check(click_page(*probe_toggle_medium_), "medium toggle click") ||
        !check(probe_toggle_medium_->checked() &&
                   probe_toggle_medium_->size() == ui::ControlSize::kMedium,
               "medium toggle toggled") ||
        !check(click_page(*probe_toggle_large_), "large toggle click") ||
        !check(!probe_toggle_large_->checked() &&
                   probe_toggle_large_->size() == ui::ControlSize::kLarge,
               "large toggle toggled") ||
        !check(click_page(*probe_toggle_disabled_), "disabled toggle click") ||
        !check(probe_toggle_disabled_->checked() && probe_toggle_disabled_->disabled(),
               "disabled toggle ignores click") ||
        !check(click_page(*probe_toggle_disable_control_), "toggle disable control click") ||
        !check(probe_toggle_->disabled(), "main toggle disabled via control")) {
      return false;
    }
    {
      const bool checked_before = probe_toggle_->checked();
      if (!check(click_page(*probe_toggle_), "disabled main toggle click") ||
          !check(probe_toggle_->checked() == checked_before,
                 "disabled main toggle ignores click") ||
          !check(click_page(*probe_toggle_disable_control_), "toggle enable control click") ||
          !check(!probe_toggle_->disabled(), "main toggle re-enabled")) {
        return false;
      }
    }
    if (!check(probe_range_->value() > 24.0 && probe_range_->value() < 26.0,
               "range initial value") ||
        !check(click_page(*probe_range_decrease_), "range decrease click") ||
        !check(probe_range_->value() < 25.0, "range decrease value") ||
        !check(click_page(*probe_range_increase_), "range increase click") ||
        !check(probe_range_->value() > 24.0, "range increase value") ||
        !check(click_page(*probe_range_set_mid_), "range midpoint click") ||
        !check(std::fabs(probe_range_->value() - 50.0) < 0.01, "range midpoint value") ||
        !check(status_has_text(probe_range_status_, "50.00"), "range value text") ||
        !check(click_page(*probe_range_toggle_bounds_), "range bounds toggle click") ||
        !check(std::fabs(probe_range_->maximum() - 1.0) < 0.001 &&
                   std::fabs(probe_range_->step() - 0.05) < 0.001,
               "range bounds switch") ||
        !check(click_page(*probe_range_toggle_bounds_), "range bounds toggle back click") ||
        !check(std::fabs(probe_range_->maximum() - 100.0) < 0.001 &&
                   std::fabs(probe_range_->step() - 5.0) < 0.001,
               "range bounds restore")) {
      return false;
    }
    probe_range_->focus();
    {
      const double before = probe_range_->value();
      if (!check(key(WY_KEY_RIGHT), "range inject key") ||
          !check(probe_range_->value() > before, "range keyboard increment")) {
        return false;
      }
    }
    if (!check(commit(), "range layout before drag")) {
      return false;
    }
    {
      const auto rect = probe_range_->layout();
      if (!check(rect.ok(), "range layout for pointer drag")) {
        return false;
      }
      const float offset = detail_scroll_->offset();
      const float x0 = rect.value().x + rect.value().w * 0.35f;
      const float x1 = rect.value().x + rect.value().w * 0.62f;
      const float y = rect.value().y + rect.value().h * 0.5f - offset;
      const double before = probe_range_->value();
      if (!check(drag_pointer(x0, y, x1, y), "range pointer drag") ||
          !check(std::fabs(probe_range_->value() - before) > 0.01,
                 "range pointer drag changes value")) {
        return false;
      }
    }
    if (!check(click_page(*probe_range_disable_), "range disable checkbox click") ||
        !check(probe_range_->disabled(), "range disabled via control")) {
      return false;
    }
    {
      const double before = probe_range_->value();
      const auto rect = probe_range_->layout();
      if (!check(rect.ok(), "disabled range layout")) {
        return false;
      }
      const float offset = detail_scroll_->offset();
      const float y = rect.value().y + rect.value().h * 0.5f - offset;
      if (!check(drag_pointer(rect.value().x + rect.value().w * 0.30f, y,
                              rect.value().x + rect.value().w * 0.70f, y),
                 "disabled range drag injection") ||
          !check(std::fabs(probe_range_->value() - before) < 0.001,
                 "disabled range ignores pointer drag")) {
        return false;
      }
    }
    if (!check(click_page(*probe_range_disable_), "range enable checkbox click") ||
        !check(!probe_range_->disabled(), "range re-enabled") ||
        !check(click_page(*probe_range_size_small_), "range small size click") ||
        !check(probe_range_->size() == ui::ControlSize::kSmall, "range small size") ||
        !check(click_page(*probe_range_size_large_), "range large size click") ||
        !check(probe_range_->size() == ui::ControlSize::kLarge, "range large size") ||
        !check(click_page(*probe_range_size_medium_), "range medium size click") ||
        !check(probe_range_->size() == ui::ControlSize::kMedium, "range medium size")) {
      return false;
    }
    if (!check(root_->ui().ok(), "form ui state")) {
      return false;
    }

    // ------------------------------------------------------------------ Display
    if (!check(open_category_for("wenyi::ui::Badge"), "open display category") ||
        !check(commit(), "commit display category") ||
        !check(probe_badge_ != nullptr && probe_badge_add_ != nullptr &&
                   probe_badge_max_ != nullptr && probe_badge_reset_ != nullptr &&
                   probe_badge_clear_ != nullptr && probe_badge_text_ != nullptr &&
                   probe_progress_ != nullptr && probe_progress_less_ != nullptr &&
                   probe_progress_more_ != nullptr && probe_progress_indeterminate_ != nullptr &&
                   probe_progress_vertical_ != nullptr && probe_spinner_ != nullptr &&
                   probe_spinner_smaller_ != nullptr && probe_spinner_larger_ != nullptr,
               "display probe handles")) {
      return false;
    }
    if (!check(click_page(*probe_badge_add_), "badge +1 click") ||
        !check(probe_badge_->count() == 1 && status_has(probe_badge_status_, "Count: ", "计数："),
               "badge count increment") ||
        !check(click_page(*probe_badge_max_), "badge max click") ||
        !check(probe_badge_->max_count() == 99, "badge max count set") ||
        !check(click_page(*probe_badge_text_), "badge text click") ||
        !check(status_has(probe_badge_status_, "text badge: ", "文本徽标："),
               "badge text status") ||
        !check(click_page(*probe_badge_reset_), "badge reset click") ||
        !check(probe_badge_->count() == 0, "badge reset count") ||
        !check(click_page(*probe_badge_add_), "badge +1 after reset click") ||
        !check(probe_badge_->count() == 1, "badge count after reset") ||
        !check(click_page(*probe_badge_clear_), "badge clear click") ||
        !check(probe_badge_->count() == 0, "badge clear count")) {
      return false;
    }
    if (!check(std::fabs(probe_progress_->progress() - 0.35) < 0.001, "progress initial value") ||
        !check(click_page(*probe_progress_less_), "progress -0.1 click") ||
        !check(probe_progress_->progress() < 0.3, "progress decrease") ||
        !check(click_page(*probe_progress_more_), "progress +0.1 click") ||
        !check(probe_progress_->progress() > 0.3, "progress increase") ||
        !check(click_page(*probe_progress_indeterminate_), "progress indeterminate click") ||
        !check(probe_progress_->indeterminate(), "progress indeterminate via control") ||
        !check(tick_host(0.1), "progress host tick") ||
        !check(click_page(*probe_progress_indeterminate_), "progress indeterminate off click") ||
        !check(!probe_progress_->indeterminate(), "progress indeterminate cleared") ||
        !check(click_page(*probe_progress_vertical_), "progress vertical click") ||
        !check(probe_progress_->vertical(), "progress vertical via control") ||
        !check(status_has_text(probe_progress_status_,
                               std::string(T("vertical: ", " | 垂直：")) + YesNo(true)),
               "progress vertical status")) {
      return false;
    }
    if (!check(click_page(*probe_spinner_larger_), "spinner larger click") ||
        !check(probe_spinner_->size() > 28.0f, "spinner larger size") ||
        !check(tick_host(0.1), "spinner host tick") ||
        !check(click_page(*probe_spinner_smaller_), "spinner smaller click") ||
        !check(probe_spinner_->size() < 32.0f, "spinner smaller size") ||
        !check(status_has(probe_spinner_status_, "Spinner size: ", "加载指示器尺寸："),
               "spinner status")) {
      return false;
    }
    if (!check(root_->ui().ok(), "display ui state")) {
      return false;
    }

    // ------------------------------------------------------------- Data & Scroll
    if (!check(open_category_for("wenyi::ui::List"), "open data category") ||
        !check(commit(), "commit data category") ||
        !check(probe_list_ != nullptr && probe_list_down_ != nullptr &&
                   probe_list_top_ != nullptr && probe_list_next_ != nullptr &&
                   probe_list_notify_ != nullptr && probe_list_refresh_ != nullptr &&
                   probe_list_plain_ != nullptr && probe_list_plain_add_ != nullptr &&
                   probe_list_plain_remove_ != nullptr && probe_list_plain_update_ != nullptr &&
                   probe_list_plain_clear_ != nullptr && probe_scroll_view_ != nullptr &&
                   probe_scroll_view_down_ != nullptr && probe_scroll_view_top_ != nullptr &&
                   probe_scroll_view_horizontal_ != nullptr &&
                   probe_scroll_view_h_right_ != nullptr && probe_scroll_view_h_left_ != nullptr &&
                   probe_scroll_view_h_status_ != nullptr && probe_scroll_area_ != nullptr &&
                   probe_scroll_area_down_ != nullptr && probe_scroll_area_top_ != nullptr &&
                   probe_scroll_area_end_ != nullptr && probe_scroll_area_horizontal_ != nullptr &&
                   probe_scroll_area_h_right_ != nullptr && probe_scroll_area_h_left_ != nullptr &&
                   probe_scroll_area_h_end_ != nullptr && probe_scroll_area_h_status_ != nullptr &&
                   probe_scroll_bar_ != nullptr && probe_scroll_bar_horizontal_ != nullptr &&
                   probe_scroll_bar_up_ != nullptr && probe_scroll_bar_down_ != nullptr &&
                   probe_scroll_bar_h_up_ != nullptr && probe_scroll_bar_h_down_ != nullptr,
               "data probe handles")) {
      return false;
    }
    tick_host(0.0);
    {
      const auto range = probe_list_->visible_range();
      const auto metrics = probe_list_->scroll_metrics();
      if (!check(range.ok() && range.value().count > 0, "list visible range query") ||
          !check(metrics.ok(), "list scroll metrics query") ||
          !check(probe_list_->materialized_count() > 0, "list materialized count") ||
          !check(status_has(probe_list_status_, "visible: ", "可见："), "list status") ||
          !check(click_page(*probe_list_next_), "list select next click") ||
          !check(probe_list_->selected_index() == 1, "list select next index")) {
        return false;
      }
    }
    {
      if (detail_scroll_ != nullptr) {
        detail_scroll_->scroll_to(0.0f);
        sync_detail();
      }
      if (!check(commit(), "list pointer select commit")) {
        return false;
      }
      const auto list_rect = probe_list_->layout();
      if (!check(list_rect.ok(), "list layout")) {
        return false;
      }
      const float list_x = list_rect.value().x + list_rect.value().w * 0.5f;
      const float list_y = list_rect.value().y + 24.0f * 2.5f - detail_scroll_->offset();
      if (!check(
              wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, list_x, list_y, 1) == WY_OK &&
                  wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, list_x, list_y, 1) == WY_OK,
              "list pointer select") ||
          !check(probe_list_->selected_index() == 2, "list selected index")) {
        return false;
      }
      if (!check(
              wy_context_inject_wheel(ctx, list_x, list_y - 24.0f * 1.5f, 0.0f, 48.0f, 0) == WY_OK,
              "list wheel scroll") ||
          !check(probe_list_->offset() > 0.0, "list scroll offset") ||
          !check(click_page(*probe_list_down_), "list scroll down click") ||
          !check(click_page(*probe_list_top_), "list back to top click") ||
          !check(std::fabs(probe_list_->offset()) < 0.01, "list back to top offset") ||
          !check(click_page(*probe_list_notify_), "list notify data click") ||
          !check(click_page(*probe_list_refresh_), "list refresh click")) {
        return false;
      }
      if (!check(click_page(*probe_list_plain_add_), "plain list append click") ||
          !check(probe_list_plain_->item_count() == 4, "plain list append count") ||
          !check(click_page(*probe_list_plain_remove_), "plain list remove click") ||
          !check(probe_list_plain_->item_count() == 3, "plain list remove count") ||
          !check(click_page(*probe_list_plain_update_), "plain list update click")) {
        return false;
      }
      const auto updated = probe_list_plain_->item_text(0);
      if (!check(updated.ok() && updated.value().find("3") != std::string::npos,
                 "plain list updated item text") ||
          !check(status_has(probe_list_plain_status_, "Plain list count: ", "普通列表数量："),
                 "plain list status") ||
          !check(click_page(*probe_list_plain_clear_), "plain list clear click") ||
          !check(probe_list_plain_->item_count() == 0, "plain list clear count")) {
        return false;
      }
    }
    if (!check(commit(), "scroll demos layout commit")) {
      return false;
    }
    probe_scroll_view_->sync();
    if (!check(probe_scroll_view_->maximum() > 0.0f, "scroll view range")) {
      return false;
    }
    scroll_to_show(probe_scroll_view_->viewport());
    if (!check(commit(), "scroll view layout commit")) {
      return false;
    }
    {
      const auto viewport = probe_scroll_view_->viewport().layout();
      if (!check(viewport.ok(), "scroll view layout")) {
        return false;
      }
      const float scene_x = viewport.value().x + 20.0f;
      const float scene_y = viewport.value().y + 20.0f - detail_scroll_->offset();
      if (!check(wy_context_inject_wheel(ctx, scene_x, scene_y, 0.0f, 48.0f, 0) == WY_OK,
                 "scroll view wheel") ||
          !check(probe_scroll_view_->offset() > 0.0f, "scroll view offset") ||
          !check(wy_context_inject_wheel(ctx, scene_x, scene_y, 0.0f, -48.0f, 0) == WY_OK,
                 "scroll view wheel back") ||
          !check(std::fabs(probe_scroll_view_->offset()) < 0.01f, "scroll view wheel reset") ||
          !check(std::fabs(detail_scroll_->offset()) < 0.01f,
                 "scroll view starts with unscrolled page")) {
        return false;
      }
    }
    if (!check(commit(), "scroll view drag commit")) {
      return false;
    }
    probe_scroll_view_->sync();
    if (!check(commit(), "scroll view thumb layout commit")) {
      return false;
    }
    {
      const auto thumb_rect = probe_scroll_view_->thumb().layout();
      const auto viewport_rect = probe_scroll_view_->viewport().layout();
      if (!check(thumb_rect.ok() && viewport_rect.ok() && thumb_rect.value().h > 0.0f &&
                     thumb_rect.value().h < viewport_rect.value().h,
                 "scroll view thumb layout")) {
        return false;
      }
      const float thumb_x = thumb_rect.value().x + thumb_rect.value().w * 0.5f;
      const float thumb_y = thumb_rect.value().y + thumb_rect.value().h * 0.5f;
      const float drag_y = thumb_y + (viewport_rect.value().h - thumb_rect.value().h) * 0.35f;
      if (!check(drag_pointer(thumb_x, thumb_y, thumb_x, drag_y), "scroll view thumb drag") ||
          !check(probe_scroll_view_->offset() > 0.0f, "scroll view thumb drag offset")) {
        return false;
      }
    }
    if (!check(click_page(*probe_scroll_view_top_), "scroll view top click") ||
        !check(std::fabs(probe_scroll_view_->offset()) < 0.01f, "scroll view top offset") ||
        !check(click_page(*probe_scroll_view_down_), "scroll view down click") ||
        !check(probe_scroll_view_->offset() > 0.0f, "scroll view down offset")) {
      return false;
    }
    probe_scroll_view_horizontal_->scroll_to(0.0f);
    probe_scroll_view_horizontal_->sync();
    if (!check(probe_scroll_view_horizontal_->maximum() > 0.0f, "horizontal scroll view range") ||
        !check(click_page(*probe_scroll_view_h_right_), "horizontal scroll view right click") ||
        !check(probe_scroll_view_horizontal_->offset() > 0.0f,
               "horizontal scroll view right offset") ||
        !check(status_has(probe_scroll_view_h_status_, "Horizontal offset: ", "水平偏移："),
               "horizontal scroll view status") ||
        !check(click_page(*probe_scroll_view_h_left_), "horizontal scroll view left click") ||
        !check(std::fabs(probe_scroll_view_horizontal_->offset()) < 0.01f,
               "horizontal scroll view left offset")) {
      return false;
    }
    {
      scroll_to_show(probe_scroll_view_horizontal_->viewport());
      if (!check(commit(), "horizontal scroll view layout commit")) {
        return false;
      }
      const auto viewport = probe_scroll_view_horizontal_->viewport().layout();
      if (!check(viewport.ok(), "horizontal scroll view layout")) {
        return false;
      }
      const float scene_x = viewport.value().x + 20.0f;
      const float scene_y = viewport.value().y + 20.0f - detail_scroll_->offset();
      if (!check(wy_context_inject_wheel(ctx, scene_x, scene_y, 48.0f, 0.0f, 0) == WY_OK,
                 "horizontal scroll view wheel x") ||
          !check(probe_scroll_view_horizontal_->offset() > 0.0f,
                 "horizontal scroll view dx offset") ||
          !check(wy_context_inject_wheel(ctx, scene_x, scene_y, 0.0f, -48.0f, 0) == WY_OK,
                 "horizontal scroll view wheel back") ||
          !check(std::fabs(probe_scroll_view_horizontal_->offset()) < 0.01f,
                 "horizontal scroll view wheel reset")) {
        return false;
      }
    }
    probe_scroll_view_horizontal_->scroll_to(0.0f);
    probe_scroll_view_horizontal_->sync();
    if (!check(commit(), "horizontal scroll view drag commit")) {
      return false;
    }
    probe_scroll_view_horizontal_->sync();
    if (!check(commit(), "horizontal scroll view thumb layout commit")) {
      return false;
    }
    {
      scroll_to_show(probe_scroll_view_horizontal_->viewport());
      if (!check(commit(), "horizontal scroll view drag scene commit")) {
        return false;
      }
      const auto thumb_rect = probe_scroll_view_horizontal_->thumb().layout();
      const auto viewport_rect = probe_scroll_view_horizontal_->viewport().layout();
      if (!check(thumb_rect.ok() && viewport_rect.ok() && thumb_rect.value().w > 0.0f &&
                     thumb_rect.value().w < viewport_rect.value().w,
                 "horizontal scroll view thumb layout")) {
        return false;
      }
      const float thumb_x = thumb_rect.value().x + thumb_rect.value().w * 0.5f;
      const float thumb_y =
          thumb_rect.value().y + thumb_rect.value().h * 0.5f - detail_scroll_->offset();
      const float drag_x = thumb_x + (viewport_rect.value().w - thumb_rect.value().w) * 0.35f;
      if (!check(drag_pointer(thumb_x, thumb_y, drag_x, thumb_y),
                 "horizontal scroll view thumb drag") ||
          !check(probe_scroll_view_horizontal_->offset() > 0.0f,
                 "horizontal scroll view thumb drag offset")) {
        return false;
      }
    }
    if (!check(click_page(*probe_scroll_area_down_), "scroll area down click") ||
        !check(probe_scroll_area_->offset() > 0.0, "scroll area down offset")) {
      return false;
    }
    {
      const auto area_rect = probe_scroll_area_->layout();
      if (!check(area_rect.ok(), "scroll area layout")) {
        return false;
      }
      const float scene_x = area_rect.value().x + area_rect.value().w * 0.5f;
      const float scene_y =
          area_rect.value().y + area_rect.value().h * 0.5f - detail_scroll_->offset();
      const double before = probe_scroll_area_->offset();
      if (!check(click_page(*probe_scroll_area_top_), "scroll area top click") ||
          !check(std::fabs(probe_scroll_area_->offset()) < 0.01, "scroll area top offset") ||
          !check(wy_context_inject_wheel(ctx, scene_x, scene_y, 0.0f, 48.0f, 0) == WY_OK,
                 "scroll area wheel") ||
          !check(probe_scroll_area_->offset() > 0.0, "scroll area wheel offset") ||
          !check(click_page(*probe_scroll_area_end_), "scroll area show last click") ||
          !check(probe_scroll_area_->offset() >= before || probe_scroll_area_->offset() > 0.0,
                 "scroll area ensure visible offset") ||
          !check(status_has(probe_scroll_area_status_, "Offset: ", "偏移："),
                 "scroll area status")) {
        return false;
      }
    }
    if (!check(!probe_scroll_area_horizontal_->vertical(), "horizontal scroll area mode") ||
        !check(probe_scroll_area_horizontal_->max_offset() > 0.0, "horizontal scroll area range")) {
      return false;
    }
    probe_scroll_area_horizontal_->scroll_to(0.0);
    if (!check(commit(), "horizontal scroll area reset commit")) {
      return false;
    }
    if (!check(click_page(*probe_scroll_area_h_right_), "horizontal scroll area right click") ||
        !check(probe_scroll_area_horizontal_->offset() > 0.0,
               "horizontal scroll area right offset") ||
        !check(status_has(probe_scroll_area_h_status_, "Horizontal offset: ", "水平偏移："),
               "horizontal scroll area status") ||
        !check(click_page(*probe_scroll_area_h_left_), "horizontal scroll area left click") ||
        !check(std::fabs(probe_scroll_area_horizontal_->offset()) < 0.01,
               "horizontal scroll area left offset") ||
        !check(click_page(*probe_scroll_area_h_end_), "horizontal scroll area show last click") ||
        !check(probe_scroll_area_horizontal_->offset() > 0.0,
               "horizontal scroll area show last offset")) {
      return false;
    }
    {
      probe_scroll_area_horizontal_->scroll_to(0.0);
      if (!check(commit(), "horizontal scroll area wheel reset commit")) {
        return false;
      }
      scroll_to_show(*probe_scroll_area_horizontal_);
      if (!check(commit(), "horizontal scroll area layout commit")) {
        return false;
      }
      const auto area_rect = probe_scroll_area_horizontal_->layout();
      if (!check(area_rect.ok(), "horizontal scroll area layout")) {
        return false;
      }
      const float scene_x = area_rect.value().x + area_rect.value().w * 0.5f;
      const float scene_y =
          area_rect.value().y + area_rect.value().h * 0.5f - detail_scroll_->offset();
      if (!check(wy_context_inject_wheel(ctx, scene_x, scene_y, 48.0f, 48.0f, 0) == WY_OK,
                 "horizontal scroll area wheel") ||
          !check(probe_scroll_area_horizontal_->offset() > 0.0,
                 "horizontal scroll area wheel offset")) {
        return false;
      }
    }
    if (!check(click_page(*probe_scroll_bar_up_), "scroll bar increment click") ||
        !check(probe_scroll_bar_->value() > 25.0, "scroll bar increment value") ||
        !check(click_page(*probe_scroll_bar_down_), "scroll bar decrement click") ||
        !check(probe_scroll_bar_->value() < 25.02, "scroll bar decrement value") ||
        !check(click_page(*probe_scroll_bar_h_up_), "horizontal scroll bar increment click") ||
        !check(probe_scroll_bar_horizontal_->value() > 40.0,
               "horizontal scroll bar increment value") ||
        !check(click_page(*probe_scroll_bar_h_down_), "horizontal scroll bar decrement click") ||
        !check(probe_scroll_bar_horizontal_->value() < 40.02,
               "horizontal scroll bar decrement value") ||
        !check(status_has(probe_scroll_bar_status_, "Vertical: ", "垂直："), "scroll bar status")) {
      return false;
    }
    if (!check(commit(), "scroll bar drag layout commit") ||
        !scroll_to_show(*probe_scroll_bar_horizontal_) ||
        !check(commit(), "scroll bar drag commit after scroll")) {
      return false;
    }
    {
      const auto rect = probe_scroll_bar_horizontal_->layout();
      if (!check(rect.ok(), "horizontal scroll bar layout")) {
        return false;
      }
      const float y = rect.value().y + rect.value().h * 0.5f - detail_scroll_->offset();
      const double before = probe_scroll_bar_horizontal_->value();
      if (!check(drag_pointer(rect.value().x + rect.value().w * 0.2f, y,
                              rect.value().x + rect.value().w * 0.8f, y),
                 "horizontal scroll bar drag") ||
          !check(probe_scroll_bar_horizontal_->value() > before + 20.0,
                 "horizontal scroll bar drag value")) {
        return false;
      }
    }
    if (!check(root_->ui().ok(), "data/scroll ui state")) {
      return false;
    }

    // ---------------------------------------------------------------- Overlays
    if (!check(open_category_for("wenyi::ui::Modal"), "open overlays category") ||
        !check(commit(), "commit overlays category") ||
        !check(probe_tooltip_ != nullptr && probe_tooltip_anchor_ != nullptr &&
                   probe_tooltip_show_ != nullptr && probe_tooltip_hide_ != nullptr &&
                   probe_tooltip_dismiss_ != nullptr && probe_tooltip_delay_ != nullptr &&
                   probe_modal_ != nullptr && probe_modal_status_ != nullptr &&
                   probe_modal_open_ != nullptr && probe_modal_escape_ != nullptr &&
                   probe_modal_backdrop_ != nullptr && probe_modal_modal_ != nullptr &&
                   probe_modal_focus_trap_ != nullptr && probe_notification_ != nullptr &&
                   probe_notification_show_ != nullptr && probe_notification_hide_ != nullptr &&
                   probe_notification_dismiss_ != nullptr &&
                   probe_notification_cycle_duration_ != nullptr &&
                   probe_notification_cycle_delay_ != nullptr &&
                   probe_notification_cycle_queue_ != nullptr,
               "overlay probe handles")) {
      return false;
    }
    if (!check(!probe_tooltip_->open(), "tooltip initial closed") ||
        !check(click_page(*probe_tooltip_show_), "tooltip show click") ||
        !check(probe_tooltip_->open(), "tooltip show state") ||
        !check(status_has_text(probe_tooltip_status_,
                               std::string(T("Tooltip open: ", "提示打开：")) + YesNo(true)),
               "tooltip show status") ||
        !check(click_page(*probe_tooltip_hide_), "tooltip hide click") ||
        !check(!probe_tooltip_->open(), "tooltip hide state") ||
        !check(click_page(*probe_tooltip_show_), "tooltip show click for dismiss") ||
        !check(click_page(*probe_tooltip_dismiss_), "tooltip dismiss click") ||
        !check(!probe_tooltip_->open(), "tooltip dismiss state") ||
        !check(click_page(*probe_tooltip_delay_), "tooltip delay click") ||
        !check(status_has_text(probe_tooltip_status_, "800"), "tooltip delay 800 status") ||
        !check(click_page(*probe_tooltip_delay_), "tooltip delay second click") ||
        !check(click_page(*probe_tooltip_delay_), "tooltip delay cycle click") ||
        !check(status_has_text(probe_tooltip_status_, "300"), "tooltip delay 300 status") ||
        !check(click_page(*probe_tooltip_anchor_), "tooltip anchor click") ||
        !check(probe_tooltip_->open(), "tooltip anchor click opens") ||
        !check(click_page(*probe_tooltip_hide_), "tooltip hide before hover")) {
      return false;
    }
    if (!check(scroll_to_show(*probe_tooltip_anchor_), "tooltip anchor visible") ||
        !check(commit(), "tooltip hover layout commit")) {
      return false;
    }
    {
      const auto anchor_rect = probe_tooltip_anchor_->layout();
      if (!check(anchor_rect.ok(), "tooltip anchor layout")) {
        return false;
      }
      const float ax = anchor_rect.value().x + anchor_rect.value().w * 0.5f;
      const float ay =
          anchor_rect.value().y + anchor_rect.value().h * 0.5f - detail_scroll_->offset();
      if (!check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, ax, ay, 0) == WY_OK,
                 "tooltip hover move") ||
          !check(tick_host(0.1) && !probe_tooltip_->open(), "tooltip hover delay pending") ||
          !check(tick_host(0.3) && probe_tooltip_->open(), "tooltip hover delay opens") ||
          !check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, 4.0f, 4.0f, 0) == WY_OK,
                 "tooltip hover leave move") ||
          !check(tick_host(0.05) && !probe_tooltip_->open(), "tooltip hover leave hides")) {
        return false;
      }
    }
    {
      const wy_component modal_confirm = find_by_debug(*probe_modal_, "modal.confirm");
      const wy_component modal_cancel = find_by_debug(*probe_modal_, "modal.cancel");
      const wy_component modal_close = find_by_debug(*probe_modal_, "modal.close");
      if (!check(modal_confirm != 0 && modal_cancel != 0 && modal_close != 0,
                 "modal built-in close/confirm/cancel buttons exist")) {
        return false;
      }
      if (!check(click_page(*probe_modal_open_), "modal open click") ||
          !check(probe_modal_->open(), "modal open state") ||
          !check(status_has_text(probe_modal_status_,
                                 std::string(T("Modal: ", "对话框：")) + T("opened", "已打开")),
                 "modal open status") ||
          !check(commit(), "modal open commit")) {
        return false;
      }
      if (!check(click_scene(modal_confirm), "modal built-in confirm click") ||
          !check(!probe_modal_->open(), "modal built-in confirm closes") ||
          !check(status_has_text(probe_modal_status_,
                                 std::string(T("Modal: ", "对话框：")) + T("confirmed", "已确认")),
                 "modal built-in confirm status") ||
          !check(probe_modal_open_->is_focused(), "modal confirm returns focus")) {
        return false;
      }
      if (!check(click_page(*probe_modal_open_), "modal reopen click") ||
          !check(click_scene(modal_cancel), "modal built-in cancel click") ||
          !check(!probe_modal_->open(), "modal built-in cancel closes") ||
          !check(status_has_text(probe_modal_status_,
                                 std::string(T("Modal: ", "对话框：")) + T("canceled", "已取消")),
                 "modal built-in cancel status") ||
          !check(click_page(*probe_modal_open_), "modal reopen for close") ||
          !check(click_scene(modal_close), "modal built-in close click") ||
          !check(!probe_modal_->open(), "modal built-in close state") ||
          !check(status_has_text(probe_modal_status_,
                                 std::string(T("Modal: ", "对话框：")) + T("dismissed", "已关闭")),
                 "modal built-in close event status") ||
          !check(click_page(*probe_modal_open_), "modal reopen for escape") ||
          !check(key(WY_KEY_ESCAPE), "modal inject escape") ||
          !check(!probe_modal_->open(), "modal escape close") ||
          !check(status_has_text(probe_modal_status_,
                                 std::string(T("Modal: ", "对话框：")) + T("canceled", "已取消")),
                 "modal escape cancel status") ||
          !check(click_page(*probe_modal_open_), "modal reopen for backdrop") ||
          !check(commit(), "modal backdrop commit") ||
          !check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 4.0f, 4.0f, 1) == WY_OK &&
                     wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 4.0f, 4.0f, 1) == WY_OK,
                 "modal backdrop click") ||
          !check(!probe_modal_->open(), "modal backdrop closes modal")) {
        return false;
      }
      const auto modal_property = [this](uint32_t property) {
        return probe_modal_->component().get_bool(property).value_or(false);
      };
      if (!check(modal_property(WY_PROP_FOCUS_TRAP), "modal focus trap initially enabled") ||
          !check(status_has_text(probe_modal_status_,
                                 std::string(T("focus trap: ", "焦点陷阱：")) + YesNo(true)),
                 "modal focus trap initial status") ||
          !check(click_page(*probe_modal_focus_trap_), "modal focus trap toggle click") ||
          !check(!modal_property(WY_PROP_FOCUS_TRAP), "modal focus trap toggled off") ||
          !check(status_has_text(probe_modal_status_,
                                 std::string(T("focus trap: ", "焦点陷阱：")) + YesNo(false)),
                 "modal focus trap off status") ||
          !check(click_page(*probe_modal_focus_trap_), "modal focus trap toggle back click") ||
          !check(modal_property(WY_PROP_FOCUS_TRAP), "modal focus trap restored") ||
          !check(status_has_text(probe_modal_status_,
                                 std::string(T("focus trap: ", "焦点陷阱：")) + YesNo(true)),
                 "modal focus trap restored status") ||
          !check(click_page(*probe_modal_escape_), "modal escape toggle click") ||
          !check(!modal_property(WY_PROP_CLOSE_ON_ESCAPE), "modal escape option toggled off") ||
          !check(click_page(*probe_modal_escape_), "modal escape toggle back click") ||
          !check(modal_property(WY_PROP_CLOSE_ON_ESCAPE), "modal escape option restored") ||
          !check(click_page(*probe_modal_backdrop_), "modal backdrop toggle click") ||
          !check(!modal_property(WY_PROP_CLOSE_ON_BACKDROP), "modal backdrop option toggled off") ||
          !check(click_page(*probe_modal_backdrop_), "modal backdrop toggle back click") ||
          !check(modal_property(WY_PROP_CLOSE_ON_BACKDROP), "modal backdrop option restored") ||
          !check(click_page(*probe_modal_modal_), "modal flag toggle click") ||
          !check(!modal_property(WY_PROP_MODAL), "modal flag toggled off") ||
          !check(click_page(*probe_modal_modal_), "modal flag toggle back click") ||
          !check(modal_property(WY_PROP_MODAL), "modal flag restored")) {
        return false;
      }
      const wy_component notice_dismiss =
          find_by_debug(*probe_notification_, "notification.dismiss");
      if (!check(notice_dismiss != 0, "notification built-in dismiss exists")) {
        return false;
      }
      if (!check(probe_notification_->component().get_i64(WY_PROP_DELAY_MS).value_or(-1) == 0,
                 "notification initial delay") ||
          !check(click_page(*probe_notification_cycle_duration_), "notification duration click") ||
          !check(probe_notification_->component().get_i64(WY_PROP_DURATION_MS).value_or(0) == 1500,
                 "notification duration property") ||
          !check(status_has_text(probe_notification_status_, "1500"),
                 "notification duration status") ||
          !check(click_page(*probe_notification_cycle_delay_), "notification delay click") ||
          !check(probe_notification_->component().get_i64(WY_PROP_DELAY_MS).value_or(0) == 300,
                 "notification delay property") ||
          !check(status_has_text(probe_notification_status_,
                                 std::string(T("delay: ", "延迟：")) + "300"),
                 "notification delay value status") ||
          !check(status_has_text(probe_notification_status_, T("delay changed", "延迟已改变")),
                 "notification delay control status") ||
          !check(click_page(*probe_notification_cycle_queue_), "notification queue click") ||
          !check(probe_notification_->component().get_i64(WY_PROP_QUEUE_MAX).value_or(0) == 1,
                 "notification queue max property") ||
          !check(status_has_text(probe_notification_status_, "/1"),
                 "notification queue max status") ||
          !check(click_page(*probe_notification_show_), "notification show click") ||
          !check(probe_notification_->open() && probe_notification_->queue_count() == 1 &&
                     probe_notification_->remaining_ms() > 0,
                 "notification show state") ||
          !check(click_page(*probe_notification_cycle_duration_),
                 "notification duration 8000 click") ||
          !check(probe_notification_->component().get_i64(WY_PROP_DURATION_MS).value_or(0) == 8000,
                 "notification duration 8000 property") ||
          !check(click_page(*probe_notification_show_), "notification show after duration") ||
          !check(commit(), "notification layout commit") ||
          !check(click_scene(notice_dismiss), "notification built-in dismiss click") ||
          !check(!probe_notification_->open(), "notification built-in dismiss state") ||
          !check(status_has_text(
                     probe_notification_status_,
                     std::string(T("Notification: ", "通知：")) + T("dismissed", "已关闭")),
                 "notification built-in dismiss status") ||
          !check(click_page(*probe_notification_show_), "notification show for hide") ||
          !check(click_page(*probe_notification_hide_), "notification hide click") ||
          !check(!probe_notification_->open(), "notification hide state") ||
          !check(click_page(*probe_notification_show_), "notification show for tick") ||
          !check(commit(), "notification tick commit")) {
        return false;
      }
      const int64_t remaining_before = probe_notification_->remaining_ms();
      if (!check(tick_host(1.0), "notification host tick") ||
          !check(
              probe_notification_->open() && probe_notification_->remaining_ms() < remaining_before,
              "notification remaining decreases") ||
          !check(tick_host(12.0), "notification expiry tick") ||
          !check(!probe_notification_->open() &&
                     status_has_text(
                         probe_notification_status_,
                         std::string(T("Notification: ", "通知：")) + T("dismissed", "已关闭")),
                 "notification tick expiry status")) {
        return false;
      }
    }
    if (!check(root_->ui().ok(), "overlays ui state")) {
      return false;
    }

    // ------------------------------------------------------------ Layout extras
    if (!check(open_category_for("wenyi::ui::FocusScope"), "open layout category") ||
        !check(commit(), "commit layout category") ||
        !check(probe_focus_scope_ != nullptr && probe_focus_first_ != nullptr &&
                   probe_focus_last_ != nullptr && probe_focus_item_first_ != nullptr &&
                   probe_focus_item_second_ != nullptr && probe_focus_trap_ != nullptr &&
                   probe_focus_activate_ != nullptr && probe_focus_deactivate_ != nullptr &&
                   probe_focus_reset_ != nullptr && probe_overlay_ != nullptr &&
                   probe_overlay_stage_ != nullptr && probe_overlay_toggle_ != nullptr &&
                   probe_overlay_close_ != nullptr && probe_overlay_button_ != nullptr,
               "layout probe handles")) {
      return false;
    }
    if (!check(click_page(*probe_focus_item_first_), "focus scope first item click") ||
        !check(probe_focus_scope_->focus_index() == 0 && probe_focus_item_first_->is_focused(),
               "focus scope first item focus") ||
        !check(key('n'), "focus scope next key") ||
        !check(probe_focus_scope_->focus_index() == 1 && probe_focus_item_second_->is_focused(),
               "focus scope next key index") ||
        !check(status_has(probe_focus_status_, "Focus index: ", "焦点索引："),
               "focus scope status") ||
        !check(key('p'), "focus scope previous key") ||
        !check(probe_focus_scope_->focus_index() == 0 && probe_focus_item_first_->is_focused(),
               "focus scope previous key index") ||
        !check(click_page(*probe_focus_last_), "focus scope focus_last click") ||
        !check(probe_focus_scope_->focus_index() == 1, "focus scope last index") ||
        !check(click_page(*probe_focus_first_), "focus scope focus_first click") ||
        !check(probe_focus_scope_->focus_index() == 0, "focus scope first index") ||
        !check(click_page(*probe_focus_activate_), "focus scope activate click") ||
        !check(probe_focus_scope_->active() && probe_focus_scope_->trap_focus(),
               "focus scope active and trapped") ||
        !check(click_page(*probe_focus_deactivate_), "focus scope deactivate click") ||
        !check(!probe_focus_scope_->active() && !probe_focus_scope_->trap_focus(),
               "focus scope deactivated") ||
        !check(click_page(*probe_focus_trap_), "focus scope trap click") ||
        !check(probe_focus_scope_->trap_focus(), "focus scope trap enabled") ||
        !check(click_page(*probe_focus_trap_), "focus scope trap off click") ||
        !check(!probe_focus_scope_->trap_focus(), "focus scope trap disabled") ||
        !check(click_page(*probe_focus_reset_), "focus scope reset click") ||
        !check(probe_focus_scope_->focusable_count() == 2, "focus scope reset focusables")) {
      return false;
    }
    if (!check(commit(), "overlay layout commit") ||
        !check(probe_overlay_->is_visible(), "overlay starts visible")) {
      return false;
    }
    {
      const auto stage_rect = probe_overlay_stage_->layout();
      const auto overlay_rect = probe_overlay_->layout();
      if (!check(stage_rect.ok() && overlay_rect.ok(), "overlay layout rects")) {
        return false;
      }
      const float stage_cx = stage_rect.value().x + stage_rect.value().w * 0.5f;
      const float stage_cy = stage_rect.value().y + stage_rect.value().h * 0.5f;
      const float overlay_cx = overlay_rect.value().x + overlay_rect.value().w * 0.5f;
      const float overlay_cy = overlay_rect.value().y + overlay_rect.value().h * 0.5f;
      if (!check(
              std::fabs(stage_cx - overlay_cx) <= 0.5f && std::fabs(stage_cy - overlay_cy) <= 0.5f,
              "overlay is centered in its stage") ||
          !check(std::fabs(overlay_rect.value().w - stage_rect.value().w) <= 0.5f &&
                     std::fabs(overlay_rect.value().h - stage_rect.value().h) <= 0.5f,
                 "overlay fills its stage layer")) {
        return false;
      }
    }
    if (!check(click_page(*probe_overlay_button_), "overlay button click") ||
        !check(click_page(*probe_overlay_close_), "overlay close click") ||
        !check(!probe_overlay_->is_visible(), "overlay hidden by internal close") ||
        !check(status_has_text(probe_overlay_status_,
                               std::string(T("Overlay visible: ", "覆盖层可见：")) + YesNo(false)),
               "overlay close status") ||
        !check(click_page(*probe_overlay_toggle_), "overlay show checkbox click") ||
        !check(probe_overlay_->is_visible(), "overlay shown by checkbox") ||
        !check(status_has_text(probe_overlay_status_,
                               std::string(T("Overlay visible: ", "覆盖层可见：")) + YesNo(true)),
               "overlay show status")) {
      return false;
    }
    if (!check(root_->ui().ok(), "layout ui state")) {
      return false;
    }

    // -------------------------------------------------------------- Reactive
    if (!check(open_category_for("wenyi::ui::bind_value"), "open reactive category") ||
        !check(commit(), "commit reactive category") ||
        !check(probe_bind_value_input_ != nullptr && probe_bind_value_area_ != nullptr &&
                   probe_bind_value_set_ != nullptr && probe_bind_value_status_ != nullptr,
               "reactive probe handles")) {
      return false;
    }
    if (!check(click_page(*probe_bind_value_set_), "bind_value set from code click") ||
        !check(probe_bind_value_input_->value().ok() &&
                   probe_bind_value_input_->value().value() == "wenyi",
               "bind_value updates Input from state") ||
        !check(probe_bind_value_area_->value().ok() &&
                   probe_bind_value_area_->value().value() == T("bound notes", "绑定备注"),
               "bind_value updates TextArea from state") ||
        !check(status_has(probe_bind_value_status_, "Input state: ", "输入框状态："),
               "bind_value status") ||
        !check(click_page(*probe_bind_value_area_), "bind_value TextArea click") ||
        !check(wy_context_inject_text(ctx, "X", 1) == WY_OK, "bind_value TextArea inject text") ||
        !check(
            area_string(*probe_bind_value_area_) == std::string(T("bound notes", "绑定备注")) + "X",
            "bind_value TextArea user edit") ||
        !check(status_has_text(probe_bind_value_status_,
                               std::string(T("TextArea state: ", " | 文本域状态：")) +
                                   T("bound notes", "绑定备注") + "X"),
               "bind_value TextArea state updates") ||
        !check(click_page(*probe_bind_value_set_), "bind_value set from code again") ||
        !check(area_string(*probe_bind_value_area_) == T("bound notes", "绑定备注"),
               "bind_value resets TextArea from state")) {
      return false;
    }
    if (!check(root_->ui().ok(), "reactive ui state")) {
      return false;
    }

    // ----------------------------------------------------------------- Canvas
    if (!check(open_category_for("wenyi::client::Canvas"), "open client runtime category") ||
        !check(commit(), "commit client runtime category") ||
        !check(probe_canvas_handle_ != 0 && probe_canvas_redraw_ != nullptr &&
                   probe_canvas_status_ != nullptr,
               "canvas probe handles")) {
      return false;
    }
    {
      client::Component canvas_component =
          client::Component::view(root_->ui().context(), probe_canvas_handle_);
      const auto canvas_rect = canvas_component.layout();
      if (!check(canvas_component.valid(), "canvas component valid") ||
          !check(canvas_rect.ok() && std::fabs(canvas_rect.value().w - 360.0f) <= 0.5f &&
                     std::fabs(canvas_rect.value().h - 180.0f) <= 0.5f,
                 "canvas component layout size") ||
          !check(status_has_text(probe_canvas_status_, "1") &&
                     status_has(probe_canvas_status_, "Canvas drawn: ", "画布已绘制："),
                 "canvas initial draw status") ||
          !check(click_page(*probe_canvas_redraw_), "canvas redraw click") ||
          !check(status_has_text(probe_canvas_status_, "2") &&
                     status_has(probe_canvas_status_, "Canvas drawn: ", "画布已绘制："),
                 "canvas redraw status") ||
          !check(client::Component::view(root_->ui().context(), probe_canvas_handle_).valid(),
                 "canvas component remains valid after redraw")) {
        return false;
      }
    }
    if (!check(root_->ui().ok(), "canvas ui state")) {
      return false;
    }

    // ---------------------------------------------------------- App / Window
    if (!check(open_category_for("wenyi::ui::Window"), "open app/window category") ||
        !check(commit(), "commit app/window category") ||
        !check(probe_window_open_button_ != nullptr && probe_window_close_button_ != nullptr &&
                   probe_window_status_ != nullptr,
               "window probe handles")) {
      return false;
    }
    {
      const std::string window_status_before = probe_window_status_->text();
      if (!check(click_page(*probe_window_open_button_), "window open button click")) {
        return false;
      }
      root_->ui().pump_posted();
      if (!check(probe_window_status_->text() != window_status_before, "window status update") ||
          !check(!secondary_window_open(), "headless window keeps shared context root") ||
          !check(click_page(*probe_window_close_button_), "window close button click")) {
        return false;
      }
      root_->ui().pump_posted();
      if (!check(status_has(probe_window_status_, "Multi-window: ", "多窗口："),
                 "window close status") ||
          !check(root_->ui().ok(), "window probe ui state")) {
        return false;
      }
    }

    // Walk every category page in both modes, drive every registered live-demo
    // control in live mode, and verify the whole catalog still commits.
    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      const std::string name = category.name;
      if (name == "Overview") {
        continue;
      }
      for (int mode = 0; mode < 2; ++mode) {
        current_category_ = name;
        api_reference_mode_ = mode == 1 || !CategoryHasDemo(name);
        ShowCategory(name);
        if (!check(commit(), "category page commit") ||
            !check(root_->ui().ok(), "category page ui state")) {
          return false;
        }
        tick_host(0.0);
        if (mode != 0 || !CategoryHasDemo(name)) {
          continue;
        }
        for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
          const wenyi_demo::ApiEntry& entry = wenyi_demo::kApiEntries[index];
          if (name != entry.category || !entry.demo) {
            continue;
          }
          bool found = false;
          const std::string prefix = std::string(entry.id) + ".";
          for (DemoProbeAction& action : probe_actions_) {
            if (action.key != entry.id && action.key.rfind(prefix, 0) != 0) {
              continue;
            }
            found = true;
            if (!check(click_page(*action.control), "generic probe control click")) {
              std::fprintf(stderr, "  entry=%s key=%s\n", entry.id, action.key.c_str());
              return false;
            }
            root_->ui().pump_posted();
            if (!check(action.verify(), "generic probe control verification")) {
              std::fprintf(stderr, "  entry=%s key=%s\n", entry.id, action.key.c_str());
              return false;
            }
            if (probe_modal_ != nullptr && probe_modal_->open()) {
              probe_modal_->open(false);
              if (!check(commit(), "generic probe modal cleanup")) {
                return false;
              }
            }
            if (probe_tooltip_ != nullptr && probe_tooltip_->open()) {
              probe_tooltip_->hide();
            }
            if (probe_notification_ != nullptr && probe_notification_->open()) {
              probe_notification_->hide();
            }
          }
          if (!check(found, "live demo registers a real control probe")) {
            std::fprintf(stderr, "  entry=%s category=%s\n", entry.id, entry.category);
            return false;
          }
        }
        if (!check(root_->ui().ok(), "generic probe ui state")) {
          return false;
        }
      }
    }
    ToggleLanguage();
    if (!check(root_->ui().ok(), "language toggle ui state") ||
        !check(commit(), "language toggle")) {
      return false;
    }
    ToggleLanguage();
    if (!check(root_->ui().ok(), "language restore ui state") ||
        !check(commit(), "language restore")) {
      return false;
    }
    ShowOverview();
    if (!check(commit(), "overview commit") || !check(root_->ui().ok(), "overview ui state")) {
      return false;
    }
    return true;
  }

 private:
  const char* T(const char* en, const char* zh) const { return chinese_ ? zh : en; }

  const char* EntrySummary(const wenyi_demo::ApiEntry& entry) const {
    return chinese_ ? entry.summary_zh : entry.summary_en;
  }

  const char* CategorySummary(const wenyi_demo::ApiCategory& category) const {
    return chinese_ ? category.summary_zh : category.summary_en;
  }

  std::string CategoryTitle(const wenyi_demo::ApiCategory& category) const {
    return chinese_ ? category.title_zh : category.title_en;
  }

  std::string CategoryLabel(const wenyi_demo::ApiCategory& category) const {
    const std::string_view name(category.name);
    if (!chinese_) {
      return std::string(name);
    }
    if (name == "Overview") {
      return "概览";
    }
    if (name.rfind("C ABI · ", 0) == 0) {
      return std::string("C ABI · ") + category.title_zh;
    }
    if (name.rfind("C++ Client · ", 0) == 0) {
      return std::string("C++ 客户端 · ") + category.title_zh;
    }
    if (name.rfind("C++ UI · ", 0) == 0) {
      return std::string("C++ UI · ") + category.title_zh;
    }
    return std::string(category.title_zh);
  }

  static bool IsShowcaseCategory(std::string_view name) {
    return (name.rfind("C++ UI · ", 0) == 0 && name != "C++ UI · Options") ||
           name == "C++ Client · Runtime";
  }

  std::string YesNo(bool value) const { return value ? T("yes", "是") : T("no", "否"); }

  std::string TrueFalse(bool value) const { return value ? T("true", "是") : T("false", "否"); }

  std::string SizeText(ui::ControlSize size) const {
    switch (size) {
      case ui::ControlSize::kSmall:
        return T("small", "小");
      case ui::ControlSize::kLarge:
        return T("large", "大");
      case ui::ControlSize::kMedium:
      default:
        return T("medium", "中");
    }
  }

  std::string VariantText(ui::ButtonVariant variant) const {
    switch (variant) {
      case ui::ButtonVariant::kSolid:
        return T("solid", "实心");
      case ui::ButtonVariant::kSoft:
        return T("soft", "柔和");
      case ui::ButtonVariant::kOutline:
        return T("outline", "描边");
      case ui::ButtonVariant::kGhost:
      default:
        return T("ghost", "幽灵");
    }
  }

  std::string ActionResultText(const client::Result<wy_value>& result) const {
    if (result.ok()) {
      return T("ok", "成功");
    }
    if (result.status().is(WY_ERR_UNSUPPORTED)) {
      return T("unavailable in this environment", "当前环境不可用");
    }
    if (result.status().is(WY_ERR_READ_ONLY)) {
      return T("read-only", "只读");
    }
    if (result.status().is(WY_ERR_SECURE)) {
      return T("secure text", "受保护文本");
    }
    if (result.status().is(WY_ERR_NOT_FOUND)) {
      return T("nothing to do", "无可操作");
    }
    return T("failed", "失败");
  }

  std::string DemoUsageNote(std::string_view key) const {
    if (key == "wy_app_supports") {
      return T("Button probes the application runtime feature bit.", "按钮查询应用运行时特性位。");
    }
    if (key == "wy_diagnostics_schema_version") {
      return T("Button reads the diagnostics schema version.", "按钮读取诊断架构版本。");
    }
    if (key == "wenyi::client::Canvas") {
      return T(
          "Public Canvas custom drawing: shapes, paths, text, transform, clip, texture and redraw.",
          "公共 Canvas 自定义绘制：形状、路径、文本、变换、裁剪、纹理与重绘。");
    }
    if (key == "wenyi::ui::Component") {
      return T("Generic component host with an interactive nested button.",
               "通用组件宿主，内含可交互的嵌套按钮。");
    }
    if (key == "wenyi::ui::Container") {
      return T("Container groups nested row and column controls.",
               "Container 组合嵌套的行列控件。");
    }
    if (key == "wenyi::ui::Row") {
      return T("Row lays out children horizontally with a clickable action.",
               "Row 水平排列子项并提供可点击操作。");
    }
    if (key == "wenyi::ui::Column") {
      return T("Column stacks children vertically with a nested row.",
               "Column 垂直堆叠子项并包含嵌套行。");
    }
    if (key == "wenyi::ui::Slot") {
      return T("Named slots hold header and body content.", "具名插槽保存 header 与 body 内容。");
    }
    if (key == "wenyi::ui::Divider") {
      return T("Horizontal and vertical native separators with live thickness controls.",
               "原生水平与垂直分隔线，可实时调整粗细。");
    }
    if (key == "wenyi::ui::Spacer") {
      return T("Fixed empty space between row items with live size controls.",
               "行项目之间的固定空白，可实时调整尺寸。");
    }
    if (key == "wenyi::ui::FocusScope") {
      return T(
          "Move focus with first/last buttons or N/P keys; activate, deactivate, trap and reset "
          "registrations.",
          "使用首/末按钮或 N/P 键移动焦点；支持激活、停用、捕获与重置注册。");
    }
    if (key == "wenyi::ui::Overlay") {
      return T(
          "Centered scene-tree overlay layer with its own action and internal close button; toggle "
          "it from the base layer.",
          "在舞台内居中的场景树覆盖层，含独立操作与内部关闭按钮；可从基础层开关。");
    }
    if (key == "wenyi::ui::Text") {
      return T("Live text content, roles, size and alignment controls.",
               "实时文本内容、文本角色、字号与对齐控制。");
    }
    if (key == "wenyi::ui::Button") {
      return T(
          "All solid/soft/outline/ghost variants and small/medium/large sizes with click counts, "
          "focus and disable controls.",
          "完整实心/柔和/描边/幽灵变体与小/中/大尺寸，带点击计数、聚焦与禁用控制。");
    }
    if (key == "wenyi::ui::IconButton") {
      return T(
          "Glyph and public texture icons across variants and sizes with focus, disable and "
          "activation counts.",
          "字形与公共纹理图标覆盖各变体和尺寸，带聚焦、禁用与激活计数。");
    }
    if (key == "wenyi::ui::Input") {
      return T(
          "Sizes, focus/clear, read-only, disabled, secure, max length, edit actions, IME and "
          "bound value.",
          "尺寸、聚焦/清空、只读、禁用、隐藏输入、最大长度、编辑动作、IME 与绑定值。");
    }
    if (key == "wenyi::ui::TextArea") {
      return T(
          "Multiline Enter/newline, overflow wheel/PageDown scroll, sizes, flags, max length, edit "
          "actions and clear.",
          "多行 Enter 换行、溢出滚轮/PageDown 滚动、尺寸、标志、最大长度、编辑动作与清空。");
    }
    if (key == "wenyi::ui::Checkbox") {
      return T("Checked, indeterminate, sizes, disabled option and disable control.",
               "选中、不确定状态、尺寸、禁用选项与禁用控制。");
    }
    if (key == "wenyi::ui::Radio") {
      return T("Grouped selection, sizes and disabled option.", "分组选择、尺寸与禁用选项。");
    }
    if (key == "wenyi::ui::Toggle") {
      return T("On/off switch sizes and disabled states.", "开关的尺寸与禁用状态。");
    }
    if (key == "wenyi::ui::Range") {
      return T("Pointer drag, keyboard, buttons, bounds/step switching, sizes and disabled state.",
               "指针拖动、方向键、按钮、范围/步长切换、尺寸与禁用状态。");
    }
    if (key == "wenyi::ui::Badge") {
      return T("Count, max_count formatting, text badge and clear.",
               "计数、max_count 格式、文本徽标与清空。");
    }
    if (key == "wenyi::ui::ProgressBar") {
      return T("Horizontal/vertical layouts, progress steps, indeterminate segment and host tick.",
               "水平/垂直布局、进度步进、不确定进度段与宿主 tick。");
    }
    if (key == "wenyi::ui::Spinner") {
      return T("The host tick advances the spinner; resize and reset it with buttons.",
               "宿主 tick 推进加载指示器，可用按钮调整并重置尺寸。");
    }
    if (key == "wenyi::ui::List") {
      return T(
          "Virtualized ListModel list with selection, scroll, notify/refresh and metrics status; "
          "plus plain list append/remove/update/clear.",
          "虚拟化 ListModel "
          "列表支持选择、滚动、通知/刷新与指标状态；另有普通列表的添加/移除/更新/清空。");
    }
    if (key == "wenyi::ui::ScrollView") {
      return T("Scroll vertically or horizontally with the wheel, thumb drag, or buttons.",
               "使用滚轮、拇指拖动或按钮垂直或水平滚动。");
    }
    if (key == "wenyi::ui::ScrollArea") {
      return T("Scroll clipped vertical or horizontal content with wheel, keys, or buttons.",
               "使用滚轮、按键或按钮滚动裁剪的垂直或水平内容。");
    }
    if (key == "wenyi::ui::ScrollBar") {
      return T("Vertical and horizontal scrollbars with drag and step buttons.",
               "垂直与水平滚动条，支持拖动与步进按钮。");
    }
    if (key == "wenyi::ui::Tooltip") {
      return T("Anchor hover with host-tick delay, show/hide/dismiss and delay controls.",
               "锚点悬停配合宿主 tick 延迟、显示/隐藏/关闭与延迟控制。");
    }
    if (key == "wenyi::ui::Modal") {
      return T(
          "Open from the page, then use the modal's built-in Confirm/Cancel/Close buttons; "
          "Escape/backdrop and options stay live.",
          "从页面打开后使用对话框内置确认/取消/关闭按钮；Esc、背景关闭与选项保持实时。");
    }
    if (key == "wenyi::ui::Window") {
      return T(
          "Open and close a real second native window created with Application::create_window.",
          "通过 Application::create_window 打开并关闭真实的第二个原生窗口。");
    }
    if (key == "wenyi::ui::Notification") {
      return T(
          "Duration/delay/queue controls, show/hide/dismiss, host tick expiry, remaining/queue "
          "status and built-in dismiss button.",
          "持续时间/延迟/队列控制、显示/隐藏/关闭、宿主 tick 过期、剩余/队列状态与内置关闭按钮。");
    }
    if (key == "wenyi::ui::State") {
      return T("Update shared observable state with buttons.", "使用按钮更新共享可观察状态。");
    }
    if (key == "wenyi::ui::bind") {
      return T("Button changes state and the bound setter updates the label.",
               "按钮改变状态，绑定 setter 更新标签。");
    }
    if (key == "wenyi::ui::bind_text") {
      return T("State changes update the bound text.", "状态变化更新绑定的文本。");
    }
    if (key == "wenyi::ui::bind_value") {
      return T("State stays linked to both an Input and a TextArea through one-way binding.",
               "状态通过单向绑定同时关联 Input 与 TextArea。");
    }
    if (key == "wenyi::ui::bind_checked") {
      return T("Shared state drives both bound checkbox and toggle.",
               "共享状态同时驱动绑定的复选框与开关。");
    }
    if (key == "wenyi::ui::bind_selected") {
      return T("Shared state drives the bound radio selection.",
               "共享状态驱动绑定的单选框选中状态。");
    }
    if (key == "wenyi::ui::bind_progress") {
      return T("Range changes state and the bound progress bar.",
               "滑块改变状态并同步到绑定的进度条。");
    }
    if (key == "wenyi::ui::bind_count") {
      return T("Buttons change state and the bound badge count.",
               "按钮改变状态并同步到绑定的徽标计数。");
    }
    if (key == "wenyi::ui::bind_enabled") {
      return T("Checkbox state controls the bound button enabled property.",
               "复选框状态控制绑定按钮的启用属性。");
    }
    if (key == "wenyi::ui::bind_visible") {
      return T("Checkbox state controls the bound text visibility.",
               "复选框状态控制绑定文本的可见性。");
    }
    return T("Live native component demo.", "原生组件实时演示。");
  }

  void OpenProjectPage() const {
#if defined(_WIN32)
    // Use the shell directly instead of spawning cmd.exe on the UI thread.
    constexpr int kShowNormal = 1;
    const std::intptr_t result =
        ShellExecuteW(nullptr, L"open", L"https://github.com/dingtongbin/wenyi.git", nullptr,
                      nullptr, kShowNormal);
    (void)result;
#else
    static constexpr const char* kProjectUrl = "https://github.com/dingtongbin/wenyi.git";
#if defined(__APPLE__)
    const char* opener = "open";
#else
    const char* opener = "xdg-open";
#endif
    pid_t child = 0;
    char* const argv[] = {const_cast<char*>(opener), const_cast<char*>(kProjectUrl), nullptr};
    (void)posix_spawnp(&child, opener, nullptr, nullptr, argv, environ);
#endif
  }

  void CreateGithubTexture() {
    wy_context* ctx = root_->ui().context().native_handle();
    if (ctx == nullptr) {
      return;
    }
    constexpr size_t side = wenyi_demo::kGithubIconSize;
    constexpr size_t count = side * side;
    const std::string_view hex(wenyi_demo::kGithubIconAlphaHex);
    if (hex.size() < count * 2) {
      return;
    }
    const auto nibble = [](char ch) -> uint32_t {
      if (ch >= '0' && ch <= '9') {
        return static_cast<uint32_t>(ch - '0');
      }
      if (ch >= 'a' && ch <= 'f') {
        return static_cast<uint32_t>(ch - 'a' + 10);
      }
      if (ch >= 'A' && ch <= 'F') {
        return static_cast<uint32_t>(ch - 'A' + 10);
      }
      return 0;
    };
    std::vector<uint32_t> pixels(count);
    for (size_t index = 0; index < count; ++index) {
      const uint32_t alpha = (nibble(hex[index * 2]) << 4) | nibble(hex[index * 2 + 1]);
      pixels[index] = 0x00FFFFFFu | (alpha << 24);
    }
    wy_texture_desc desc = {};
    wy_texture_desc_init(&desc);
    desc.pixels = pixels.data();
    desc.width = static_cast<uint32_t>(side);
    desc.height = static_cast<uint32_t>(side);
    desc.stride = static_cast<uint32_t>(side * 4);
    desc.format = WY_TEXTURE_RGBA8_UNORM;
    github_texture_ = wy_texture_create(ctx, &desc);
    texture_context_ = github_texture_ != 0 ? ctx : nullptr;
  }

  void RequestToggleLanguage() {
    (void)root_->ui().context().post([this]() { ToggleLanguage(); });
  }

  void ApplyChromeLanguage() {
    if (nav_title_ != nullptr) {
      nav_title_->text(T("wenyi Capability Showcase", "wenyi 组件能力演示"));
    }
    if (language_button_ != nullptr) {
      language_button_->label(T("English", "中文"));
    }
    if (github_button_ != nullptr) {
      github_button_->a11y(client::A11yRole::kButton, T("GitHub repository", "GitHub 仓库"));
    }
    if (window_ != nullptr) {
      (void)window_->set_title(T("wenyi Capability Showcase", "wenyi 组件能力演示"));
    }
    if (secondary_content_ != nullptr) {
      secondary_content_->apply_language(chinese_);
    }
    if (secondary_window_ != nullptr) {
      (void)secondary_window_->set_title(SecondaryWindowContent::WindowTitle(chinese_));
    }
  }

  void ToggleLanguage() {
    chinese_ = !chinese_;
    ApplyChromeLanguage();
    BuildSidebar();
    if (current_category_.empty()) {
      ShowOverview();
    } else {
      ShowCategory(current_category_);
    }
  }

  static client::Style shell_style() {
    return client::Style{}
        .display(client::Display::kColumn)
        .width_percent(100.0f)
        .height_percent(100.0f)
        .gap(0.0f);
  }

  static client::Style nav_bar_style() {
    return client::Style{}
        .display(client::Display::kRow)
        .align_items(client::Align::kCenter)
        .width_percent(100.0f)
        .height(56.0f)
        .padding(8.0f, 12.0f)
        .gap(8.0f)
        .flex_shrink(0.0f);
  }

  static client::Style root_row_style() {
    return client::Style{}
        .display(client::Display::kRow)
        .width_percent(100.0f)
        .flex_grow(1.0f)
        .min_height(0.0f)
        .gap(8.0f)
        .align_items(client::Align::kStretch);
  }

  static client::Style detail_viewport_style() {
    return client::Style{}.flex_grow(1.0f).height_percent(100.0f).min_width(0.0f);
  }

  static client::Style page_style() {
    return client::Style{}
        .display(client::Display::kColumn)
        .padding(16.0f)
        .gap(10.0f)
        .width_percent(100.0f)
        .flex_shrink(0.0f);
  }

  static client::Style section_style() {
    return client::Style{}
        .display(client::Display::kColumn)
        .gap(8.0f)
        .width_percent(100.0f)
        .flex_shrink(0.0f);
  }

  static client::Style row_style() {
    return client::Style{}
        .display(client::Display::kRow)
        .align_items(client::Align::kCenter)
        .gap(8.0f)
        .width_percent(100.0f)
        .flex_shrink(0.0f);
  }

  static client::Style stage_style() {
    return client::Style{}
        .display(client::Display::kColumn)
        .gap(8.0f)
        .width_percent(100.0f)
        .height(190.0f)
        .flex_shrink(0.0f);
  }

  static client::Style overlay_style() {
    return client::Style{}
        .left(0.0f)
        .top(0.0f)
        .width_percent(100.0f)
        .height_percent(100.0f)
        .display(client::Display::kColumn)
        .align_items(client::Align::kCenter)
        .justify_content(client::Justify::kCenter)
        .padding(8.0f)
        .gap(6.0f);
  }

  void CreatePatternTexture() {
    wy_context* ctx = root_->ui().context().native_handle();
    if (ctx == nullptr) {
      return;
    }
    constexpr uint32_t side = 16;
    std::vector<uint32_t> pixels(static_cast<size_t>(side) * side);
    for (uint32_t y = 0; y < side; ++y) {
      for (uint32_t x = 0; x < side; ++x) {
        const bool checker = ((x / 4) + (y / 4)) % 2 == 0;
        const bool cross = (x >= 6 && x < 10) || (y >= 6 && y < 10);
        pixels[static_cast<size_t>(y) * side + x] = (checker || cross) ? 0xFF202020u : 0xFFFFFFFFu;
      }
    }
    wy_texture_desc desc = {};
    wy_texture_desc_init(&desc);
    desc.pixels = pixels.data();
    desc.width = side;
    desc.height = side;
    desc.stride = side * 4;
    desc.format = WY_TEXTURE_RGBA8_UNORM;
    pattern_texture_ = wy_texture_create(ctx, &desc);
    pattern_texture_context_ = pattern_texture_ != 0 ? ctx : nullptr;
  }

  void BuildChrome() {
    shell_ = std::make_unique<ui::Column>(*root_, shell_style());
    nav_bar_ = std::make_unique<ui::Row>(*shell_, nav_bar_style());
    nav_title_ = std::make_unique<ui::Text>(
        *nav_bar_, T("wenyi Capability Showcase", "wenyi 组件能力演示"), ui::TextRole::kTitle);
    nav_spacer_ = std::make_unique<ui::Spacer>(*nav_bar_, 1.0f, false);
    nav_spacer_->width(1.0f).height_percent(100.0f).flex_grow(1.0f);
    language_button_ =
        std::make_unique<ui::Button>(*nav_bar_, T("English", "中文"), ui::ButtonVariant::kOutline);
    language_button_->on_activate(
        [this](const client::ComponentEvent&) { RequestToggleLanguage(); });
    github_button_ = std::make_unique<ui::IconButton>(*nav_bar_, "GH", 36.0f);
    github_button_->variant(ui::ButtonVariant::kSolid);
    github_button_->size(36.0f);
    github_button_->on_activate([this](const client::ComponentEvent&) { OpenProjectPage(); });
    CreateGithubTexture();
    CreatePatternTexture();
    if (github_texture_ != 0) {
      github_button_->icon(github_texture_);
    }
    github_button_->a11y(client::A11yRole::kButton, T("GitHub repository", "GitHub 仓库"));
    nav_divider_ = std::make_unique<ui::Divider>(*shell_);
    row_ = std::make_unique<ui::Row>(*shell_, root_row_style());
  }

  template <typename T, typename... Args>
  T* KeepSidebar(Args&&... args) {
    auto owned = std::make_unique<T>(std::forward<Args>(args)...);
    T* raw = owned.get();
    sidebar_elements_.push_back(std::move(owned));
    return raw;
  }

  void BuildSidebar() {
    if (sidebar_scroll_ == nullptr) {
      wenyi::client::Style sidebar_style;
      sidebar_style.width(260.0f).height_percent(100.0f).flex_shrink(0.0f);
      sidebar_scroll_ = std::make_unique<ui::ScrollView>(*row_, 0.0f, sidebar_style);
      split_ = std::make_unique<ui::Divider>(*row_, true);
    }
    for (auto& element : sidebar_elements_) {
      if (element && *element) {
        element->destroy();
      }
    }
    sidebar_elements_.clear();
    ui::Element& content = sidebar_scroll_->content();
    // Leave a small gutter on the right so the menu buttons do not touch the
    // client-owned scroll track/thumb.
    content.padding(8.0f, 20.0f, 8.0f, 8.0f).gap(4.0f);

    auto* overview = KeepSidebar<ui::Button>(content, T("Overview", "概览"));
    overview->on_activate([this](const client::ComponentEvent&) { RequestOverview(); });

    KeepSidebar<ui::Text>(content, T("Components", "组件"), ui::TextRole::kCaption);
    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      const std::string name = category.name;
      if (!IsShowcaseCategory(name)) {
        continue;
      }
      auto* button = KeepSidebar<ui::Button>(content, CategoryTitle(category));
      button->on_activate([this, name](const client::ComponentEvent&) { RequestCategory(name); });
    }

    auto* api_toggle = KeepSidebar<ui::Button>(
        content, show_api_reference_ ? T("Hide API reference", "隐藏 API 参考")
                                     : T("Show API reference", "显示 API 参考"));
    api_toggle->on_activate([this](const client::ComponentEvent&) { RequestToggleApiReference(); });
    if (show_api_reference_) {
      for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
        const std::string name = category.name;
        if (name == "Overview" || IsShowcaseCategory(name)) {
          continue;
        }
        auto* button = KeepSidebar<ui::Button>(content, CategoryLabel(category));
        button->on_activate([this, name](const client::ComponentEvent&) { RequestCategory(name); });
      }
    }
  }

  void BuildDetail() {
    detail_scroll_ = std::make_unique<ui::ScrollView>(*row_, 0.0f, detail_viewport_style());
  }

  const wenyi_demo::ApiCategory* FindCategory(std::string_view name) const {
    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      if (name == category.name) {
        return &category;
      }
    }
    return nullptr;
  }

  const wenyi_demo::ApiEntry* FindEntry(std::string_view entry_id) const {
    for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
      if (entry_id == wenyi_demo::kApiEntries[index].id) {
        return &wenyi_demo::kApiEntries[index];
      }
    }
    return nullptr;
  }

  size_t CountCategory(std::string_view name) const {
    size_t count = 0;
    for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
      if (name == wenyi_demo::kApiEntries[index].category) {
        ++count;
      }
    }
    return count;
  }

  size_t CountCategoryDemos(std::string_view name) const {
    size_t count = 0;
    for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
      const wenyi_demo::ApiEntry& entry = wenyi_demo::kApiEntries[index];
      if (name == entry.category && entry.demo) {
        ++count;
      }
    }
    return count;
  }

  bool CategoryHasDemo(std::string_view name) const { return CountCategoryDemos(name) > 0; }

  void ResetDetailScroll() {
    if (detail_scroll_ != nullptr) {
      detail_scroll_->scroll_to(0.0f);
      detail_scroll_->sync();
    }
  }

  void RequestOverview() {
    (void)root_->ui().context().post([this]() { ShowOverview(); });
  }

  void RequestCategory(std::string name) {
    (void)root_->ui().context().post([this, name = std::move(name)]() {
      api_reference_mode_ = !CategoryHasDemo(name);
      ShowCategory(name);
    });
  }

  void RequestToggleApiReference() {
    (void)root_->ui().context().post([this]() {
      show_api_reference_ = !show_api_reference_;
      BuildSidebar();
      if (current_category_.empty()) {
        ShowOverview();
      }
    });
  }

  void RequestToggleCategoryMode() {
    const std::string name = current_category_;
    if (name.empty() || !CategoryHasDemo(name)) {
      return;
    }
    (void)root_->ui().context().post([this, name]() {
      api_reference_mode_ = !api_reference_mode_;
      ShowCategory(name);
    });
  }

  void RequestOpenWindow() {
    (void)root_->ui().context().post([this]() { OpenSecondaryWindow(); });
  }

  void RequestCloseWindow() {
    (void)root_->ui().context().post([this]() { CloseSecondaryWindow(); });
  }

  std::string MultiWindowStatusText() const {
    if (secondary_window_ != nullptr) {
      return T("Multi-window: second native window open", "多窗口：第二个原生窗口已打开");
    }
    if (!multi_window_message_.empty()) {
      return std::string(T("Multi-window: ", "多窗口：")) + multi_window_message_;
    }
    return T("Multi-window: second native window closed", "多窗口：第二个原生窗口已关闭");
  }

  void UpdateMultiWindowStatus() {
    if (multi_window_status_ != nullptr && multi_window_status_->valid()) {
      multi_window_status_->text(MultiWindowStatusText());
    }
  }

  void OpenSecondaryWindow() {
    if (app_ == nullptr) {
      multi_window_message_ = T("application unavailable", "应用不可用");
      UpdateMultiWindowStatus();
      return;
    }
    if (secondary_window_ != nullptr) {
      (void)secondary_window_->show(true);
      UpdateMultiWindowStatus();
      return;
    }
    if (app_->headless()) {
      multi_window_message_ =
          T("headless mode shares one context scene; run without --headless for a second native "
            "window",
            "无头模式共享一个上下文场景；去掉 --headless 运行才能打开第二个原生窗口");
      UpdateMultiWindowStatus();
      return;
    }
    ui::WindowOptions options;
    options.native.title = SecondaryWindowContent::WindowTitle(chinese_);
    options.native.width = 480;
    options.native.height = 260;
    options.native.centered = true;
    auto created = app_->create_window(options);
    if (!created.ok()) {
      multi_window_message_ = created.error().message;
      UpdateMultiWindowStatus();
      return;
    }
    secondary_window_ = std::make_unique<ui::Window>(std::move(created).value());
    if (!secondary_window_->ui().ok()) {
      multi_window_message_ = secondary_window_->ui().failure_message();
      if (multi_window_message_.empty()) {
        multi_window_message_ = T("second window UI failed", "第二个窗口 UI 失败");
      }
      secondary_window_.reset();
      UpdateMultiWindowStatus();
      return;
    }
    secondary_close_requested_ = false;
    secondary_content_ = std::make_unique<SecondaryWindowContent>(
        *secondary_window_, [this]() { secondary_close_requested_ = true; }, chinese_);
    multi_window_message_.clear();
    UpdateMultiWindowStatus();
  }

  void CloseSecondaryWindow() {
    if (secondary_content_ != nullptr) {
      secondary_content_.reset();
    }
    if (secondary_window_ != nullptr) {
      secondary_window_.reset();
    }
    secondary_close_requested_ = false;
    UpdateMultiWindowStatus();
  }

  void TickSecondaryWindow() {
    if (secondary_window_ == nullptr) {
      return;
    }
    if (secondary_close_requested_) {
      CloseSecondaryWindow();
      return;
    }
    ui::Window& secondary = *secondary_window_;
    if (secondary.headless() || !secondary.native().valid()) {
      CloseSecondaryWindow();
      return;
    }
    bool close_requested = false;
    const client::Result<void> pumped = secondary.native().pump_events(
        [&secondary, &close_requested](const client::WindowEvent& event) {
          if (event.quit()) {
            close_requested = true;
            return true;
          }
          if (event.resized()) {
            secondary.request_frame();
          }
          return false;
        });
    if (!pumped.ok()) {
      close_requested = true;
    }
    if (!close_requested) {
      secondary.ui().pump_posted();
      if (!secondary.ui().ok()) {
        close_requested = true;
      }
    }
    if (!close_requested) {
      const wy_frame_id frame = secondary.native().commit(WY_COMMIT_NONE);
      if (frame != 0) {
        const client::Result<void> presented = secondary.present();
        if (!presented.ok()) {
          close_requested = true;
        }
      }
    }
    if (close_requested || secondary_close_requested_) {
      CloseSecondaryWindow();
    }
  }

  void BuildOverviewSample() {
    DemoState& state = NewDemoState();
    auto* section = Keep<ui::Column>(*page_mount_, section_style());
    KeepBlockText(*section, T("Quick sample", "快速示例"), ui::TextRole::kTitle);
    auto* row = Keep<ui::Row>(*section, row_style());
    auto* button = Keep<ui::Button>(*row, T("Click me", "点我"));
    auto* clicks =
        Keep<ui::Text>(*row, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, clicks](int value) {
      clicks->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    auto* input = Keep<ui::Input>(*section, T("Type a name", "输入名称"));
    auto* value = KeepBlockText(*section, std::string(T("Value: ", "值：")) + state.name.get(),
                                ui::TextRole::kBody);
    input->on_text_input([&state, this, input](const client::TextEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      const auto current = input->value();
      const std::string text = current.ok() ? current.value() : std::string(event.text);
      state.name.set(text);
      summary_name_ = text;
    });
    KeepSubscription(ui::bind_value(*input, state.name));
    KeepSubscription(state.name.subscribe([this, value](const std::string& current) {
      value->text(std::string(T("Value: ", "值：")) + current);
    }));
  }

  void ShowOverview() {
    current_category_.clear();
    BeginPage();
    KeepBlockText(*page_mount_, T("wenyi Capability Showcase", "wenyi 组件能力演示"),
                  ui::TextRole::kDisplay);
    KeepBlockText(
        *page_mount_,
        T("Live interactive demos of native base components built only with the public C++ "
          "client API.",
          "仅使用公共 C++ 客户端 API 构建的原生基础组件实时交互演示。"),
        ui::TextRole::kBody);
    BuildOverviewSample();

    {
      auto* section = Keep<ui::Column>(*page_mount_, section_style());
      KeepBlockText(*section, T("Multi-window", "多窗口"), ui::TextRole::kTitle);
      KeepBlockText(
          *section,
          T("Tooltip, Modal, Notification and the Overlay helper are in-window scene-tree "
            "overlays. Open a real second native top-level window here.",
            "Tooltip、Modal、Notification 与 Overlay 辅助层 "
            "是窗口内的场景树浮层。在此打开真实的第二个原生顶层窗口。"),
          ui::TextRole::kBody);
      BuildWindowDemo(*section);
    }

    KeepBlockText(*page_mount_, T("Component categories", "组件分类"), ui::TextRole::kTitle);
    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      const std::string name = category.name;
      if (!IsShowcaseCategory(name)) {
        continue;
      }
      auto* section = Keep<ui::Column>(*page_mount_, section_style());
      auto* button = Keep<ui::Button>(*section, CategoryTitle(category));
      button->on_activate([this, name](const client::ComponentEvent&) { RequestCategory(name); });
      KeepBlockText(*section, CategorySummary(category), ui::TextRole::kCaption);
    }

    auto* api_toggle = Keep<ui::Button>(
        *page_mount_, show_api_reference_
                          ? T("Hide API reference categories", "隐藏 API 参考分类")
                          : T("Show API reference categories", "显示 API 参考分类"));
    api_toggle->on_activate([this](const client::ComponentEvent&) { RequestToggleApiReference(); });

    if (show_api_reference_) {
      KeepBlockText(*page_mount_, T("API reference", "API 参考"), ui::TextRole::kTitle);
      for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
        const std::string name = category.name;
        if (name == "Overview" || IsShowcaseCategory(name)) {
          continue;
        }
        auto* section = Keep<ui::Column>(*page_mount_, section_style());
        auto* button = Keep<ui::Button>(*section, CategoryLabel(category));
        button->on_activate([this, name](const client::ComponentEvent&) { RequestCategory(name); });
        KeepBlockText(*section, CategorySummary(category), ui::TextRole::kCaption);
      }
    }
    ResetDetailScroll();
  }

  void ShowCategory(std::string_view name) {
    if (current_category_ != name) {
      current_category_ = std::string(name);
      api_reference_mode_ = !CategoryHasDemo(name);
    }
    BeginPage();
    const wenyi_demo::ApiCategory* category = FindCategory(name);
    const bool has_demos = CategoryHasDemo(name);
    KeepBlockText(*page_mount_, category != nullptr ? CategoryTitle(*category) : std::string(name),
                  ui::TextRole::kDisplay);
    if (category != nullptr) {
      KeepBlockText(*page_mount_, CategorySummary(*category), ui::TextRole::kBody);
    }
    if (has_demos) {
      auto* mode_row = Keep<ui::Row>(*page_mount_, row_style());
      auto* mode_button =
          Keep<ui::Button>(*mode_row, api_reference_mode_ ? T("Live demos", "交互演示")
                                                          : T("API reference", "API 参考"));
      mode_button->on_activate(
          [this](const client::ComponentEvent&) { RequestToggleCategoryMode(); });
      Keep<ui::Text>(
          *mode_row,
          api_reference_mode_
              ? T("All public entries in this category.", "本分类的全部公共条目。")
              : T("Live native controls with visible state.", "带可见状态的原生实时控件。"),
          ui::TextRole::kCaption);
    } else {
      KeepBlockText(*page_mount_, T("API reference", "API 参考"), ui::TextRole::kCaption);
    }
    Keep<ui::Divider>(*page_mount_);

    for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
      const wenyi_demo::ApiEntry& entry = wenyi_demo::kApiEntries[index];
      if (name != entry.category) {
        continue;
      }
      BuildEntrySection(entry);
    }

    if (has_demos && !api_reference_mode_) {
      const size_t total = CountCategory(name);
      const size_t demos = CountCategoryDemos(name);
      if (total > demos) {
        auto* more = Keep<ui::Column>(*page_mount_, section_style());
        KeepBlockText(
            *more,
            std::to_string(total - demos) + T(" API-only entries are listed in API reference mode.",
                                              " 个仅 API 条目可在 API 参考模式中查看。"),
            ui::TextRole::kCaption);
        auto* open = Keep<ui::Button>(*more, T("Open API reference", "打开 API 参考"));
        open->on_activate([this](const client::ComponentEvent&) { RequestToggleCategoryMode(); });
      }
    }
    ResetDetailScroll();
  }

  void BuildEntrySection(const wenyi_demo::ApiEntry& entry) {
    if (!api_reference_mode_ && !entry.demo) {
      return;
    }
    auto* section = Keep<ui::Column>(*page_mount_, section_style());
    if (!api_reference_mode_) {
      KeepBlockText(*section, entry.display, ui::TextRole::kTitle);
      KeepBlockText(*section, DemoUsageNote(entry.id), ui::TextRole::kBody);
      BuildDemo(*section, entry.id);
      Keep<ui::Divider>(*section);
      return;
    }
    KeepBlockText(*section, entry.display, ui::TextRole::kBody);
    KeepBlockText(*section, EntrySummary(entry), ui::TextRole::kBody);

    KeepBlockText(*section, T("API", "接口"), ui::TextRole::kCaption);
    const std::vector<std::string> api_lines = SplitLines(entry.api);
    for (const std::string& line : api_lines) {
      KeepBlockText(*section, line, ui::TextRole::kCaption);
    }

    if (entry.demo) {
      KeepBlockText(*section, T("Live demo", "交互演示"), ui::TextRole::kCaption);
      BuildDemo(*section, entry.id);
    } else {
      KeepBlockText(*section,
                    T("API-only entry. No live component demo.", "仅 API 条目，无交互组件演示。"),
                    ui::TextRole::kCaption);
    }
    Keep<ui::Divider>(*section);
  }

  void CleanupPage() {
    probe_input_ = nullptr;
    probe_text_area_ = nullptr;
    probe_button_ = nullptr;
    probe_button_state_ = nullptr;
    probe_checkbox_ = nullptr;
    probe_radio_b_ = nullptr;
    probe_toggle_ = nullptr;
    probe_range_ = nullptr;
    probe_list_ = nullptr;
    probe_scroll_view_ = nullptr;
    probe_scroll_area_ = nullptr;
    probe_scroll_bar_ = nullptr;
    probe_tooltip_ = nullptr;
    probe_modal_ = nullptr;
    probe_modal_status_ = nullptr;
    probe_notification_ = nullptr;
    probe_window_open_button_ = nullptr;
    probe_window_close_button_ = nullptr;
    probe_window_status_ = nullptr;
    multi_window_status_ = nullptr;
    if (root_ != nullptr) {
      for (uint64_t handler : page_key_handlers_) {
        root_->ui().remove_key_handler(handler);
      }
    }
    page_key_handlers_.clear();
    ClearDemoProbePointers();
    probe_actions_.clear();
    demo_tooltip_bindings_.clear();
    page_tick_refreshers_.clear();
    page_canvas_nodes_.clear();
    page_subscriptions_.clear();
    page_client_subscriptions_.clear();
    page_scroll_views_.clear();
    page_scroll_status_.clear();
    page_scroll_area_status_.clear();
    page_spinners_.clear();
    page_progress_bars_.clear();
    page_notifications_.clear();
    for (auto& overlay : page_overlays_) {
      if (*overlay) {
        overlay->destroy();
      }
    }
    page_overlays_.clear();
    page_elements_.clear();
    page_demo_states_.clear();
    if (page_mount_ != nullptr) {
      page_mount_->destroy();
      page_mount_.reset();
    }
  }

  void BeginPage() {
    CleanupPage();
    auto mount = std::make_unique<ui::Column>(detail_scroll_->content(), page_style());
    page_mount_ = std::move(mount);
  }

  template <typename T, typename... Args>
  T* Keep(Args&&... args) {
    auto owned = std::make_unique<T>(std::forward<Args>(args)...);
    T* raw = owned.get();
    page_elements_.push_back(std::move(owned));
    return raw;
  }

  // Page prose and API signatures need an explicit width: an auto-width text
  // box paints without a wrap constraint and would be cropped by the viewport.
  template <typename... Args>
  ui::Text* KeepBlockText(ui::Element& parent, Args&&... args) {
    ui::Text* text = Keep<ui::Text>(parent, std::forward<Args>(args)...);
    text->style(client::Style{}.width_percent(100.0f).flex_shrink(0.0f));
    return text;
  }

  ui::ScrollView* KeepScroll(ui::Element& parent, float height, bool horizontal = false) {
    auto owned = std::make_unique<ui::ScrollView>(parent, height, client::Style{}, horizontal);
    ui::ScrollView* raw = owned.get();
    page_scroll_views_.push_back(std::move(owned));
    return raw;
  }

  void KeepSubscription(ui::Subscription subscription) {
    page_subscriptions_.push_back(std::move(subscription));
  }

  void KeepClientSubscription(client::Result<client::Subscription> result) {
    if (result.ok()) {
      page_client_subscriptions_.push_back(std::move(result).value());
    } else {
      root_->ui().report(result.status(), "demo.component_subscription");
    }
  }

  void KeepProgressBar(ui::ProgressBar* progress) { page_progress_bars_.push_back(progress); }

  void KeepNotification(ui::Notification* notification) {
    page_notifications_.push_back(notification);
  }

  void RegisterProbeAction(const char* key, ui::Element* control, std::function<bool()> verify) {
    if (control != nullptr && verify) {
      probe_actions_.push_back(DemoProbeAction{key, control, std::move(verify)});
    }
  }

  DemoState& NewDemoState() {
    auto state = std::make_unique<DemoState>(chinese_);
    DemoState* raw = state.get();
    page_demo_states_.push_back(std::move(state));
    return *raw;
  }

  void BuildDemo(ui::Element& parent, std::string_view id) {
    ui::Column& area = *Keep<ui::Column>(parent, section_style());
    if (id == "wenyi::client::Canvas") {
      BuildCanvasDemo(area);
    } else if (id == "wenyi::ui::Component") {
      BuildComponentDemo(area);
    } else if (id == "wenyi::ui::Container") {
      BuildContainerDemo(area);
    } else if (id == "wenyi::ui::Row") {
      BuildRowDemo(area);
    } else if (id == "wenyi::ui::Column") {
      BuildColumnDemo(area);
    } else if (id == "wenyi::ui::Slot") {
      BuildSlotDemo(area);
    } else if (id == "wenyi::ui::Divider") {
      BuildDividerDemo(area);
    } else if (id == "wenyi::ui::Spacer") {
      BuildSpacerDemo(area);
    } else if (id == "wenyi::ui::FocusScope") {
      BuildFocusScopeDemo(area);
    } else if (id == "wenyi::ui::Overlay") {
      BuildOverlayDemo(area);
    } else if (id == "wenyi::ui::Text") {
      BuildTextDemo(area);
    } else if (id == "wenyi::ui::Button") {
      BuildButtonDemo(area);
    } else if (id == "wenyi::ui::IconButton") {
      BuildIconButtonDemo(area);
    } else if (id == "wenyi::ui::Input") {
      BuildInputDemo(area);
    } else if (id == "wenyi::ui::TextArea") {
      BuildTextAreaDemo(area);
    } else if (id == "wenyi::ui::Term") {
      BuildTermDemo(area);
    } else if (id == "wenyi::ui::Checkbox") {
      BuildCheckboxDemo(area);
    } else if (id == "wenyi::ui::Radio") {
      BuildRadioDemo(area);
    } else if (id == "wenyi::ui::Toggle") {
      BuildToggleDemo(area);
    } else if (id == "wenyi::ui::Range") {
      BuildRangeDemo(area);
    } else if (id == "wenyi::ui::Badge") {
      BuildBadgeDemo(area);
    } else if (id == "wenyi::ui::ProgressBar") {
      BuildProgressBarDemo(area);
    } else if (id == "wenyi::ui::Spinner") {
      BuildSpinnerDemo(area);
    } else if (id == "wenyi::ui::List") {
      BuildListDemo(area);
    } else if (id == "wenyi::ui::ScrollView") {
      BuildScrollViewDemo(area);
    } else if (id == "wenyi::ui::ScrollArea") {
      BuildScrollAreaDemo(area);
    } else if (id == "wenyi::ui::ScrollBar") {
      BuildScrollBarDemo(area);
    } else if (id == "wenyi::ui::Tooltip") {
      BuildTooltipDemo(area);
    } else if (id == "wenyi::ui::Modal") {
      BuildModalDemo(area);
    } else if (id == "wenyi::ui::Notification") {
      BuildNotificationDemo(area);
    } else if (id == "wenyi::ui::State") {
      BuildStateDemo(area);
    } else if (id == "wenyi::ui::bind") {
      BuildBindDemo(area);
    } else if (id == "wenyi::ui::bind_text") {
      BuildBindTextDemo(area);
    } else if (id == "wenyi::ui::bind_value") {
      BuildBindValueDemo(area);
    } else if (id == "wenyi::ui::bind_checked") {
      BuildBindCheckedDemo(area);
    } else if (id == "wenyi::ui::bind_selected") {
      BuildBindSelectedDemo(area);
    } else if (id == "wenyi::ui::bind_progress") {
      BuildBindProgressDemo(area);
    } else if (id == "wenyi::ui::bind_count") {
      BuildBindCountDemo(area);
    } else if (id == "wenyi::ui::bind_enabled") {
      BuildBindEnabledDemo(area);
    } else if (id == "wenyi::ui::bind_visible") {
      BuildBindVisibleDemo(area);
    } else if (id == "wenyi::ui::Window") {
      BuildWindowDemo(area);
    } else if (id == "wy_app_supports") {
      BuildAppSupportsDemo(area);
    } else if (id == "wy_diagnostics_schema_version") {
      BuildDiagnosticsSchemaVersionDemo(area);
    } else {
      Keep<ui::Text>(area, T("No live demo registered for this entry.", "此条目未注册交互演示。"),
                     ui::TextRole::kCaption);
    }
  }

  void BuildComponentDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* component = Keep<ui::Component>(area, section_style());
    auto* row = Keep<ui::Row>(*component, row_style());
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(*row, T("Nested button", "嵌套按钮"));
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    RegisterProbeAction("wenyi::ui::Component", button, [&state, label]() {
      return state.clicks.get() == 1 && label->text().find("1") != std::string::npos;
    });
  }

  void BuildContainerDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* container = Keep<ui::Container>(area, section_style());
    auto* row = Keep<ui::Row>(*container, row_style());
    auto* button = Keep<ui::Button>(*row, T("Nested button", "嵌套按钮"));
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    auto* column = Keep<ui::Column>(*container, section_style());
    auto* checkbox = Keep<ui::Checkbox>(*column, T("Nested checkbox", "嵌套复选框"), false);
    auto* checked = Keep<ui::Text>(
        *column, std::string(T("Checked: ", "已勾选：")) + TrueFalse(false), ui::TextRole::kBody);
    checkbox->on_change([this, checked](bool value) {
      checked->text(std::string(T("Checked: ", "已勾选：")) + TrueFalse(value));
    });
    RegisterProbeAction("wenyi::ui::Container.button", button, [&state, label]() {
      return state.clicks.get() == 1 && label->text().find("1") != std::string::npos;
    });
    RegisterProbeAction("wenyi::ui::Container.checkbox", checkbox, [checkbox, checked, this]() {
      return checkbox->checked() && checked->text().find(TrueFalse(true)) != std::string::npos;
    });
  }

  void BuildRowDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* button = Keep<ui::Button>(*row, T("Row button", "Row 按钮"));
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    Keep<ui::Text>(*row, T("Row child", "Row 子项"), ui::TextRole::kBody);
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    RegisterProbeAction("wenyi::ui::Row", button, [&state, label]() {
      return state.clicks.get() == 1 && label->text().find("1") != std::string::npos;
    });
  }

  void BuildColumnDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* column = Keep<ui::Column>(area, section_style());
    Keep<ui::Text>(*column, T("Column child 1", "Column 子项 1"), ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(*column, row_style());
    auto* button = Keep<ui::Button>(*row, T("Nested row button", "嵌套 Row 按钮"));
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    Keep<ui::Text>(*column, T("Column child 3", "Column 子项 3"), ui::TextRole::kBody);
    RegisterProbeAction("wenyi::ui::Column", button, [&state, label]() {
      return state.clicks.get() == 1 && label->text().find("1") != std::string::npos;
    });
  }

  void BuildSlotDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* header = Keep<ui::Slot>(area, "header", section_style());
    Keep<ui::Text>(*header, T("Named header slot", "命名 header 插槽"), ui::TextRole::kBody);
    auto* body = Keep<ui::Slot>(area, "body", section_style());
    Keep<ui::Text>(*body, T("Named body slot", "命名 body 插槽"), ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(*body, T("Slot action", "插槽操作"));
    auto* label =
        Keep<ui::Text>(*body, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    RegisterProbeAction("wenyi::ui::Slot", button, [&state, label]() {
      return state.clicks.get() == 1 && label->text().find("1") != std::string::npos;
    });
  }

  void BuildDividerDemo(ui::Element& area) {
    Keep<ui::Text>(area, T("Above the horizontal divider.", "水平分隔线上方。"),
                   ui::TextRole::kBody);
    auto* divider = Keep<ui::Divider>(area);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, divider, status]() {
      status->text(std::string(T("Thickness: ", "粗细：")) + FormatNumber(divider->thickness(), 0) +
                   T(" | vertical: ", " | 垂直：") + YesNo(divider->vertical()));
    };
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* thicker = Keep<ui::Button>(*controls, T("Thicker", "加粗"));
    auto* reset = Keep<ui::Button>(*controls, T("Reset thickness", "重置粗细"));
    thicker->on_activate([divider, render](const client::ComponentEvent&) {
      divider->thickness(std::min(4.0f, divider->thickness() + 1.0f));
      render();
    });
    reset->on_activate([divider, render](const client::ComponentEvent&) {
      divider->thickness(1.0f);
      render();
    });
    Keep<ui::Text>(area, T("Below the horizontal divider.", "水平分隔线下方。"),
                   ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    row->height(60.0f);
    Keep<ui::Text>(*row, T("Left", "左"), ui::TextRole::kBody);
    auto* vertical = Keep<ui::Divider>(*row, true);
    vertical->thickness(2.0f);
    Keep<ui::Text>(*row, T("Right", "右"), ui::TextRole::kBody);
    render();
    RegisterProbeAction("wenyi::ui::Divider", thicker, [this, divider, status]() {
      return divider->thickness() > 1.0f &&
             status->text().find(T("vertical:", "垂直：")) != std::string::npos;
    });
  }

  void BuildSpacerDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    Keep<ui::Text>(*row, T("Left text", "左侧文本"), ui::TextRole::kBody);
    auto* spacer = Keep<ui::Spacer>(*row, 80.0f, false);
    Keep<ui::Text>(*row, T("Right text", "右侧文本"), ui::TextRole::kBody);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, spacer, status]() {
      status->text(std::string(T("Spacer size: ", "间隔尺寸：")) + FormatNumber(spacer->size(), 0) +
                   T(" px | vertical: ", " 像素 | 垂直：") + YesNo(spacer->vertical()));
    };
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* narrower = Keep<ui::Button>(*controls, T("Narrower", "变窄"));
    auto* wider = Keep<ui::Button>(*controls, T("Wider", "变宽"));
    narrower->on_activate([spacer, render](const client::ComponentEvent&) {
      spacer->size(std::max(8.0f, spacer->size() - 16.0f));
      render();
    });
    wider->on_activate([spacer, render](const client::ComponentEvent&) {
      spacer->size(std::min(240.0f, spacer->size() + 16.0f));
      render();
    });
    render();
    RegisterProbeAction("wenyi::ui::Spacer", wider, [this, spacer, status]() {
      return spacer->size() > 80.0f &&
             status->text().find(T("Spacer size:", "间隔尺寸：")) != std::string::npos;
    });
  }

  void BuildFocusScopeDemo(ui::Element& area) {
    auto* scope = Keep<ui::FocusScope>(area, section_style());
    auto* first = Keep<ui::Button>(*scope, T("First focusable", "第一个可聚焦项"));
    auto* second = Keep<ui::Button>(*scope, T("Second focusable", "第二个可聚焦项"));
    scope->add_focusable(*first);
    scope->add_focusable(*second);
    scope->return_focus(*first);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    Keep<ui::Text>(area,
                   T("Focus a scoped button, then press N / P for next / previous.",
                     "聚焦组内按钮后按 N / P 切换下一个/上一个。"),
                   ui::TextRole::kCaption);
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* focus_first = Keep<ui::Button>(*controls, T("Focus first", "聚焦第一个"));
    auto* focus_last = Keep<ui::Button>(*controls, T("Focus last", "聚焦最后一个"));
    auto* scope_controls = Keep<ui::Row>(area, row_style());
    auto* activate = Keep<ui::Button>(*scope_controls, T("Activate scope", "激活焦点组"));
    auto* deactivate = Keep<ui::Button>(*scope_controls, T("Deactivate scope", "停用焦点组"));
    auto* reset = Keep<ui::Button>(*scope_controls, T("Reset focusables", "重置可聚焦项"));
    auto* trap = Keep<ui::Checkbox>(*scope_controls, T("Trap focus", "捕获焦点"), false);
    trap->width(160.0f);
    auto refresh = [this, scope, status, trap]() {
      SetTextIfChanged(status, std::string(T("Focus index: ", "焦点索引：")) +
                                   std::to_string(scope->focus_index()) +
                                   T(" | count: ", " | 数量：") +
                                   std::to_string(scope->focusable_count()) +
                                   T(" | active: ", " | 已激活：") + YesNo(scope->active()) +
                                   T(" | trap: ", " | 捕获：") + YesNo(scope->trap_focus()));
      if (trap->checked() != scope->trap_focus()) {
        trap->checked(scope->trap_focus());
      }
    };
    focus_first->on_activate([scope, refresh](const client::ComponentEvent&) {
      scope->focus_first();
      refresh();
    });
    focus_last->on_activate([scope, refresh](const client::ComponentEvent&) {
      scope->focus_last();
      refresh();
    });
    activate->on_activate([scope, refresh](const client::ComponentEvent&) {
      scope->activate();
      refresh();
    });
    deactivate->on_activate([scope, refresh](const client::ComponentEvent&) {
      scope->deactivate();
      refresh();
    });
    reset->on_activate([scope, first, second, refresh](const client::ComponentEvent&) {
      scope->clear_focusables();
      scope->add_focusable(*first);
      scope->add_focusable(*second);
      refresh();
    });
    trap->on_change([scope, refresh](bool value) {
      scope->trap_focus(value);
      refresh();
    });
    const uint64_t key_handler =
        root_->ui().add_key_handler([this, scope, refresh](const client::KeyEvent& event) {
          if (scope == nullptr || !scope->valid() || event.capture_phase() || !event.raw_input() ||
              event.repeat || event.event_id != WY_COMPONENT_EVENT_KEY_DOWN) {
            return false;
          }
          if (event.key == 'n' || event.key == 'N') {
            scope->focus_next();
            refresh();
            return true;
          }
          if (event.key == 'p' || event.key == 'P') {
            scope->focus_prev();
            refresh();
            return true;
          }
          return false;
        });
    page_key_handlers_.push_back(key_handler);
    auto on_focus = [refresh](const client::FocusEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      refresh();
    };
    KeepClientSubscription(first->component().on_focus(on_focus));
    KeepClientSubscription(second->component().on_focus(on_focus));
    probe_focus_scope_ = scope;
    probe_focus_first_ = focus_first;
    probe_focus_last_ = focus_last;
    probe_focus_item_first_ = first;
    probe_focus_item_second_ = second;
    probe_focus_trap_ = trap;
    probe_focus_activate_ = activate;
    probe_focus_deactivate_ = deactivate;
    probe_focus_reset_ = reset;
    probe_focus_status_ = status;
    refresh();
    RegisterProbeAction("wenyi::ui::FocusScope", focus_first, [scope, first, status, this]() {
      return scope->focus_index() == 0 && first->is_focused() &&
             status->text().find(T("Focus index: ", "焦点索引：")) != std::string::npos;
    });
  }

  void BuildOverlayDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* stage = Keep<ui::Container>(area, stage_style());
    auto* base = Keep<ui::Column>(*stage, section_style());
    Keep<ui::Text>(*base, T("Base layer content.", "基础层内容。"), ui::TextRole::kBody);
    auto* toggle = Keep<ui::Checkbox>(*base, T("Show overlay", "显示覆盖层"), true);
    auto* overlay = Keep<ui::Overlay>(*stage, overlay_style());
    Keep<ui::Text>(*overlay, T("Overlay layer content.", "覆盖层内容。"), ui::TextRole::kBody);
    auto* overlay_controls = Keep<ui::Row>(*overlay, row_style());
    overlay_controls->justify_content(client::Justify::kCenter);
    auto* button = Keep<ui::Button>(*overlay_controls, T("Overlay button", "覆盖层按钮"));
    auto* close = Keep<ui::Button>(*overlay_controls, T("Close overlay", "关闭覆盖层"));
    auto* label = Keep<ui::Text>(*overlay, std::string(T("Clicks: ", "点击次数：")) + "0",
                                 ui::TextRole::kBody);
    auto render = [this, overlay, status, &state]() {
      status->text(std::string(T("Overlay visible: ", "覆盖层可见：")) +
                   YesNo(overlay->is_visible()) + T(" | clicks: ", " | 点击次数：") +
                   std::to_string(state.clicks.get()) +
                   T(" | scene-tree overlay centered in stage", " | 场景树浮层，在舞台内居中"));
    };
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    toggle->on_change([overlay, render](bool value) {
      overlay->visible(value);
      render();
    });
    close->on_activate([overlay, toggle, render](const client::ComponentEvent&) {
      overlay->visible(false);
      toggle->checked(false);
      render();
    });
    probe_overlay_ = overlay;
    probe_overlay_stage_ = stage;
    probe_overlay_toggle_ = toggle;
    probe_overlay_close_ = close;
    probe_overlay_button_ = button;
    probe_overlay_status_ = status;
    render();
    RegisterProbeAction("wenyi::ui::Overlay", close, [this, overlay, status]() {
      return !overlay->is_visible() &&
             status->text().find(T("Overlay visible:", "覆盖层可见：")) != std::string::npos;
    });
  }

  void BuildTextDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* live = KeepBlockText(area, state.name.get(), ui::TextRole::kBody);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, live, status]() {
      status->text(std::string(T("Text: ", "文本：")) + live->text() +
                   T(" | role: body | align/size/color wrappers applied",
                     " | 角色：正文 | 已应用对齐/字号/颜色封装"));
    };
    auto* row = Keep<ui::Row>(area, row_style());
    auto* alpha = Keep<ui::Button>(*row, T("Set alpha", "设为 alpha"));
    auto* beta = Keep<ui::Button>(*row, T("Set beta", "设为 beta"));
    auto* smaller = Keep<ui::Button>(*row, T("Smaller", "变小"));
    auto* larger = Keep<ui::Button>(*row, T("Larger", "变大"));
    auto* left = Keep<ui::Button>(*row, T("Align left", "左对齐"));
    auto* center = Keep<ui::Button>(*row, T("Align center", "居中"));
    alpha->on_activate([&state](const client::ComponentEvent&) { state.name.set("alpha"); });
    beta->on_activate([&state](const client::ComponentEvent&) { state.name.set("beta"); });
    smaller->on_activate([live, render](const client::ComponentEvent&) {
      live->size(std::max(10.0f, live->text_style().wy().size - 2.0f));
      render();
    });
    larger->on_activate([live, render](const client::ComponentEvent&) {
      live->size(std::min(28.0f, live->text_style().wy().size + 2.0f));
      render();
    });
    left->on_activate([live, render](const client::ComponentEvent&) {
      live->align(client::TextAlign::kStart);
      render();
    });
    center->on_activate([live, render](const client::ComponentEvent&) {
      live->align(client::TextAlign::kCenter);
      render();
    });
    KeepSubscription(ui::bind_text(*live, state.name));
    KeepSubscription(state.name.subscribe([render](const std::string&) { render(); }));
    Keep<ui::Text>(area, T("Caption role", "说明文字角色"), ui::TextRole::kCaption);
    Keep<ui::Text>(area, T("Body role renders ordinary prose.", "正文角色渲染普通文本。"),
                   ui::TextRole::kBody);
    Keep<ui::Text>(area, T("Title role", "标题角色"), ui::TextRole::kTitle);
    Keep<ui::Text>(area, T("Display role", "展示角色"), ui::TextRole::kDisplay);
    probe_text_status_ = status;
    render();
    RegisterProbeAction("wenyi::ui::Text", alpha, [this, live, status]() {
      return live->text() == "alpha" &&
             status->text().find(T("Text: ", "文本：")) != std::string::npos;
    });
  }

  void BuildButtonDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("none", "无");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, status, &state]() {
      const bool target_disabled = probe_button_ != nullptr && probe_button_->disabled();
      const bool target_focused = probe_button_ != nullptr && probe_button_->is_focused();
      SetTextIfChanged(status, std::string(T("Clicks: ", "点击次数：")) +
                                   std::to_string(state.clicks.get()) +
                                   T(" | last: ", " | 最近：") + state.action +
                                   T(" | disabled: ", " | 已禁用：") + YesNo(target_disabled) +
                                   T(" | focused: ", " | 已聚焦：") + YesNo(target_focused));
    };
    const ui::ButtonVariant variants[] = {ui::ButtonVariant::kSolid, ui::ButtonVariant::kSoft,
                                          ui::ButtonVariant::kOutline, ui::ButtonVariant::kGhost};
    const ui::ControlSize sizes[] = {ui::ControlSize::kSmall, ui::ControlSize::kMedium,
                                     ui::ControlSize::kLarge};
    for (ui::ButtonVariant variant : variants) {
      auto* row = Keep<ui::Row>(area, row_style());
      for (size_t size_index = 0; size_index < std::size(sizes); ++size_index) {
        const std::string label = VariantText(variant) + " " + SizeText(sizes[size_index]);
        auto* button = Keep<ui::Button>(*row, label, variant, sizes[size_index]);
        button->on_activate([&state, this, label, render](const client::ComponentEvent&) {
          state.clicks.update([](int value) { return value + 1; });
          state.action = label;
          ++summary_clicks_;
          render();
        });
        probe_buttons_.push_back(button);
        if (variant == ui::ButtonVariant::kSolid && size_index == 1) {
          probe_button_ = button;
          probe_button_state_ = &state;
        }
      }
    }
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* focus = Keep<ui::Button>(*controls, T("Focus button", "聚焦按钮"));
    auto* disabled = Keep<ui::Checkbox>(*controls, T("Disable all buttons", "禁用全部按钮"), false);
    disabled->width(210.0f);
    probe_button_disable_ = disabled;
    probe_button_focus_ = focus;
    probe_button_status_ = status;
    focus->on_activate([this, render](const client::ComponentEvent&) {
      if (probe_button_ != nullptr) {
        probe_button_->focus();
      }
      render();
    });
    disabled->on_change([this, focus, render](bool value) {
      for (ui::Button* button : probe_buttons_) {
        button->disabled(value);
      }
      focus->disabled(value);
      render();
    });
    KeepSubscription(ui::bind(state.clicks, [render](int) { render(); }));
    if (probe_button_ != nullptr) {
      KeepClientSubscription(
          probe_button_->component().on_focus([render](const client::FocusEvent& event) {
            if (event.capture_phase()) {
              return;
            }
            render();
          }));
      RegisterProbeAction("wenyi::ui::Button", probe_button_, [&state, status, this]() {
        return state.clicks.get() >= 1 &&
               status->text().find(T("Clicks: ", "点击次数：")) != std::string::npos;
      });
    }
    render();
  }

  void BuildIconButtonDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("none", "无");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, status, &state]() {
      const uint64_t icon_handle =
          probe_icon_texture_ != nullptr
              ? probe_icon_texture_->component().get_handle(WY_PROP_ICON).value_or(0)
              : 0;
      const bool disabled = probe_icon_glyph_ == nullptr || probe_icon_glyph_->disabled();
      SetTextIfChanged(
          status, std::string(T("Clicks: ", "点击次数：")) + std::to_string(state.clicks.get()) +
                      T(" | last: ", " | 最近：") + state.action + T(" | glyph: ", " | 字形：") +
                      (probe_icon_glyph_ != nullptr ? probe_icon_glyph_->glyph() : "-") +
                      T(" | texture: ", " | 纹理：") + YesNo(icon_handle != 0) +
                      T(" | disabled: ", " | 已禁用：") + YesNo(disabled) +
                      T(" | focused: ", " | 已聚焦：") +
                      YesNo(probe_icon_glyph_ != nullptr && probe_icon_glyph_->is_focused()));
    };
    auto* row = Keep<ui::Row>(area, row_style());
    auto* glyph = Keep<ui::IconButton>(*row, "+");
    glyph->a11y(client::A11yRole::kButton, T("Glyph icon button", "字形图标按钮"));
    glyph->tooltip(T("Glyph icon button", "字形图标按钮"));
    auto* texture = Keep<ui::IconButton>(*row, "*");
    texture->a11y(client::A11yRole::kButton, T("Texture icon button", "纹理图标按钮"));
    texture->tooltip(T("Texture icon button", "纹理图标按钮"));
    if (pattern_texture_ != 0) {
      texture->icon(pattern_texture_);
    }
    auto* focus = Keep<ui::Button>(*row, T("Focus glyph icon", "聚焦字形图标"));
    auto* disabled =
        Keep<ui::Checkbox>(*row, T("Disable glyph/texture icons", "禁用字形/纹理图标"), false);
    disabled->width(250.0f);
    auto activate = [&state, this, render](const std::string& action) {
      state.clicks.update([](int value) { return value + 1; });
      state.action = action;
      ++summary_clicks_;
      render();
    };
    glyph->on_activate(
        [activate, this](const client::ComponentEvent&) { activate(T("glyph", "字形")); });
    texture->on_activate(
        [activate, this](const client::ComponentEvent&) { activate(T("texture", "纹理")); });
    probe_icon_glyph_ = glyph;
    probe_icon_texture_ = texture;
    probe_icon_focus_target_ = glyph;
    probe_icon_focus_ = focus;
    probe_icon_disable_ = disabled;
    probe_icon_status_ = status;
    probe_icon_buttons_.push_back(glyph);
    probe_icon_buttons_.push_back(texture);
    const ui::ButtonVariant variants[] = {ui::ButtonVariant::kSolid, ui::ButtonVariant::kSoft,
                                          ui::ButtonVariant::kOutline, ui::ButtonVariant::kGhost};
    auto* variant_row = Keep<ui::Row>(area, row_style());
    for (ui::ButtonVariant variant : variants) {
      const std::string label = VariantText(variant);
      auto* button = Keep<ui::IconButton>(*variant_row, "+");
      button->variant(variant);
      button->a11y(client::A11yRole::kButton, label);
      button->tooltip(label);
      button->on_activate([activate, label](const client::ComponentEvent&) { activate(label); });
      probe_icon_buttons_.push_back(button);
    }
    const ui::ControlSize sizes[] = {ui::ControlSize::kSmall, ui::ControlSize::kMedium,
                                     ui::ControlSize::kLarge};
    auto* size_row = Keep<ui::Row>(area, row_style());
    for (ui::ControlSize size : sizes) {
      const std::string label = SizeText(size);
      auto* button = Keep<ui::IconButton>(*size_row, "+");
      button->size(size);
      button->a11y(client::A11yRole::kButton, label);
      button->tooltip(label);
      button->on_activate([activate, label](const client::ComponentEvent&) { activate(label); });
      probe_icon_buttons_.push_back(button);
    }
    focus->on_activate([glyph](const client::ComponentEvent&) { glyph->focus(); });
    disabled->on_change([glyph, texture, focus, render](bool value) {
      glyph->enabled(!value);
      texture->enabled(!value);
      focus->disabled(value);
      render();
    });
    KeepSubscription(ui::bind(state.clicks, [render](int) { render(); }));
    KeepClientSubscription(glyph->component().on_focus([render](const client::FocusEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      render();
    }));
    RegisterProbeAction("wenyi::ui::IconButton", texture, [&state, this, status]() {
      return state.clicks.get() >= 1 &&
             status->text().find(T("Clicks: ", "点击次数：")) != std::string::npos;
    });
    render();
  }

  void BuildInputDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* input = Keep<ui::Input>(area, T("Type a name", "输入名称"));
    probe_input_ = input;
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* ime_status = KeepBlockText(area, T("IME/text event: idle", "输入法/文本事件：空闲"),
                                     ui::TextRole::kCaption);
    auto render = [this, status, input, &state]() {
      const auto current = input->value();
      std::string value = current.ok() ? current.value() : std::string();
      if (input->secure() && !value.empty()) {
        value = T("(masked)", "（已隐藏）");
      }
      const std::string max_text =
          input->max_length() > 0 ? std::to_string(input->max_length()) : T("none", "无");
      SetTextIfChanged(status, std::string(T("Value: ", "值：")) + value +
                                   T(" | size: ", " | 尺寸：") + SizeText(input->size()) +
                                   T(" | focused: ", " | 已聚焦：") + YesNo(input->is_focused()) +
                                   T(" | read-only: ", " | 只读：") + YesNo(input->read_only()) +
                                   T(" | disabled: ", " | 已禁用：") + YesNo(input->disabled()) +
                                   T(" | secure: ", " | 隐藏：") + YesNo(input->secure()) +
                                   T(" | max: ", " | 最大长度：") + max_text +
                                   T(" | caret: ", " | 光标：") + std::to_string(input->caret()) +
                                   T(" | last: ", " | 最近操作：") + state.action);
    };
    input->on_text_input([&state, this, input, render](const client::TextEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      const auto current = input->value();
      const std::string text = current.ok() ? current.value() : std::string(event.text);
      state.name.set(text);
      summary_name_ = text;
      render();
    });
    input->on_ime([this, ime_status, render](const client::ImeEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      std::string detail = T("IME/text event: ", "输入法/文本事件：");
      if (!event.text.empty()) {
        detail += std::string(event.text);
      }
      if (event.candidate_count > 0) {
        if (!event.text.empty()) {
          detail += " ";
        }
        detail += T("candidates ", "候选 ") + std::to_string(event.candidate_count);
      }
      if (event.text.empty() && event.candidate_count == 0) {
        detail += T("editing", "编辑中");
      }
      SetTextIfChanged(ime_status, detail);
      render();
    });
    auto* row = Keep<ui::Row>(area, row_style());
    auto* focus_button = Keep<ui::Button>(*row, T("Focus", "聚焦"));
    auto* clear_button = Keep<ui::Button>(*row, T("Clear", "清空"));
    auto* read_only = Keep<ui::Checkbox>(*row, T("Read-only", "只读"), false);
    auto* disabled = Keep<ui::Checkbox>(*row, T("Disabled", "禁用"), false);
    auto* secure = Keep<ui::Checkbox>(*row, T("Secure", "隐藏输入"), false);
    read_only->width(140.0f);
    disabled->width(130.0f);
    secure->width(150.0f);
    auto* size_row = Keep<ui::Row>(area, row_style());
    auto* size_small = Keep<ui::Button>(*size_row, T("Small size", "小尺寸"));
    auto* size_medium = Keep<ui::Button>(*size_row, T("Medium size", "中尺寸"));
    auto* size_large = Keep<ui::Button>(*size_row, T("Large size", "大尺寸"));
    auto* max_toggle = Keep<ui::Checkbox>(*size_row, T("Limit 8 chars", "限制 8 字符"), false);
    max_toggle->width(190.0f);
    auto* actions = Keep<ui::Row>(area, row_style());
    auto* undo = Keep<ui::Button>(*actions, T("Undo", "撤销"));
    auto* redo = Keep<ui::Button>(*actions, T("Redo", "重做"));
    auto* copy = Keep<ui::Button>(*actions, T("Copy", "复制"));
    auto* cut = Keep<ui::Button>(*actions, T("Cut", "剪切"));
    auto* paste = Keep<ui::Button>(*actions, T("Paste", "粘贴"));
    auto run_action = [this, input, &state, render](const char* en, const char* zh,
                                                    uint32_t action_id) {
      const client::Result<wy_value> result = input->component().invoke(action_id);
      state.action = std::string(T(en, zh)) + T(": ", "：") + ActionResultText(result);
      render();
    };
    focus_button->on_activate(
        [input, state_ptr = &state, render, this](const client::ComponentEvent&) {
          input->focus();
          state_ptr->action = T("focus", "聚焦");
          render();
        });
    clear_button->on_activate([input, &state, this, render](const client::ComponentEvent&) {
      input->clear();
      state.name.set("");
      summary_name_.clear();
      state.action = T("clear: ok", "清空：成功");
      render();
    });
    read_only->on_change([input, &state, this, render](bool value) {
      input->read_only(value);
      state.action = value ? T("read-only on", "只读开启") : T("read-only off", "只读关闭");
      render();
    });
    disabled->on_change([input, &state, this, render](bool value) {
      input->disabled(value);
      state.action = value ? T("disabled", "已禁用") : T("enabled", "已启用");
      render();
    });
    secure->on_change([input, &state, this, render](bool value) {
      input->secure(value);
      state.action = value ? T("secure on", "隐藏开启") : T("secure off", "隐藏关闭");
      render();
    });
    size_small->on_activate([input, &state, this, render](const client::ComponentEvent&) {
      input->size(ui::ControlSize::kSmall);
      state.action = T("small", "小尺寸");
      render();
    });
    size_medium->on_activate([input, &state, this, render](const client::ComponentEvent&) {
      input->size(ui::ControlSize::kMedium);
      state.action = T("medium", "中尺寸");
      render();
    });
    size_large->on_activate([input, &state, this, render](const client::ComponentEvent&) {
      input->size(ui::ControlSize::kLarge);
      state.action = T("large", "大尺寸");
      render();
    });
    max_toggle->on_change([input, &state, this, render](bool value) {
      input->max_length(value ? 8 : 0);
      state.action = value ? T("max 8", "最大 8") : T("max off", "无最大长度");
      render();
    });
    undo->on_activate([run_action](const client::ComponentEvent&) {
      run_action("undo", "撤销", WY_ACTION_UNDO);
    });
    redo->on_activate([run_action](const client::ComponentEvent&) {
      run_action("redo", "重做", WY_ACTION_REDO);
    });
    copy->on_activate([run_action](const client::ComponentEvent&) {
      run_action("copy", "复制", WY_ACTION_COPY);
    });
    cut->on_activate(
        [run_action](const client::ComponentEvent&) { run_action("cut", "剪切", WY_ACTION_CUT); });
    paste->on_activate([run_action](const client::ComponentEvent&) {
      run_action("paste", "粘贴", WY_ACTION_PASTE);
    });
    probe_input_focus_ = focus_button;
    probe_input_clear_ = clear_button;
    probe_input_read_only_ = read_only;
    probe_input_disabled_ = disabled;
    probe_input_secure_ = secure;
    probe_input_max_ = max_toggle;
    probe_input_size_small_ = size_small;
    probe_input_size_medium_ = size_medium;
    probe_input_size_large_ = size_large;
    probe_input_undo_ = undo;
    probe_input_redo_ = redo;
    probe_input_copy_ = copy;
    probe_input_cut_ = cut;
    probe_input_paste_ = paste;
    probe_input_status_ = status;
    probe_input_ime_status_ = ime_status;
    KeepSubscription(ui::bind_value(*input, state.name));
    KeepSubscription(state.name.subscribe([render](const std::string&) { render(); }));
    KeepClientSubscription(input->component().on_focus([render](const client::FocusEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      render();
    }));
    KeepClientSubscription(input->component().on_key([render](const client::KeyInputEvent& event) {
      if (event.capture_phase() || !event.raw_input() || event.repeat ||
          event.event_id != WY_COMPONENT_EVENT_KEY_DOWN) {
        return;
      }
      render();
    }));
    RegisterProbeAction("wenyi::ui::Input", focus_button, [this, input, status]() {
      return input->is_focused() &&
             status->text().find(T("focused: ", "已聚焦：")) != std::string::npos;
    });
    render();
  }

  void BuildTextAreaDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* editor = Keep<ui::TextArea>(area, T("Type notes", "输入备注"));
    probe_text_area_ = editor;
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    const auto line_count = [editor]() -> int64_t {
      int64_t lines = 0;
      if (!editor->component()
               .query(
                   WY_QUERY_LINE_COUNT, nullptr, 0,
                   [](void* user, const wy_query_item* item) -> wy_status {
                     if (item != nullptr && item->value.kind == WY_VALUE_I64) {
                       *static_cast<int64_t*>(user) = item->value.i64;
                       return WY_QUERY_STOP;
                     }
                     return WY_OK;
                   },
                   &lines)
               .ok()) {
        return 0;
      }
      return lines;
    };
    auto render = [this, editor, status, &state, line_count]() {
      const auto current = editor->value();
      const std::string text = current.ok() ? current.value() : std::string();
      const std::string max_text =
          editor->max_length() > 0 ? std::to_string(editor->max_length()) : T("none", "无");
      SetTextIfChanged(
          status, std::string(T("Length: ", "长度：")) + std::to_string(text.size()) +
                      T(" | lines: ", " | 行数：") + std::to_string(line_count()) +
                      T(" | size: ", " | 尺寸：") + SizeText(editor->size()) +
                      T(" | focused: ", " | 已聚焦：") + YesNo(editor->is_focused()) +
                      T(" | read-only: ", " | 只读：") + YesNo(editor->read_only()) +
                      T(" | disabled: ", " | 已禁用：") + YesNo(editor->disabled()) +
                      T(" | secure: ", " | 隐藏：") + YesNo(editor->secure()) +
                      T(" | max: ", " | 最大长度：") + max_text + T(" | caret: ", " | 光标：") +
                      std::to_string(editor->caret()) +
                      T(" | wheel/PageDown scrolls overflow", " | 溢出时可用滚轮/PageDown 滚动") +
                      T(" | last: ", " | 最近操作：") + state.action);
    };
    editor->on_text_input([render](const client::TextEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      render();
    });
    auto* row = Keep<ui::Row>(area, row_style());
    auto* focus_button = Keep<ui::Button>(*row, T("Focus", "聚焦"));
    auto* clear_button = Keep<ui::Button>(*row, T("Clear", "清空"));
    auto* fill_button = Keep<ui::Button>(*row, T("Fill lines", "填充多行"));
    auto* read_only = Keep<ui::Checkbox>(*row, T("Read-only", "只读"), false);
    auto* disabled = Keep<ui::Checkbox>(*row, T("Disabled", "禁用"), false);
    read_only->width(140.0f);
    disabled->width(130.0f);
    auto* size_row = Keep<ui::Row>(area, row_style());
    auto* secure = Keep<ui::Checkbox>(*size_row, T("Secure", "隐藏输入"), false);
    auto* max_toggle = Keep<ui::Checkbox>(*size_row, T("Limit 24 chars", "限制 24 字符"), false);
    secure->width(150.0f);
    max_toggle->width(200.0f);
    auto* size_small = Keep<ui::Button>(*size_row, T("Small size", "小尺寸"));
    auto* size_medium = Keep<ui::Button>(*size_row, T("Medium size", "中尺寸"));
    auto* size_large = Keep<ui::Button>(*size_row, T("Large size", "大尺寸"));
    auto* actions = Keep<ui::Row>(area, row_style());
    auto* undo = Keep<ui::Button>(*actions, T("Undo", "撤销"));
    auto* redo = Keep<ui::Button>(*actions, T("Redo", "重做"));
    auto* copy = Keep<ui::Button>(*actions, T("Copy", "复制"));
    auto* cut = Keep<ui::Button>(*actions, T("Cut", "剪切"));
    auto* paste = Keep<ui::Button>(*actions, T("Paste", "粘贴"));
    auto run_action = [this, editor, &state, render](const char* en, const char* zh,
                                                     uint32_t action_id) {
      const client::Result<wy_value> result = editor->component().invoke(action_id);
      state.action = std::string(T(en, zh)) + T(": ", "：") + ActionResultText(result);
      render();
    };
    focus_button->on_activate([editor, &state, this, render](const client::ComponentEvent&) {
      editor->focus();
      state.action = T("focus", "聚焦");
      render();
    });
    clear_button->on_activate([editor, &state, this, render](const client::ComponentEvent&) {
      editor->clear();
      state.action = T("clear: ok", "清空：成功");
      render();
    });
    fill_button->on_activate([editor, &state, this, render](const client::ComponentEvent&) {
      std::string lines;
      for (int index = 1; index <= 14; ++index) {
        if (!lines.empty()) {
          lines.push_back('\n');
        }
        lines += std::string(T("Line ", "行 ")) + std::to_string(index);
      }
      editor->value(lines);
      state.action = T("filled 14 lines", "已填充 14 行");
      render();
    });
    read_only->on_change([editor, &state, this, render](bool value) {
      editor->read_only(value);
      state.action = value ? T("read-only on", "只读开启") : T("read-only off", "只读关闭");
      render();
    });
    disabled->on_change([editor, &state, this, render](bool value) {
      editor->disabled(value);
      state.action = value ? T("disabled", "已禁用") : T("enabled", "已启用");
      render();
    });
    secure->on_change([editor, &state, this, render](bool value) {
      editor->secure(value);
      state.action = value ? T("secure on", "隐藏开启") : T("secure off", "隐藏关闭");
      render();
    });
    max_toggle->on_change([editor, &state, this, render](bool value) {
      editor->max_length(value ? 24 : 0);
      state.action = value ? T("max 24", "最大 24") : T("max off", "无最大长度");
      render();
    });
    size_small->on_activate([editor, &state, this, render](const client::ComponentEvent&) {
      editor->size(ui::ControlSize::kSmall);
      state.action = T("small", "小尺寸");
      render();
    });
    size_medium->on_activate([editor, &state, this, render](const client::ComponentEvent&) {
      editor->size(ui::ControlSize::kMedium);
      state.action = T("medium", "中尺寸");
      render();
    });
    size_large->on_activate([editor, &state, this, render](const client::ComponentEvent&) {
      editor->size(ui::ControlSize::kLarge);
      state.action = T("large", "大尺寸");
      render();
    });
    undo->on_activate([run_action](const client::ComponentEvent&) {
      run_action("undo", "撤销", WY_ACTION_UNDO);
    });
    redo->on_activate([run_action](const client::ComponentEvent&) {
      run_action("redo", "重做", WY_ACTION_REDO);
    });
    copy->on_activate([run_action](const client::ComponentEvent&) {
      run_action("copy", "复制", WY_ACTION_COPY);
    });
    cut->on_activate(
        [run_action](const client::ComponentEvent&) { run_action("cut", "剪切", WY_ACTION_CUT); });
    paste->on_activate([run_action](const client::ComponentEvent&) {
      run_action("paste", "粘贴", WY_ACTION_PASTE);
    });
    probe_area_focus_ = focus_button;
    probe_area_clear_ = clear_button;
    probe_area_fill_ = fill_button;
    probe_area_read_only_ = read_only;
    probe_area_disabled_ = disabled;
    probe_area_secure_ = secure;
    probe_area_max_ = max_toggle;
    probe_area_size_small_ = size_small;
    probe_area_size_medium_ = size_medium;
    probe_area_size_large_ = size_large;
    probe_area_undo_ = undo;
    probe_area_redo_ = redo;
    probe_area_copy_ = copy;
    probe_area_cut_ = cut;
    probe_area_paste_ = paste;
    probe_area_status_ = status;
    KeepClientSubscription(editor->component().on_focus([render](const client::FocusEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      render();
    }));
    KeepClientSubscription(editor->component().on_key([render](const client::KeyInputEvent& event) {
      if (event.capture_phase() || !event.raw_input() || event.repeat ||
          event.event_id != WY_COMPONENT_EVENT_KEY_DOWN) {
        return;
      }
      render();
    }));
    page_tick_refreshers_.push_back([render]() { render(); });
    RegisterProbeAction("wenyi::ui::TextArea", focus_button, [this, editor, status]() {
      return editor->is_focused() &&
             status->text().find(T("focused: ", "已聚焦：")) != std::string::npos;
    });
    render();
  }

  void BuildTermDemo(ui::Element& area) {
    auto* term = Keep<ui::Term>(area, client::Style{}.width(320.0f).height(128.0f));
    term->cell_size(8.0, 16.0);
    auto* status = KeepBlockText(area, T("Terminal: idle", "终端：空闲"), ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* write_button = Keep<ui::Button>(*row, T("Write", "写入"));
    auto* reset_button = Keep<ui::Button>(*row, T("Reset", "重置"));
    auto render = [this, term, status]() {
      const auto row_text = term->row_text(0);
      const std::string line = row_text.ok() ? row_text.value() : std::string();
      SetTextIfChanged(status, std::string(T("Terminal: ", "终端：")) +
                                   (line.empty() ? T("idle", "空闲") : line) +
                                   T(" | cols: ", " | 列：") + std::to_string(term->columns()) +
                                   T(" rows: ", " 行：") + std::to_string(term->rows()));
    };
    write_button->on_activate([this, term, render](const client::ComponentEvent&) {
      term->write("hello\r\n");
      render();
    });
    reset_button->on_activate([this, term, render](const client::ComponentEvent&) {
      term->reset();
      render();
    });
    RegisterProbeAction("wenyi::ui::Term", write_button, [this, term, status]() {
      const auto row_text = term->row_text(0);
      return row_text.ok() && row_text.value() == "hello" &&
             status->text().find(T("Terminal: ", "终端：")) != std::string::npos;
    });
    render();
  }

  void BuildCanvasDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.clicks.set(0);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    client::Style canvas_style;
    canvas_style.width(360.0f).height(180.0f).flex_shrink(0.0f).border(
        1.0f, client::Color::rgb(0xD9D9D9));
    client::Component canvas_node =
        client::Component::create_canvas(area.ui().context(), area.handle(), canvas_style);
    if (!canvas_node.valid()) {
      status->text(T("Canvas creation failed.", "画布创建失败。"));
      return;
    }
    const wy_component handle = canvas_node.handle();
    page_canvas_nodes_.push_back(std::move(canvas_node));
    auto draw = [this, handle, status, &state]() {
      client::Component node = client::Component::view(root_->ui().context(), handle);
      client::Canvas canvas = client::Canvas::begin(root_->ui().context(), node);
      if (!canvas.ok()) {
        status->text(T("Canvas begin failed.", "画布开始绘制失败。"));
        return;
      }
      const wy_color ink = client::Color::rgb(0x202020).to_wy();
      const wy_color muted = client::Color::rgb(0x767676).to_wy();
      const wy_color soft = client::Color::rgb(0xEFEFEF).to_wy();
      wy_stroke stroke = {};
      stroke.struct_size = sizeof(stroke);
      stroke.width = 2.0f;
      stroke.color = ink;
      stroke.cap = WY_CAP_ROUND;
      stroke.join = WY_JOIN_ROUND;

      canvas.begin_path().rect(wy_rect{12.0f, 12.0f, 110.0f, 56.0f}, 8.0f, 8.0f).fill(soft);
      canvas.begin_path().rect(wy_rect{12.0f, 12.0f, 110.0f, 56.0f}, 8.0f, 8.0f).stroke(stroke);
      canvas.begin_path().circle(190.0f, 40.0f, 24.0f).fill(muted);
      canvas.begin_path()
          .move_to(248.0f, 88.0f)
          .line_to(316.0f, 88.0f)
          .quad_to(334.0f, 56.0f, 310.0f, 26.0f)
          .cubic_to(286.0f, 8.0f, 256.0f, 34.0f, 248.0f, 88.0f)
          .close()
          .stroke(stroke);
      canvas.save();
      canvas.begin_path().rect(wy_rect{12.0f, 88.0f, 130.0f, 72.0f}, 4.0f, 4.0f).clip();
      canvas.translate(70.0f, 124.0f);
      canvas.rotate(0.25f);
      canvas.scale(1.1f, 1.1f);
      canvas.concat_transform(1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
      canvas.begin_path().rect(wy_rect{-48.0f, -16.0f, 96.0f, 32.0f}, 4.0f, 4.0f).fill(muted);
      canvas.restore();
      canvas.begin_path().circle(196.0f, 112.0f, 16.0f).fill(soft);
      canvas.begin_path().circle(196.0f, 112.0f, 16.0f).stroke(stroke);
      if (pattern_texture_ != 0) {
        wy_canvas_draw_image(canvas.native_handle(), pattern_texture_,
                             wy_rect{328.0f, 12.0f, 24.0f, 24.0f}, wy_rect{},
                             client::Color::rgb(0xFFFFFF).to_wy(), WY_IMAGE_NEAREST);
      }
      client::TextStyle text_style;
      text_style.size(14.0f).color(client::Color::rgb(0x202020));
      const std::string label =
          std::string(T("Canvas draw ", "画布绘制 ")) + std::to_string(state.clicks.get() + 1);
      canvas.draw_text(label.c_str(), static_cast<uint32_t>(label.size()), wy_point{160.0f, 156.0f},
                       &text_style.wy());
      canvas.end();
      state.clicks.update([](int value) { return value + 1; });
      SetTextIfChanged(status, std::string(T("Canvas drawn: ", "画布已绘制：")) +
                                   std::to_string(state.clicks.get()) +
                                   T(" | public Canvas: path/shapes/text/transform/clip/texture",
                                     " | 公共 Canvas：路径/形状/文本/变换/裁剪/纹理"));
    };
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* redraw = Keep<ui::Button>(*controls, T("Redraw canvas", "重绘画布"));
    redraw->on_activate([draw](const client::ComponentEvent&) { draw(); });
    probe_canvas_handle_ = handle;
    probe_canvas_redraw_ = redraw;
    probe_canvas_status_ = status;
    draw();
    RegisterProbeAction("wenyi::client::Canvas", redraw, [this, status, &state]() {
      return state.clicks.get() == 2 &&
             status->text().find(T("Canvas drawn: ", "画布已绘制：")) != std::string::npos;
    });
  }

  void BuildCheckboxDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* checkbox = Keep<ui::Checkbox>(area, T("Enable option", "启用选项"), false);
    probe_checkbox_ = checkbox;
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, checkbox, status, &state]() {
      SetTextIfChanged(
          status, std::string(T("Checked: ", "已勾选：")) + TrueFalse(checkbox->checked()) +
                      T(" | indeterminate: ", " | 不确定：") + YesNo(checkbox->indeterminate()) +
                      T(" | disabled: ", " | 已禁用：") + YesNo(checkbox->disabled()) +
                      T(" | size: ", " | 尺寸：") + SizeText(checkbox->size()) +
                      T(" | last: ", " | 最近：") + state.action);
    };
    checkbox->on_change([&state, this, render](bool value) {
      state.checked.set(value);
      state.action = value ? T("checked", "已勾选") : T("unchecked", "已取消");
      render();
    });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(state.checked.subscribe([render](bool) { render(); }));
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* indeterminate =
        Keep<ui::Checkbox>(*controls, T("Indeterminate state", "不确定状态"), false);
    auto* disable =
        Keep<ui::Checkbox>(*controls, T("Disable main checkbox", "禁用主复选框"), false);
    auto* disabled_option = Keep<ui::Checkbox>(*controls, T("Disabled option", "禁用选项"), false);
    indeterminate->width(220.0f);
    disable->width(230.0f);
    disabled_option->width(170.0f);
    disabled_option->disabled(true);
    indeterminate->on_change([checkbox, &state, this, render](bool value) {
      checkbox->indeterminate(value);
      state.action = value ? T("indeterminate", "不确定") : T("determinate", "确定");
      render();
    });
    disable->on_change([checkbox, &state, this, render](bool value) {
      checkbox->disabled(value);
      state.action = value ? T("disabled", "已禁用") : T("enabled", "已启用");
      render();
    });
    auto* size_row = Keep<ui::Row>(area, row_style());
    auto* small = Keep<ui::Checkbox>(*size_row, T("Small option", "小尺寸选项"), false,
                                     ui::ControlSize::kSmall);
    auto* medium = Keep<ui::Checkbox>(*size_row, T("Medium option", "中尺寸选项"), true,
                                      ui::ControlSize::kMedium);
    auto* large = Keep<ui::Checkbox>(*size_row, T("Large option", "大尺寸选项"), false,
                                     ui::ControlSize::kLarge);
    small->width(170.0f);
    medium->width(180.0f);
    large->width(170.0f);
    small->on_change([render](bool) { render(); });
    medium->on_change([render](bool) { render(); });
    large->on_change([render](bool) { render(); });
    probe_checkbox_indeterminate_ = indeterminate;
    probe_checkbox_disable_ = disable;
    probe_checkbox_disabled_option_ = disabled_option;
    probe_checkbox_size_small_ = small;
    probe_checkbox_size_medium_ = medium;
    probe_checkbox_size_large_ = large;
    probe_checkbox_status_ = status;
    RegisterProbeAction("wenyi::ui::Checkbox", checkbox, [this, checkbox, status]() {
      return checkbox->checked() &&
             status->text().find(T("Checked: ", "已勾选：")) != std::string::npos;
    });
    render();
  }

  void BuildRadioDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* first = Keep<ui::Radio>(area, T("Option A", "选项 A"), true, 7);
    auto* second = Keep<ui::Radio>(area, T("Option B", "选项 B"), false, 7);
    auto* third = Keep<ui::Radio>(area, T("Option C", "选项 C"), false, 7);
    auto* disabled = Keep<ui::Radio>(area, T("Option D (disabled)", "选项 D（已禁用）"), false, 7);
    disabled->disabled(true);
    auto* sizes = Keep<ui::Row>(area, row_style());
    auto* small =
        Keep<ui::Radio>(*sizes, T("Small option", "小尺寸选项"), true, 8, ui::ControlSize::kSmall);
    auto* medium = Keep<ui::Radio>(*sizes, T("Medium option", "中尺寸选项"), false, 8,
                                   ui::ControlSize::kMedium);
    auto* large =
        Keep<ui::Radio>(*sizes, T("Large option", "大尺寸选项"), false, 8, ui::ControlSize::kLarge);
    small->width(160.0f);
    medium->width(170.0f);
    large->width(160.0f);
    auto group_selected = [first, second, third, disabled]() {
      if (first->selected()) {
        return std::string("A");
      }
      if (second->selected()) {
        return std::string("B");
      }
      if (third->selected()) {
        return std::string("C");
      }
      if (disabled->selected()) {
        return std::string("D");
      }
      return std::string("-");
    };
    auto size_selected = [this, small, medium, large]() {
      if (small->selected()) {
        return T("small", "小");
      }
      if (medium->selected()) {
        return T("medium", "中");
      }
      if (large->selected()) {
        return T("large", "大");
      }
      return T("none", "无");
    };
    auto render = [this, status, &state, group_selected, size_selected, first, small]() {
      SetTextIfChanged(status, std::string(T("Selected: ", "已选：")) + group_selected() +
                                   T(" | size selected: ", " | 尺寸已选：") + size_selected() +
                                   T(" | group: ", " | 分组：") + std::to_string(first->group()) +
                                   T(" | size: ", " | 尺寸：") + SizeText(small->size()) +
                                   T(" | last: ", " | 最近：") + state.action);
    };
    const auto refresh = [render](int64_t) { render(); };
    first->on_select(refresh);
    second->on_select(refresh);
    third->on_select([this, &state, render](int64_t) {
      state.action = "C";
      render();
    });
    second->on_select([this, &state, render](int64_t) {
      state.action = "B";
      render();
    });
    small->on_select([this, &state, render](int64_t) {
      state.action = T("small", "小");
      render();
    });
    medium->on_select([this, &state, render](int64_t) {
      state.action = T("medium", "中");
      render();
    });
    large->on_select([this, &state, render](int64_t) {
      state.action = T("large", "大");
      render();
    });
    probe_radio_b_ = second;
    probe_radio_disabled_ = disabled;
    probe_radio_size_small_ = small;
    probe_radio_size_medium_ = medium;
    probe_radio_size_large_ = large;
    probe_radio_status_ = status;
    probe_radios_ = {first, second, third, disabled, small, medium, large};
    RegisterProbeAction("wenyi::ui::Radio", second, [this, second, first, status]() {
      return second->selected() && !first->selected() &&
             status->text().find(T("Selected: ", "已选：")) != std::string::npos;
    });
    render();
  }

  void BuildToggleDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* toggle = Keep<ui::Toggle>(area, T("Toggle option", "切换选项"), false);
    probe_toggle_ = toggle;
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, toggle, status, &state]() {
      SetTextIfChanged(status, std::string(T("Toggle: ", "开关：")) + TrueFalse(toggle->checked()) +
                                   T(" | size: ", " | 尺寸：") + SizeText(toggle->size()) +
                                   T(" | disabled: ", " | 已禁用：") + YesNo(toggle->disabled()) +
                                   T(" | last: ", " | 最近：") + state.action);
    };
    toggle->on_change([&state, this, render](bool value) {
      state.checked.set(value);
      state.action = value ? T("on", "开") : T("off", "关");
      render();
    });
    KeepSubscription(ui::bind_checked(*toggle, state.checked));
    KeepSubscription(state.checked.subscribe([render](bool) { render(); }));
    auto* size_row = Keep<ui::Row>(area, row_style());
    auto* small =
        Keep<ui::Toggle>(*size_row, T("Small toggle", "小尺寸开关"), true, ui::ControlSize::kSmall);
    auto* medium = Keep<ui::Toggle>(*size_row, T("Medium toggle", "中尺寸开关"), false,
                                    ui::ControlSize::kMedium);
    auto* large =
        Keep<ui::Toggle>(*size_row, T("Large toggle", "大尺寸开关"), true, ui::ControlSize::kLarge);
    small->width(170.0f);
    medium->width(180.0f);
    large->width(170.0f);
    small->on_change([&state, this, render](bool value) {
      state.action = std::string(T("small ", "小 ")) + (value ? T("on", "开") : T("off", "关"));
      render();
    });
    medium->on_change([&state, this, render](bool value) {
      state.action = std::string(T("medium ", "中 ")) + (value ? T("on", "开") : T("off", "关"));
      render();
    });
    large->on_change([&state, this, render](bool value) {
      state.action = std::string(T("large ", "大 ")) + (value ? T("on", "开") : T("off", "关"));
      render();
    });
    auto* control_row = Keep<ui::Row>(area, row_style());
    auto* disabled = Keep<ui::Toggle>(*control_row, T("Disabled toggle", "禁用开关"), true,
                                      ui::ControlSize::kMedium);
    disabled->width(180.0f);
    disabled->disabled(true);
    auto* disable_control =
        Keep<ui::Checkbox>(*control_row, T("Disable main toggle", "禁用主开关"), false);
    disable_control->width(210.0f);
    disable_control->on_change([toggle, &state, this, render](bool value) {
      toggle->disabled(value);
      state.action = value ? T("disabled", "已禁用") : T("enabled", "已启用");
      render();
    });
    probe_toggle_ = toggle;
    probe_toggle_disabled_ = disabled;
    probe_toggle_disable_control_ = disable_control;
    probe_toggle_small_ = small;
    probe_toggle_medium_ = medium;
    probe_toggle_large_ = large;
    probe_toggle_status_ = status;
    probe_toggles_ = {toggle, small, medium, large, disabled};
    RegisterProbeAction("wenyi::ui::Toggle", toggle, [this, toggle, status]() {
      return toggle->checked() && status->text().find(T("Toggle: ", "开关：")) != std::string::npos;
    });
    render();
  }

  void BuildRangeDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.progress.set(25.0);
    state.action = T("idle", "空闲");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* range = Keep<ui::Range>(area, state.progress.get(), 0.0, 100.0, 5.0);
    probe_range_ = range;
    range->a11y(client::A11yRole::kSlider, T("Value", "数值"));
    auto render = [this, status, range, &state]() {
      SetTextIfChanged(status, std::string(T("Value: ", "值：")) + FormatNumber(range->value(), 2) +
                                   T(" | min: ", " | 最小：") + FormatNumber(range->minimum(), 2) +
                                   T(" | max: ", " | 最大：") + FormatNumber(range->maximum(), 2) +
                                   T(" | step: ", " | 步长：") + FormatNumber(range->step(), 2) +
                                   T(" | size: ", " | 尺寸：") + SizeText(range->size()) +
                                   T(" | disabled: ", " | 已禁用：") + YesNo(range->disabled()) +
                                   T(" | last: ", " | 最近：") + state.action);
    };
    range->on_change([&state, this, render, range](double value) {
      state.progress.set(value);
      summary_progress_ = value / std::max(1.0, range->maximum());
      state.action = T("changed", "已改变");
      render();
    });
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* less = Keep<ui::Button>(*controls, T("Decrease", "减少"));
    auto* more = Keep<ui::Button>(*controls, T("Increase", "增加"));
    auto* set_mid = Keep<ui::Button>(*controls, T("Set midpoint", "设为中点"));
    auto* toggle_bounds = Keep<ui::Button>(*controls, T("Toggle bounds", "切换范围"));
    less->on_activate([range, &state, this, render](const client::ComponentEvent&) {
      range->decrement();
      state.action = T("decrement", "减少");
      render();
    });
    more->on_activate([range, &state, this, render](const client::ComponentEvent&) {
      range->increment();
      state.action = T("increment", "增加");
      render();
    });
    set_mid->on_activate([range, &state, this, render](const client::ComponentEvent&) {
      const double mid = (range->minimum() + range->maximum()) * 0.5;
      state.progress.set(mid);
      range->value(mid);
      summary_progress_ = mid / std::max(1.0, range->maximum());
      state.action = T("midpoint", "中点");
      render();
    });
    toggle_bounds->on_activate([range, &state, this, render](const client::ComponentEvent&) {
      if (range->maximum() > 2.0) {
        range->minimum(0.0).maximum(1.0).step(0.05).value(0.5);
        state.progress.set(0.5);
        summary_progress_ = 0.5;
        state.action = T("range 0..1 step 0.05", "范围 0..1 步长 0.05");
      } else {
        range->minimum(0.0).maximum(100.0).step(5.0).value(50.0);
        state.progress.set(50.0);
        summary_progress_ = 0.5;
        state.action = T("range 0..100 step 5", "范围 0..100 步长 5");
      }
      render();
    });
    auto* option_row = Keep<ui::Row>(area, row_style());
    auto* size_small = Keep<ui::Button>(*option_row, T("Small size", "小尺寸"));
    auto* size_medium = Keep<ui::Button>(*option_row, T("Medium size", "中尺寸"));
    auto* size_large = Keep<ui::Button>(*option_row, T("Large size", "大尺寸"));
    auto* disable = Keep<ui::Checkbox>(*option_row, T("Disable range", "禁用滑块"), false);
    disable->width(180.0f);
    size_small->on_activate([range, &state, this, render](const client::ComponentEvent&) {
      range->size(ui::ControlSize::kSmall);
      state.action = T("small", "小尺寸");
      render();
    });
    size_medium->on_activate([range, &state, this, render](const client::ComponentEvent&) {
      range->size(ui::ControlSize::kMedium);
      state.action = T("medium", "中尺寸");
      render();
    });
    size_large->on_activate([range, &state, this, render](const client::ComponentEvent&) {
      range->size(ui::ControlSize::kLarge);
      state.action = T("large", "大尺寸");
      render();
    });
    disable->on_change([range, &state, this, render](bool value) {
      range->disabled(value);
      state.action = value ? T("disabled", "已禁用") : T("enabled", "已启用");
      render();
    });
    probe_range_decrease_ = less;
    probe_range_increase_ = more;
    probe_range_set_mid_ = set_mid;
    probe_range_size_small_ = size_small;
    probe_range_size_medium_ = size_medium;
    probe_range_size_large_ = size_large;
    probe_range_toggle_bounds_ = toggle_bounds;
    probe_range_disable_ = disable;
    probe_range_status_ = status;
    KeepSubscription(ui::bind_value(*range, state.progress));
    KeepSubscription(state.progress.subscribe([render](double) { render(); }));
    RegisterProbeAction("wenyi::ui::Range", more, [this, range, status]() {
      return range->value() > 25.0 &&
             status->text().find(T("Value: ", "值：")) != std::string::npos;
    });
    render();
  }

  void BuildBadgeDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* badge = Keep<ui::Badge>(*row);
    badge->count(0);
    auto* text_badge = Keep<ui::Badge>(*row, "NEW");
    auto render = [this, status, badge, text_badge, &state]() {
      const auto shown = badge->text();
      const auto text_value = text_badge->text();
      SetTextIfChanged(
          status, std::string(T("Count: ", "计数：")) + std::to_string(badge->count()) +
                      T(" | max: ", " | 最大：") + std::to_string(badge->max_count()) +
                      T(" | shown: ", " | 显示：") + (shown.ok() ? shown.value() : std::string()) +
                      T(" | text badge: ", " | 文本徽标：") +
                      (text_value.ok() ? text_value.value() : std::string()) +
                      T(" | last: ", " | 最近：") + state.action);
    };
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* add = Keep<ui::Button>(*controls, "+1");
    auto* add_ten = Keep<ui::Button>(*controls, "+10");
    auto* max_button = Keep<ui::Button>(*controls, T("Max 99", "上限 99"));
    auto* reset = Keep<ui::Button>(*controls, T("Reset", "重置"));
    auto* clear = Keep<ui::Button>(*controls, T("Clear", "清空"));
    auto* text_button = Keep<ui::Button>(*controls, T("Cycle text badge", "切换文本徽标"));
    add->on_activate([&state, this, render](const client::ComponentEvent&) {
      state.count.update([](int64_t value) { return value + 1; });
      state.action = "+1";
      render();
    });
    add_ten->on_activate([&state, this, render](const client::ComponentEvent&) {
      state.count.update([](int64_t value) { return value + 10; });
      state.action = "+10";
      render();
    });
    max_button->on_activate([&state, badge, this, render](const client::ComponentEvent&) {
      badge->count(state.count.get(), 99);
      state.action = T("max 99", "上限 99");
      render();
    });
    reset->on_activate([&state, badge, this, render](const client::ComponentEvent&) {
      state.count.set(0);
      badge->count(0, badge->max_count());
      state.action = T("reset", "重置");
      render();
    });
    clear->on_activate([&state, badge, this, render](const client::ComponentEvent&) {
      badge->clear();
      state.count.set(0);
      state.action = T("clear", "清空");
      render();
    });
    text_button->on_activate([text_badge, &state, this, render](const client::ComponentEvent&) {
      const auto current = text_badge->text();
      text_badge->text(current.ok() && current.value() == "NEW" ? "OK" : "NEW");
      state.action = T("text badge changed", "文本徽标已切换");
      render();
    });
    KeepSubscription(ui::bind_count(*badge, state.count));
    KeepSubscription(state.count.subscribe([render](int64_t) { render(); }));
    probe_badge_ = badge;
    probe_badge_add_ = add;
    probe_badge_max_ = max_button;
    probe_badge_reset_ = reset;
    probe_badge_clear_ = clear;
    probe_badge_text_ = text_button;
    probe_badge_status_ = status;
    RegisterProbeAction("wenyi::ui::Badge", add, [this, badge, status]() {
      return badge->count() == 1 &&
             status->text().find(T("Count: ", "计数：")) != std::string::npos;
    });
    render();
  }

  void BuildProgressBarDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* bar_host =
        Keep<ui::Container>(area, client::Style{}.width(240.0f).height(96.0f).flex_shrink(0.0f));
    auto* progress = Keep<ui::ProgressBar>(*bar_host, state.progress.get());
    KeepProgressBar(progress);
    auto render = [this, status, progress, &state]() {
      SetTextIfChanged(status, std::string(T("Progress: ", "进度：")) +
                                   FormatNumber(progress->progress(), 2) +
                                   T(" | vertical: ", " | 垂直：") + YesNo(progress->vertical()) +
                                   T(" | indeterminate: ", " | 不确定进度：") +
                                   YesNo(progress->indeterminate()) +
                                   T(" | tick: host advances", " | tick：宿主推进") +
                                   T(" | last: ", " | 最近：") + state.action);
    };
    auto* row = Keep<ui::Row>(area, row_style());
    auto* less = Keep<ui::Button>(*row, "-0.1");
    auto* more = Keep<ui::Button>(*row, "+0.1");
    auto* indeterminate = Keep<ui::Checkbox>(*row, T("Indeterminate", "不确定进度"), false);
    auto* vertical = Keep<ui::Checkbox>(*row, T("Vertical layout", "垂直布局"), false);
    indeterminate->width(170.0f);
    vertical->width(160.0f);
    less->on_activate([&state, progress, this, render](const client::ComponentEvent&) {
      const double next = std::max(0.0, progress->progress() - 0.1);
      progress->progress(next);
      state.progress.set(next);
      summary_progress_ = next;
      state.action = "-0.1";
      render();
    });
    more->on_activate([&state, progress, this, render](const client::ComponentEvent&) {
      const double next = std::min(1.0, progress->progress() + 0.1);
      progress->progress(next);
      state.progress.set(next);
      summary_progress_ = next;
      state.action = "+0.1";
      render();
    });
    indeterminate->on_change([progress, &state, this, render](bool value) {
      progress->indeterminate(value);
      state.action = value ? T("indeterminate", "不确定进度") : T("determinate", "确定进度");
      render();
    });
    vertical->on_change([progress, &state, this, render](bool value) {
      progress->vertical(value);
      state.action = value ? T("vertical", "垂直") : T("horizontal", "水平");
      render();
    });
    probe_progress_ = progress;
    probe_progress_less_ = less;
    probe_progress_more_ = more;
    probe_progress_indeterminate_ = indeterminate;
    probe_progress_vertical_ = vertical;
    probe_progress_status_ = status;
    KeepSubscription(ui::bind_progress(*progress, state.progress));
    KeepSubscription(state.progress.subscribe([render](double) { render(); }));
    RegisterProbeAction("wenyi::ui::ProgressBar", more, [this, progress, status]() {
      return progress->progress() > 0.35 &&
             status->text().find(T("Progress: ", "进度：")) != std::string::npos;
    });
    render();
  }

  void BuildSpinnerDemo(ui::Element& area) {
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* spinner = Keep<ui::Spinner>(*row, 28.0f);
    page_spinners_.push_back(spinner);
    auto render = [this, status, spinner]() {
      SetTextIfChanged(status, std::string(T("Spinner size: ", "加载指示器尺寸：")) +
                                   FormatNumber(spinner->size(), 0) + T(" px", " 像素") +
                                   T(" | tick: host advances", " | tick：宿主推进"));
    };
    auto* smaller = Keep<ui::Button>(*row, T("Smaller", "变小"));
    auto* larger = Keep<ui::Button>(*row, T("Larger", "变大"));
    auto* reset = Keep<ui::Button>(*row, T("Reset size", "重置尺寸"));
    smaller->on_activate([spinner, render](const client::ComponentEvent&) {
      spinner->size(std::max(16.0f, spinner->size() - 4.0f));
      render();
    });
    larger->on_activate([spinner, render](const client::ComponentEvent&) {
      spinner->size(std::min(64.0f, spinner->size() + 4.0f));
      render();
    });
    reset->on_activate([spinner, render](const client::ComponentEvent&) {
      spinner->size(28.0f);
      render();
    });
    probe_spinner_ = spinner;
    probe_spinner_smaller_ = smaller;
    probe_spinner_larger_ = larger;
    probe_spinner_status_ = status;
    RegisterProbeAction("wenyi::ui::Spinner", larger, [this, spinner, status]() {
      return spinner->size() > 28.0f &&
             status->text().find(T("Spinner size: ", "加载指示器尺寸：")) != std::string::npos;
    });
    render();
  }

  void BuildListDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* list = Keep<ui::List>(area, 120.0f, 24.0f);
    probe_list_ = list;
    auto model = std::make_shared<DemoListModel>(chinese_);
    list->data_source(model);
    auto render = [this, list, status]() {
      const int64_t selected = list->selected_index();
      const std::string selected_text =
          selected >= 0 ? std::to_string(selected + 1) : std::string(T("none", "无"));
      const auto range = list->visible_range();
      const auto metrics = list->scroll_metrics();
      const auto item_text = list->item_text(selected >= 0 ? selected : 0);
      std::string range_text = "-";
      if (range.ok()) {
        range_text = std::to_string(range.value().first) + ".." +
                     std::to_string(range.value().last) + " (" +
                     std::to_string(range.value().count) + ")";
      }
      std::string metrics_text = "-";
      if (metrics.ok()) {
        metrics_text = FormatNumber(metrics.value().offset, 0) + "/" +
                       FormatNumber(metrics.value().max_offset, 0) +
                       " vp=" + FormatNumber(metrics.value().viewport_extent, 0) +
                       " content=" + FormatNumber(metrics.value().content_extent, 0);
      }
      SetTextIfChanged(
          status,
          std::string(T("Selected: ", "已选：")) + selected_text + T(" | offset: ", " | 偏移：") +
              FormatNumber(list->offset(), 0) + T(" | count: ", " | 数量：") +
              std::to_string(list->item_count()) + T(" | visible: ", " | 可见：") + range_text +
              T(" | materialized: ", " | 已实体化：") + std::to_string(list->materialized_count()) +
              T(" | metrics: ", " | 指标：") + metrics_text + T(" | item: ", " | 条目：") +
              (item_text.ok() ? item_text.value() : std::string("-")));
    };
    (void)list->on_selection_changed([render](const client::ComponentEvent&) { render(); });
    (void)list->on_scrolled([render](const client::ComponentEvent&) { render(); });
    auto* buttons = Keep<ui::Row>(area, row_style());
    auto* down = Keep<ui::Button>(*buttons, T("Scroll down", "向下滚动"));
    auto* top = Keep<ui::Button>(*buttons, T("Back to top", "回到顶部"));
    auto* next = Keep<ui::Button>(*buttons, T("Select next", "选择下一项"));
    auto* notify = Keep<ui::Button>(*buttons, T("Notify data", "通知数据"));
    auto* refresh = Keep<ui::Button>(*buttons, T("Refresh", "刷新"));
    down->on_activate([list, render](const client::ComponentEvent&) {
      list->scroll_by(48.0);
      render();
    });
    top->on_activate([list, render](const client::ComponentEvent&) {
      list->scroll_to(0.0);
      render();
    });
    next->on_activate([list, render](const client::ComponentEvent&) {
      const int64_t count = list->item_count();
      if (count > 0) {
        const int64_t next_index = (list->selected_index() + 1) % count;
        list->select(next_index);
      }
      render();
    });
    notify->on_activate([list, render](const client::ComponentEvent&) {
      list->notify_data();
      render();
    });
    refresh->on_activate([list, render](const client::ComponentEvent&) {
      list->refresh();
      render();
    });
    list->select(0);
    probe_list_down_ = down;
    probe_list_top_ = top;
    probe_list_next_ = next;
    probe_list_notify_ = notify;
    probe_list_refresh_ = refresh;
    probe_list_status_ = status;
    RegisterProbeAction("wenyi::ui::List.select", next, [this, list, status]() {
      return list->selected_index() == 1 &&
             status->text().find(T("Selected: ", "已选：")) != std::string::npos;
    });
    RegisterProbeAction("wenyi::ui::List.scroll", down, [this, list, status]() {
      return list->offset() > 0.0 &&
             status->text().find(T("offset: ", "偏移：")) != std::string::npos;
    });
    RegisterProbeAction("wenyi::ui::List.refresh", refresh, [this, list, status]() {
      return list->item_count() == 24 &&
             status->text().find(T("visible: ", "可见：")) != std::string::npos;
    });

    auto* plain_status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* plain = Keep<ui::List>(area, 72.0f, 24.0f);
    probe_list_plain_ = plain;
    plain->append_item(T("Item A", "条目 A"));
    plain->append_item(T("Item B", "条目 B"));
    plain->append_item(T("Item C", "条目 C"));
    auto render_plain = [this, plain, plain_status, &state]() {
      const auto first = plain->item_text(0);
      std::string shown = "-";
      if (first.ok()) {
        shown = first.value();
      }
      SetTextIfChanged(plain_status, std::string(T("Plain list count: ", "普通列表数量：")) +
                                         std::to_string(plain->item_count()) +
                                         T(" | item 0: ", " | 条目 0：") + shown +
                                         T(" | last: ", " | 最近：") + state.action);
    };
    auto* plain_buttons = Keep<ui::Row>(area, row_style());
    auto* append = Keep<ui::Button>(*plain_buttons, T("Append item", "添加条目"));
    auto* remove = Keep<ui::Button>(*plain_buttons, T("Remove last", "移除末项"));
    auto* update = Keep<ui::Button>(*plain_buttons, T("Update first", "更新首项"));
    auto* clear = Keep<ui::Button>(*plain_buttons, T("Clear items", "清空条目"));
    append->on_activate([plain, &state, this, render_plain](const client::ComponentEvent&) {
      const int64_t next_index = plain->item_count() + 1;
      plain->append_item(std::string(T("Item ", "条目 ")) + std::to_string(next_index));
      state.action = T("append", "添加");
      render_plain();
    });
    remove->on_activate([plain, &state, this, render_plain](const client::ComponentEvent&) {
      const int64_t count = plain->item_count();
      if (count > 0) {
        plain->remove_item(count - 1);
      }
      state.action = T("remove", "移除");
      render_plain();
    });
    update->on_activate([plain, &state, this, render_plain](const client::ComponentEvent&) {
      const std::string updated =
          std::string(T("Updated ", "已更新 ")) + std::to_string(plain->item_count());
      plain->set_item_text(0, updated);
      state.action = T("update", "更新");
      render_plain();
    });
    clear->on_activate([plain, &state, this, render_plain](const client::ComponentEvent&) {
      plain->clear_items();
      state.action = T("clear", "清空");
      render_plain();
    });
    probe_list_plain_add_ = append;
    probe_list_plain_remove_ = remove;
    probe_list_plain_update_ = update;
    probe_list_plain_clear_ = clear;
    probe_list_plain_status_ = plain_status;
    RegisterProbeAction("wenyi::ui::List.append", append, [this, plain, plain_status]() {
      return plain->item_count() == 4 &&
             plain_status->text().find(T("Plain list count: ", "普通列表数量：")) !=
                 std::string::npos;
    });
    RegisterProbeAction("wenyi::ui::List.remove", remove, [this, plain, plain_status]() {
      return plain->item_count() == 3 &&
             plain_status->text().find(T("Plain list count: ", "普通列表数量：")) !=
                 std::string::npos;
    });
    RegisterProbeAction("wenyi::ui::List.update", update, [this, plain, plain_status]() {
      const auto first = plain->item_text(0);
      return first.ok() && first.value().find("3") != std::string::npos &&
             plain_status->text().find(T("item 0: ", "条目 0：")) != std::string::npos;
    });
    RegisterProbeAction("wenyi::ui::List.clear", clear,
                        [plain]() { return plain->item_count() == 0; });
    page_tick_refreshers_.push_back([render]() { render(); });
    page_tick_refreshers_.push_back([render_plain]() { render_plain(); });
    render();
    render_plain();
  }

  void BuildScrollViewDemo(ui::Element& area) {
    ui::ScrollView* scroll = KeepScroll(area, 140.0f);
    probe_scroll_view_ = scroll;
    scroll->viewport().width_percent(100.0f);
    for (int index = 1; index <= 16; ++index) {
      Keep<ui::Text>(scroll->content(),
                     std::string(T("ScrollView row ", "ScrollView 行 ")) + std::to_string(index),
                     ui::TextRole::kBody);
    }
    scroll->sync();
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, scroll, status]() {
      SetTextIfChanged(status, std::string(T("Offset: ", "偏移：")) +
                                   FormatNumber(scroll->offset(), 0) + T(" / max ", " / 最大 ") +
                                   FormatNumber(scroll->maximum(), 0) +
                                   T(" | wheel/thumb drag/buttons", " | 滚轮/拖动拇指/按钮"));
    };
    page_scroll_status_.push_back({scroll, status, false});
    auto* buttons = Keep<ui::Row>(area, row_style());
    auto* down = Keep<ui::Button>(*buttons, T("Scroll down", "向下滚动"));
    auto* top = Keep<ui::Button>(*buttons, T("Back to top", "回到顶部"));
    down->on_activate([scroll, render](const client::ComponentEvent&) {
      scroll->scroll_to(std::min(scroll->maximum(), scroll->offset() + 56.0f));
      scroll->sync();
      render();
    });
    top->on_activate([scroll, render](const client::ComponentEvent&) {
      scroll->scroll_to(0.0f);
      scroll->sync();
      render();
    });
    probe_scroll_view_down_ = down;
    probe_scroll_view_top_ = top;
    RegisterProbeAction("wenyi::ui::ScrollView", down, [this, scroll, status]() {
      return scroll->offset() > 0.0f &&
             status->text().find(T("Offset: ", "偏移：")) != std::string::npos;
    });

    ui::ScrollView* horizontal = KeepScroll(area, 120.0f, true);
    probe_scroll_view_horizontal_ = horizontal;
    horizontal->viewport().width_percent(100.0f);
    horizontal->content().gap(8.0f);
    for (int index = 1; index <= 16; ++index) {
      auto* item = Keep<ui::Text>(
          horizontal->content(),
          std::string(T("ScrollView column ", "ScrollView 列 ")) + std::to_string(index),
          ui::TextRole::kBody);
      item->width(120.0f).height(32.0f).flex_shrink(0.0f);
    }
    horizontal->sync();
    auto* h_status = KeepBlockText(area, "", ui::TextRole::kBody);
    probe_scroll_view_h_status_ = h_status;
    auto render_h = [this, horizontal, h_status]() {
      SetTextIfChanged(
          h_status, std::string(T("Horizontal offset: ", "水平偏移：")) +
                        FormatNumber(horizontal->offset(), 0) + T(" / max ", " / 最大 ") +
                        FormatNumber(horizontal->maximum(), 0) +
                        T(" | horizontal wheel/thumb drag/buttons", " | 水平滚轮/拖动拇指/按钮"));
    };
    page_scroll_status_.push_back({horizontal, h_status, true});
    auto* h_buttons = Keep<ui::Row>(area, row_style());
    auto* right = Keep<ui::Button>(*h_buttons, T("Scroll right", "向右滚动"));
    auto* left = Keep<ui::Button>(*h_buttons, T("Back left", "回到左侧"));
    right->on_activate([horizontal, render_h](const client::ComponentEvent&) {
      horizontal->scroll_to(std::min(horizontal->maximum(), horizontal->offset() + 112.0f));
      horizontal->sync();
      render_h();
    });
    left->on_activate([horizontal, render_h](const client::ComponentEvent&) {
      horizontal->scroll_to(0.0f);
      horizontal->sync();
      render_h();
    });
    probe_scroll_view_h_right_ = right;
    probe_scroll_view_h_left_ = left;
    RegisterProbeAction("wenyi::ui::ScrollView.horizontal", right, [this, horizontal, h_status]() {
      return horizontal->offset() > 0.0f &&
             h_status->text().find(T("Horizontal offset: ", "水平偏移：")) != std::string::npos;
    });
    RegisterProbeAction(
        "wenyi::ui::ScrollView.horizontal.back", left, [this, horizontal, h_status]() {
          return std::fabs(horizontal->offset()) < 0.01f &&
                 h_status->text().find(T("Horizontal offset: ", "水平偏移：")) != std::string::npos;
        });
    render();
    render_h();
  }

  void BuildScrollAreaDemo(ui::Element& area) {
    auto* scroll = Keep<ui::ScrollArea>(area, 140.0f);
    probe_scroll_area_ = scroll;
    auto* focus_row = Keep<ui::Button>(
        *scroll, T("Focusable row (use PageDown/Down keys)", "可聚焦行（使用 PageDown/方向键）"));
    focus_row->tooltip(
        T("Click to focus, then press PageDown or Down", "点击聚焦后按 PageDown 或方向键"));
    ui::Text* last = nullptr;
    for (int index = 1; index <= 16; ++index) {
      last = Keep<ui::Text>(
          *scroll, std::string(T("ScrollArea row ", "ScrollArea 行 ")) + std::to_string(index),
          ui::TextRole::kBody);
      last->height(24.0f);
    }
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, scroll, status]() {
      SetTextIfChanged(status, std::string(T("Offset: ", "偏移：")) +
                                   FormatNumber(scroll->offset(), 0) + T(" / max ", " / 最大 ") +
                                   FormatNumber(scroll->max_offset(), 0) +
                                   T(" | wheel/keys/buttons", " | 滚轮/按键/按钮"));
    };
    page_scroll_area_status_.push_back({scroll, status, false});
    (void)scroll->on_scroll([render](double) { render(); });
    auto* buttons = Keep<ui::Row>(area, row_style());
    auto* down = Keep<ui::Button>(*buttons, T("Scroll down", "向下滚动"));
    auto* top = Keep<ui::Button>(*buttons, T("Back to top", "回到顶部"));
    auto* end = Keep<ui::Button>(*buttons, T("Show last", "显示最后一项"));
    down->on_activate([scroll, render](const client::ComponentEvent&) {
      scroll->scroll_by(48.0);
      render();
    });
    top->on_activate([scroll, render](const client::ComponentEvent&) {
      scroll->scroll_to(0.0);
      render();
    });
    end->on_activate([scroll, last, render](const client::ComponentEvent&) {
      if (last != nullptr) {
        scroll->ensure_visible(*last);
      }
      render();
    });
    probe_scroll_area_down_ = down;
    probe_scroll_area_top_ = top;
    probe_scroll_area_end_ = end;
    probe_scroll_area_status_ = status;
    RegisterProbeAction("wenyi::ui::ScrollArea", down, [this, scroll, status]() {
      return scroll->offset() > 0.0 &&
             status->text().find(T("Offset: ", "偏移：")) != std::string::npos;
    });

    auto* horizontal = Keep<ui::ScrollArea>(area, 72.0f);
    horizontal->vertical(false);
    probe_scroll_area_horizontal_ = horizontal;
    auto* strip = Keep<ui::Row>(*horizontal, client::Style{}
                                                 .display(client::Display::kRow)
                                                 .align_items(client::Align::kCenter)
                                                 .gap(8.0f)
                                                 .width(2040.0f)
                                                 .height(48.0f)
                                                 .flex_shrink(0.0f));
    ui::Text* h_last = nullptr;
    for (int index = 1; index <= 16; ++index) {
      h_last = Keep<ui::Text>(
          *strip, std::string(T("ScrollArea column ", "ScrollArea 列 ")) + std::to_string(index),
          ui::TextRole::kBody);
      h_last->width(120.0f).height(32.0f).flex_shrink(0.0f);
    }
    auto* h_status = KeepBlockText(area, "", ui::TextRole::kBody);
    probe_scroll_area_h_status_ = h_status;
    auto render_h = [this, horizontal, h_status]() {
      SetTextIfChanged(h_status, std::string(T("Horizontal offset: ", "水平偏移：")) +
                                     FormatNumber(horizontal->offset(), 0) +
                                     T(" / max ", " / 最大 ") +
                                     FormatNumber(horizontal->max_offset(), 0) +
                                     T(" | horizontal wheel/buttons", " | 水平滚轮/按钮"));
    };
    page_scroll_area_status_.push_back({horizontal, h_status, true});
    (void)horizontal->on_scroll([render_h](double) { render_h(); });
    auto* h_buttons = Keep<ui::Row>(area, row_style());
    auto* h_right = Keep<ui::Button>(*h_buttons, T("Scroll right", "向右滚动"));
    auto* h_left = Keep<ui::Button>(*h_buttons, T("Back left", "回到左侧"));
    auto* h_end = Keep<ui::Button>(*h_buttons, T("Show last", "显示最后一项"));
    h_right->on_activate([horizontal, render_h](const client::ComponentEvent&) {
      horizontal->scroll_by(160.0);
      render_h();
    });
    h_left->on_activate([horizontal, render_h](const client::ComponentEvent&) {
      horizontal->scroll_to(0.0);
      render_h();
    });
    h_end->on_activate([horizontal, h_last, render_h](const client::ComponentEvent&) {
      if (h_last != nullptr) {
        horizontal->ensure_visible(*h_last);
      }
      render_h();
    });
    probe_scroll_area_h_right_ = h_right;
    probe_scroll_area_h_left_ = h_left;
    probe_scroll_area_h_end_ = h_end;
    RegisterProbeAction(
        "wenyi::ui::ScrollArea.horizontal", h_right, [this, horizontal, h_status]() {
          return horizontal->offset() > 0.0 && !horizontal->vertical() &&
                 h_status->text().find(T("Horizontal offset: ", "水平偏移：")) != std::string::npos;
        });
    RegisterProbeAction(
        "wenyi::ui::ScrollArea.horizontal.back", h_left, [this, horizontal, h_status]() {
          return std::fabs(horizontal->offset()) < 0.01 && !horizontal->vertical() &&
                 h_status->text().find(T("Horizontal offset: ", "水平偏移：")) != std::string::npos;
        });
    RegisterProbeAction("wenyi::ui::ScrollArea.horizontal.last", h_end, [this, horizontal]() {
      return horizontal->offset() > 0.0 && !horizontal->vertical();
    });
    render();
    render_h();
  }

  void BuildScrollBarDemo(ui::Element& area) {
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    row->height(140.0f);
    auto* bar = Keep<ui::ScrollBar>(*row, true, 25.0, 0.0, 100.0);
    probe_scroll_bar_ = bar;
    auto* columns = Keep<ui::Column>(*row, section_style());
    auto* up = Keep<ui::Button>(*columns, T("Increment", "增加"));
    auto* down = Keep<ui::Button>(*columns, T("Decrement", "减少"));
    auto* horizontal = Keep<ui::ScrollBar>(area, false, 40.0, 0.0, 100.0);
    horizontal->width(220.0f);
    probe_scroll_bar_horizontal_ = horizontal;
    auto* h_controls = Keep<ui::Row>(area, row_style());
    auto* h_up = Keep<ui::Button>(*h_controls, T("Horizontal increment", "水平增加"));
    auto* h_down = Keep<ui::Button>(*h_controls, T("Horizontal decrement", "水平减少"));
    auto render = [this, status, bar, horizontal]() {
      SetTextIfChanged(
          status, std::string(T("Vertical: ", "垂直：")) + FormatNumber(bar->value(), 2) + "/" +
                      FormatNumber(bar->minimum(), 0) + ".." + FormatNumber(bar->maximum(), 0) +
                      T(" | dragging: ", " | 拖动中：") + YesNo(bar->dragging()) +
                      T(" | Horizontal: ", " | 水平：") + FormatNumber(horizontal->value(), 2) +
                      "/" + FormatNumber(horizontal->minimum(), 0) + ".." +
                      FormatNumber(horizontal->maximum(), 0) +
                      T(" | horizontal: ", " | 水平方向：") + YesNo(!horizontal->vertical()));
    };
    bar->on_change([render](double) { render(); });
    horizontal->on_change([render](double) { render(); });
    up->on_activate([bar, render](const client::ComponentEvent&) {
      bar->increment();
      render();
    });
    down->on_activate([bar, render](const client::ComponentEvent&) {
      bar->decrement();
      render();
    });
    h_up->on_activate([horizontal, render](const client::ComponentEvent&) {
      horizontal->increment();
      render();
    });
    h_down->on_activate([horizontal, render](const client::ComponentEvent&) {
      horizontal->decrement();
      render();
    });
    probe_scroll_bar_up_ = up;
    probe_scroll_bar_down_ = down;
    probe_scroll_bar_h_up_ = h_up;
    probe_scroll_bar_h_down_ = h_down;
    probe_scroll_bar_status_ = status;
    RegisterProbeAction("wenyi::ui::ScrollBar", up, [this, bar, status]() {
      return bar->value() > 25.0 &&
             status->text().find(T("Vertical: ", "垂直：")) != std::string::npos;
    });
    RegisterProbeAction("wenyi::ui::ScrollBar.horizontal", h_up, [this, horizontal, status]() {
      return horizontal->value() > 40.0 &&
             status->text().find(T("Horizontal: ", "水平：")) != std::string::npos;
    });
    render();
  }

  void BuildTooltipDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("idle", "空闲");
    auto* anchor =
        Keep<ui::Button>(area, T("Anchor button (hover or click)", "锚点按钮（悬停或点击）"));
    auto owned = std::make_unique<ui::Tooltip>(*root_, T("Tooltip text", "提示文本"));
    ui::Tooltip* tooltip = owned.get();
    page_overlays_.push_back(std::move(owned));
    probe_tooltip_ = tooltip;
    tooltip->anchor(*anchor);
    tooltip->delay_ms(300);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, tooltip, status, &state]() {
      const int64_t delay = tooltip->component().get_i64(WY_PROP_DELAY_MS).value_or(0);
      SetTextIfChanged(status, std::string(T("Tooltip open: ", "提示打开：")) +
                                   YesNo(tooltip->open()) + T(" | delay: ", " | 延迟：") +
                                   std::to_string(delay) +
                                   T(" ms | anchor: set | host tick advances hover delay",
                                     " 毫秒 | 锚点：已设置 | 宿主 tick 推进悬停延迟") +
                                   T(" | last: ", " | 最近：") + state.action);
    };
    (void)tooltip->on_shown([&state, this, render](const client::ComponentEvent&) {
      state.action = T("shown", "已显示");
      render();
    });
    (void)tooltip->on_hidden([&state, this, render](const client::ComponentEvent&) {
      state.action = T("hidden", "已隐藏");
      render();
    });
    DemoTooltipBinding binding;
    binding.tooltip = tooltip;
    binding.anchor = anchor;
    binding.refresh = render;
    demo_tooltip_bindings_.push_back(std::move(binding));
    DemoTooltipBinding* binding_ptr = &demo_tooltip_bindings_.back();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* show = Keep<ui::Button>(*row, T("Show tooltip", "显示提示"));
    auto* hide = Keep<ui::Button>(*row, T("Hide tooltip", "隐藏提示"));
    auto* dismiss = Keep<ui::Button>(*row, T("Dismiss tooltip", "关闭提示"));
    auto* delay = Keep<ui::Button>(*row, T("Cycle delay", "切换延迟"));
    anchor->on_activate(
        [tooltip, binding_ptr, &state, this, render](const client::ComponentEvent&) {
          binding_ptr->hover_opened = false;
          state.action = T("anchor clicked", "点击锚点");
          tooltip->show();
          render();
        });
    show->on_activate([tooltip, binding_ptr, &state, this, render](const client::ComponentEvent&) {
      binding_ptr->hover_opened = false;
      state.action = T("show", "显示");
      tooltip->show();
      render();
    });
    hide->on_activate([tooltip, binding_ptr, &state, this, render](const client::ComponentEvent&) {
      binding_ptr->hover_opened = false;
      state.action = T("hide", "隐藏");
      tooltip->hide();
      render();
    });
    dismiss->on_activate(
        [tooltip, binding_ptr, &state, this, render](const client::ComponentEvent&) {
          binding_ptr->hover_opened = false;
          state.action = T("dismiss", "关闭");
          tooltip->dismiss();
          render();
        });
    delay->on_activate([tooltip, &state, this, render](const client::ComponentEvent&) {
      const int64_t current = tooltip->component().get_i64(WY_PROP_DELAY_MS).value_or(0);
      const int64_t next = current == 300 ? 800 : (current == 800 ? 0 : 300);
      tooltip->delay_ms(next);
      state.action = T("delay changed", "延迟已改变");
      render();
    });
    probe_tooltip_anchor_ = anchor;
    probe_tooltip_show_ = show;
    probe_tooltip_hide_ = hide;
    probe_tooltip_dismiss_ = dismiss;
    probe_tooltip_delay_ = delay;
    probe_tooltip_status_ = status;
    RegisterProbeAction("wenyi::ui::Tooltip", show, [this, tooltip, status]() {
      return tooltip->open() &&
             status->text().find(T("Tooltip open: ", "提示打开：")) != std::string::npos;
    });
    render();
  }

  void BuildModalDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("closed", "已关闭");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    probe_modal_status_ = status;
    auto owned = std::make_unique<ui::Modal>(*root_, T("Demo modal", "演示对话框"),
                                             T("A native modal dialog.", "原生模态对话框。"));
    ui::Modal* modal = owned.get();
    page_overlays_.push_back(std::move(owned));
    probe_modal_ = modal;
    modal->modal(true)
        .close_on_escape(true)
        .close_on_backdrop(true)
        .focus_trap(true)
        .confirm_label(T("Confirm", "确认"))
        .cancel_label(T("Cancel", "取消"))
        .close_label(T("Close", "关闭"));
    auto render = [this, modal, status, &state]() {
      SetTextIfChanged(
          status,
          std::string(T("Modal: ", "对话框：")) + state.action + T(" | open: ", " | 已打开：") +
              YesNo(modal->open()) + T(" | escape: ", " | Esc：") +
              YesNo(modal->component().get_bool(WY_PROP_CLOSE_ON_ESCAPE).value_or(false)) +
              T(" | backdrop: ", " | 背景关闭：") +
              YesNo(modal->component().get_bool(WY_PROP_CLOSE_ON_BACKDROP).value_or(false)) +
              T(" | modal: ", " | 模态：") +
              YesNo(modal->component().get_bool(WY_PROP_MODAL).value_or(false)) +
              T(" | focus trap: ", " | 焦点陷阱：") +
              YesNo(modal->component().get_bool(WY_PROP_FOCUS_TRAP).value_or(false)) +
              T(" | use built-in Confirm/Cancel/Close buttons",
                " | 请使用对话框内置确认/取消/关闭按钮"));
    };
    (void)modal->on_confirmed([&state, this, render](const client::ComponentEvent&) {
      state.action = T("confirmed", "已确认");
      render();
    });
    (void)modal->on_canceled([&state, this, render](const client::ComponentEvent&) {
      state.action = T("canceled", "已取消");
      render();
    });
    (void)modal->on_dismissed([&state, this, render](const client::ComponentEvent&) {
      state.action = T("dismissed", "已关闭");
      render();
    });
    (void)modal->on_opened([&state, this, render](const client::ComponentEvent&) {
      state.action = T("opened", "已打开");
      render();
    });
    (void)modal->on_closed([render](const client::ComponentEvent&) { render(); });
    (void)modal->on_shown([render](const client::ComponentEvent&) { render(); });
    (void)modal->on_hidden([render](const client::ComponentEvent&) { render(); });
    auto* row = Keep<ui::Row>(area, row_style());
    auto* open = Keep<ui::Button>(*row, T("Open modal", "打开对话框"));
    modal->return_focus(*open);
    open->on_activate([modal](const client::ComponentEvent&) { modal->open(true); });
    auto* options = Keep<ui::Row>(area, row_style());
    auto* escape = Keep<ui::Checkbox>(*options, T("Close on Escape", "Esc 关闭"), true);
    auto* backdrop = Keep<ui::Checkbox>(*options, T("Close on backdrop", "点击背景关闭"), true);
    auto* modal_flag = Keep<ui::Checkbox>(*options, T("Modal flag", "模态标志"), true);
    auto* focus_trap = Keep<ui::Checkbox>(*options, T("Focus trap", "焦点陷阱"), true);
    escape->width(170.0f);
    backdrop->width(190.0f);
    modal_flag->width(140.0f);
    focus_trap->width(140.0f);
    escape->on_change([modal, render](bool value) {
      modal->close_on_escape(value);
      render();
    });
    backdrop->on_change([modal, render](bool value) {
      modal->close_on_backdrop(value);
      render();
    });
    modal_flag->on_change([modal, render](bool value) {
      modal->modal(value);
      render();
    });
    focus_trap->on_change([modal, render](bool value) {
      modal->focus_trap(value);
      render();
    });
    probe_modal_open_ = open;
    probe_modal_escape_ = escape;
    probe_modal_backdrop_ = backdrop;
    probe_modal_modal_ = modal_flag;
    probe_modal_focus_trap_ = focus_trap;
    RegisterProbeAction("wenyi::ui::Modal", open, [this, modal, status]() {
      return modal->open() && status->text().find(T("open: ", "已打开：")) != std::string::npos;
    });
    render();
  }

  void BuildWindowDemo(ui::Element& area) {
    auto* status = KeepBlockText(area, MultiWindowStatusText(), ui::TextRole::kBody);
    multi_window_status_ = status;
    probe_window_status_ = status;
    auto* row = Keep<ui::Row>(area, row_style());
    auto* open = Keep<ui::Button>(*row, T("Open second window", "打开第二个窗口"));
    auto* close = Keep<ui::Button>(*row, T("Close second window", "关闭第二个窗口"));
    probe_window_open_button_ = open;
    probe_window_close_button_ = close;
    open->on_activate([this](const client::ComponentEvent&) { RequestOpenWindow(); });
    close->on_activate([this](const client::ComponentEvent&) { RequestCloseWindow(); });
    RegisterProbeAction("wenyi::ui::Window", open, [this, status]() {
      return status->text().find(T("Multi-window: ", "多窗口：")) != std::string::npos;
    });
  }

  void BuildNotificationDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("hidden", "已隐藏");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto owned = std::make_unique<ui::Notification>(*root_, T("Notification shown", "通知已显示"));
    ui::Notification* notification = owned.get();
    page_overlays_.push_back(std::move(owned));
    probe_notification_ = notification;
    notification->duration_ms(4000).delay_ms(0).queue_max(4).dismiss_label(T("Dismiss", "关闭"));
    KeepNotification(notification);
    auto render = [this, notification, status, &state]() {
      const int64_t duration = notification->component().get_i64(WY_PROP_DURATION_MS).value_or(0);
      const int64_t delay = notification->component().get_i64(WY_PROP_DELAY_MS).value_or(0);
      const int64_t queue_max = notification->component().get_i64(WY_PROP_QUEUE_MAX).value_or(0);
      SetTextIfChanged(
          status,
          std::string(T("Notification: ", "通知：")) + state.action +
              T(" | open: ", " | 已显示：") + YesNo(notification->open()) +
              T(" | remaining: ", " | 剩余：") + std::to_string(notification->remaining_ms()) +
              T(" ms | queue: ", " 毫秒 | 队列：") + std::to_string(notification->queue_count()) +
              "/" + std::to_string(queue_max) + T(" | duration: ", " | 持续时间：") +
              std::to_string(duration) + T(" ms | delay: ", " 毫秒 | 延迟：") +
              std::to_string(delay) + T(" ms | tick: host advances", " 毫秒 | tick：宿主推进"));
    };
    (void)notification->on_shown([&state, this, render](const client::ComponentEvent&) {
      state.action = T("shown", "已显示");
      render();
    });
    (void)notification->on_hidden([render](const client::ComponentEvent&) { render(); });
    (void)notification->on_dismissed([&state, this, render](const client::ComponentEvent&) {
      state.action = T("dismissed", "已关闭");
      render();
    });
    auto* row = Keep<ui::Row>(area, row_style());
    auto* show = Keep<ui::Button>(*row, T("Show notification", "显示通知"));
    auto* hide = Keep<ui::Button>(*row, T("Hide notification", "隐藏通知"));
    auto* dismiss = Keep<ui::Button>(*row, T("Dismiss notification", "关闭通知"));
    auto* config = Keep<ui::Row>(area, row_style());
    auto* cycle_duration = Keep<ui::Button>(*config, T("Cycle duration", "切换持续时间"));
    auto* cycle_delay = Keep<ui::Button>(*config, T("Cycle delay", "切换延迟"));
    auto* cycle_queue = Keep<ui::Button>(*config, T("Cycle queue max", "切换队列上限"));
    show->on_activate([&state, this, notification, render](const client::ComponentEvent&) {
      state.action = T("shown", "已显示");
      notification->show();
      render();
    });
    hide->on_activate([&state, this, notification, render](const client::ComponentEvent&) {
      state.action = T("hidden", "已隐藏");
      notification->hide();
      render();
    });
    dismiss->on_activate([&state, this, notification, render](const client::ComponentEvent&) {
      state.action = T("dismissed", "已关闭");
      notification->dismiss();
      render();
    });
    cycle_duration->on_activate([&state, this, notification,
                                 render](const client::ComponentEvent&) {
      const int64_t current = notification->component().get_i64(WY_PROP_DURATION_MS).value_or(0);
      const int64_t next = current == 4000 ? 1500 : (current == 1500 ? 8000 : 4000);
      notification->duration_ms(next);
      state.action = T("duration changed", "持续时间已改变");
      render();
    });
    cycle_delay->on_activate([&state, this, notification, render](const client::ComponentEvent&) {
      const int64_t current = notification->component().get_i64(WY_PROP_DELAY_MS).value_or(0);
      const int64_t next = current == 0 ? 300 : (current == 300 ? 1000 : 0);
      notification->delay_ms(next);
      state.action = T("delay changed", "延迟已改变");
      render();
    });
    cycle_queue->on_activate([&state, this, notification, render](const client::ComponentEvent&) {
      const int64_t current = notification->component().get_i64(WY_PROP_QUEUE_MAX).value_or(0);
      const int64_t next = current == 4 ? 1 : (current == 1 ? 8 : 4);
      notification->queue_max(next);
      state.action = T("queue max changed", "队列上限已改变");
      render();
    });
    probe_notification_show_ = show;
    probe_notification_hide_ = hide;
    probe_notification_dismiss_ = dismiss;
    probe_notification_cycle_duration_ = cycle_duration;
    probe_notification_cycle_delay_ = cycle_delay;
    probe_notification_cycle_queue_ = cycle_queue;
    probe_notification_status_ = status;
    page_tick_refreshers_.push_back([render]() { render(); });
    RegisterProbeAction("wenyi::ui::Notification", show, [this, notification, status]() {
      return notification->open() && notification->queue_count() == 1 &&
             status->text().find(T("Notification: ", "通知：")) != std::string::npos;
    });
    render();
  }

  void BuildStateDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = KeepBlockText(area, std::string(T("Value: ", "值：")) + "0", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* plus = Keep<ui::Button>(*row, "+1");
    auto* minus = Keep<ui::Button>(*row, "-1");
    auto* reset = Keep<ui::Button>(*row, T("Reset", "重置"));
    plus->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    minus->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return std::max(0, value - 1); });
      ++summary_clicks_;
    });
    reset->on_activate([&state](const client::ComponentEvent&) { state.clicks.set(0); });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Value: ", "值：")) + std::to_string(value));
    }));
    RegisterProbeAction("wenyi::ui::State", plus, [this, label]() {
      return label->text().find(T("Value: ", "值：")) != std::string::npos &&
             label->text().find("1") != std::string::npos;
    });
  }

  void BuildBindDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label =
        KeepBlockText(area, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(area, T("Increment", "增加"));
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    RegisterProbeAction("wenyi::ui::bind", button,
                        [this, label]() { return label->text().find("1") != std::string::npos; });
  }

  void BuildBindTextDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = KeepBlockText(area, state.name.get(), ui::TextRole::kBody);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* first = Keep<ui::Button>(*row, T("Set alpha", "设为 alpha"));
    auto* second = Keep<ui::Button>(*row, T("Set beta", "设为 beta"));
    first->on_activate([&state](const client::ComponentEvent&) { state.name.set("alpha"); });
    second->on_activate([&state](const client::ComponentEvent&) { state.name.set("beta"); });
    KeepSubscription(ui::bind_text(*label, state.name));
    auto render = [this, label, status]() {
      status->text(std::string(T("Bound text: ", "绑定文本：")) + label->text());
    };
    KeepSubscription(state.name.subscribe([render](const std::string&) { render(); }));
    render();
    RegisterProbeAction("wenyi::ui::bind_text", first, [this, label, status]() {
      return label->text() == "alpha" &&
             status->text().find(T("Bound text: ", "绑定文本：")) != std::string::npos;
    });
  }

  void BuildBindValueDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.notes.set("");
    auto* input = Keep<ui::Input>(area, T("Bound value", "绑定值"));
    auto* area_editor = Keep<ui::TextArea>(area, T("Bound multiline value", "绑定多行值"));
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(area, T("Set from code", "由代码设置"));
    auto render = [this, status, input, area_editor, &state]() {
      const auto input_value = input->value();
      const auto area_value = area_editor->value();
      SetTextIfChanged(status, std::string(T("Input state: ", "输入框状态：")) + state.name.get() +
                                   T(" (widget: ", "（控件：") +
                                   (input_value.ok() ? input_value.value() : std::string()) + ")" +
                                   T(" | TextArea state: ", " | 文本域状态：") + state.notes.get() +
                                   T(" (widget: ", "（控件：") +
                                   (area_value.ok() ? area_value.value() : std::string()) + ")");
    };
    input->on_text_input([&state, this, input, render](const client::TextEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      const auto current = input->value();
      const std::string text = current.ok() ? current.value() : std::string(event.text);
      state.name.set(text);
      summary_name_ = text;
      render();
    });
    area_editor->on_text_input([&state, this, area_editor, render](const client::TextEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      const auto current = area_editor->value();
      const std::string text = current.ok() ? current.value() : std::string(event.text);
      state.notes.set(text);
      render();
    });
    button->on_activate([&state, this, render](const client::ComponentEvent&) {
      state.name.set("wenyi");
      state.notes.set(T("bound notes", "绑定备注"));
      summary_name_ = "wenyi";
      render();
    });
    KeepSubscription(ui::bind_value(*input, state.name));
    KeepSubscription(ui::bind_value(*area_editor, state.notes));
    KeepSubscription(state.name.subscribe([render](const std::string&) { render(); }));
    KeepSubscription(state.notes.subscribe([render](const std::string&) { render(); }));
    probe_bind_value_input_ = input;
    probe_bind_value_area_ = area_editor;
    probe_bind_value_set_ = button;
    probe_bind_value_status_ = status;
    render();
    RegisterProbeAction("wenyi::ui::bind_value", button, [this, input, area_editor, status]() {
      const auto input_value = input->value();
      const auto area_value = area_editor->value();
      return input_value.ok() && input_value.value() == "wenyi" && area_value.ok() &&
             area_value.value() == T("bound notes", "绑定备注") &&
             status->text().find(T("Input state: ", "输入框状态：")) != std::string::npos;
    });
  }

  void BuildBindCheckedDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox =
        Keep<ui::Checkbox>(area, T("Bound checkbox", "绑定复选框"), state.checked.get());
    auto* toggle = Keep<ui::Toggle>(area, T("Bound toggle", "绑定开关"), state.checked.get());
    auto* label = KeepBlockText(area, std::string(T("Checked: ", "已勾选：")) + TrueFalse(false),
                                ui::TextRole::kBody);
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    toggle->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_checked(*toggle, state.checked));
    KeepSubscription(state.checked.subscribe([this, label, checkbox, toggle](bool value) {
      label->text(std::string(T("Checked: ", "已勾选：")) + TrueFalse(value));
      (void)checkbox;
      (void)toggle;
    }));
    RegisterProbeAction("wenyi::ui::bind_checked", checkbox, [this, checkbox, toggle, label]() {
      return checkbox->checked() && toggle->checked() &&
             label->text().find(TrueFalse(true)) != std::string::npos;
    });
  }

  void BuildBindSelectedDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = KeepBlockText(area, std::string(T("Selected: ", "已选：")) + TrueFalse(false),
                                ui::TextRole::kBody);
    auto* first = Keep<ui::Radio>(area, T("Selected option", "选择选项"), state.selected.get(), 21);
    first->on_select([&state](int64_t) { state.selected.set(true); });
    auto* button = Keep<ui::Button>(area, T("Toggle selection", "切换选择"));
    button->on_activate([&state](const client::ComponentEvent&) {
      state.selected.update([](bool value) { return !value; });
    });
    KeepSubscription(ui::bind_selected(*first, state.selected));
    KeepSubscription(state.selected.subscribe([this, label](bool value) {
      label->text(std::string(T("Selected: ", "已选：")) + TrueFalse(value));
    }));
    RegisterProbeAction("wenyi::ui::bind_selected", button, [this, first, label]() {
      return first->selected() && label->text().find(TrueFalse(true)) != std::string::npos;
    });
  }

  void BuildBindProgressDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* progress = Keep<ui::ProgressBar>(area, state.progress.get());
    auto* range = Keep<ui::Range>(area, state.progress.get(), 0.0, 1.0, 0.01);
    auto* label = KeepBlockText(
        area, std::string(T("Value: ", "值：")) + FormatNumber(state.progress.get(), 2),
        ui::TextRole::kBody);
    auto* set_button = Keep<ui::Button>(area, T("Set 0.75", "设为 0.75"));
    range->on_change([&state, this](double value) {
      state.progress.set(value);
      summary_progress_ = value;
    });
    set_button->on_activate([&state, this](const client::ComponentEvent&) {
      state.progress.set(0.75);
      summary_progress_ = 0.75;
    });
    KeepSubscription(ui::bind_progress(*progress, state.progress));
    KeepSubscription(ui::bind_value(*range, state.progress));
    KeepSubscription(state.progress.subscribe([this, label](double value) {
      label->text(std::string(T("Value: ", "值：")) + FormatNumber(value, 2));
    }));
    RegisterProbeAction("wenyi::ui::bind_progress", set_button, [this, progress, label]() {
      return progress->progress() > 0.7 && label->text().find("0.75") != std::string::npos;
    });
  }

  void BuildBindCountDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* badge = Keep<ui::Badge>(*row);
    badge->count(0);
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Count: ", "计数：")) + "0", ui::TextRole::kBody);
    auto* add = Keep<ui::Button>(*row, "+1");
    auto* reset = Keep<ui::Button>(*row, T("Reset", "重置"));
    add->on_activate([&state](const client::ComponentEvent&) {
      state.count.update([](int64_t value) { return value + 1; });
    });
    reset->on_activate([&state](const client::ComponentEvent&) { state.count.set(0); });
    KeepSubscription(ui::bind_count(*badge, state.count));
    KeepSubscription(state.count.subscribe([this, label](int64_t value) {
      label->text(std::string(T("Count: ", "计数：")) + std::to_string(value));
    }));
    RegisterProbeAction("wenyi::ui::bind_count", add, [this, badge, label]() {
      return badge->count() == 1 && label->text().find("1") != std::string::npos;
    });
  }

  void BuildBindEnabledDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, T("Target enabled", "启用目标"), state.checked.get());
    auto* button = Keep<ui::Button>(area, T("Controlled button", "受控按钮"));
    auto* label =
        KeepBlockText(area, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, button, status]() {
      status->text(std::string(T("Controlled button enabled: ", "受控按钮已启用：")) +
                   YesNo(button->is_enabled()));
    };
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_enabled(*button, state.checked));
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    KeepSubscription(state.checked.subscribe([render](bool) { render(); }));
    render();
    RegisterProbeAction("wenyi::ui::bind_enabled", checkbox, [this, button, status]() {
      return button->is_enabled() &&
             status->text().find(T("Controlled button enabled: ", "受控按钮已启用：")) !=
                 std::string::npos;
    });
  }

  void BuildBindVisibleDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.checked.set(true);
    auto* checkbox = Keep<ui::Checkbox>(area, T("Target visible", "显示目标"), state.checked.get());
    auto* label = KeepBlockText(area, T("Controlled text", "受控文本"), ui::TextRole::kBody);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, label, status]() {
      status->text(std::string(T("Controlled text visible: ", "受控文本可见：")) +
                   YesNo(label->is_visible()));
    };
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_visible(*label, state.checked));
    KeepSubscription(state.checked.subscribe([render](bool) { render(); }));
    render();
    RegisterProbeAction("wenyi::ui::bind_visible", checkbox, [this, label, status]() {
      return !label->is_visible() && status->text().find(T("Controlled text visible: ",
                                                           "受控文本可见：")) != std::string::npos;
    });
  }

  void BuildAppSupportsDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    const auto status_text = [this]() {
      return std::string(T("Store feature supported: ", "Store 特性支持：")) +
             T(wy_app_supports(WY_APP_FEATURE_STORE) != 0 ? "yes" : "no",
               wy_app_supports(WY_APP_FEATURE_STORE) != 0 ? "是" : "否");
    };
    auto* label = Keep<ui::Text>(*row, status_text(), ui::TextRole::kBody);
    auto* probe = Keep<ui::Button>(*row, T("Check runtime feature", "检查运行时特性"));
    probe->on_activate([&state, label, status_text, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      label->text(status_text() + T(" | checks: ", " | 检查：") +
                  std::to_string(state.clicks.get()));
    });
    RegisterProbeAction("wy_app_supports", probe, [&state, this, label]() {
      return state.clicks.get() == 1 &&
             label->text().find(T("checks: ", "检查：")) != std::string::npos;
    });
  }

  void BuildDiagnosticsSchemaVersionDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    const auto schema_text = [this]() {
      return std::string(T("Diagnostics schema: ", "诊断架构版本：")) +
             std::to_string(wy_diagnostics_schema_version());
    };
    auto* label = Keep<ui::Text>(*row, schema_text(), ui::TextRole::kBody);
    auto* probe = Keep<ui::Button>(*row, T("Read diagnostics schema", "读取诊断架构版本"));
    probe->on_activate([&state, label, schema_text, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      label->text(schema_text() + T(" | checks: ", " | 检查：") +
                  std::to_string(state.clicks.get()));
    });
    RegisterProbeAction("wy_diagnostics_schema_version", probe, [&state, this, label]() {
      return state.clicks.get() == 1 &&
             label->text().find(T("checks: ", "检查：")) != std::string::npos;
    });
  }

  ui::Element* root_ = nullptr;
  ui::Window* window_ = nullptr;
  ui::Application* app_ = nullptr;
  std::unique_ptr<ui::Column> shell_;
  std::unique_ptr<ui::Row> nav_bar_;
  std::unique_ptr<ui::Text> nav_title_;
  std::unique_ptr<ui::Spacer> nav_spacer_;
  std::unique_ptr<ui::Button> language_button_;
  std::unique_ptr<ui::IconButton> github_button_;
  std::unique_ptr<ui::Divider> nav_divider_;
  std::unique_ptr<ui::Row> row_;
  std::unique_ptr<ui::ScrollView> sidebar_scroll_;
  std::vector<std::unique_ptr<ui::Element>> sidebar_elements_;
  std::unique_ptr<ui::Divider> split_;
  std::unique_ptr<ui::ScrollView> detail_scroll_;
  std::unique_ptr<ui::Column> page_mount_;

  std::vector<std::unique_ptr<ui::Element>> page_elements_;
  std::vector<std::unique_ptr<ui::Element>> page_overlays_;
  std::vector<std::unique_ptr<ui::ScrollView>> page_scroll_views_;
  std::vector<ScrollViewStatusEntry> page_scroll_status_;
  std::vector<ScrollAreaStatusEntry> page_scroll_area_status_;
  std::vector<std::unique_ptr<DemoState>> page_demo_states_;
  std::vector<ui::Spinner*> page_spinners_;
  std::vector<ui::ProgressBar*> page_progress_bars_;
  std::vector<ui::Notification*> page_notifications_;
  std::vector<ui::Subscription> page_subscriptions_;
  std::vector<client::Subscription> page_client_subscriptions_;

  void ClearDemoProbePointers() {
    probe_input_ = nullptr;
    probe_text_area_ = nullptr;
    probe_button_ = nullptr;
    probe_button_state_ = nullptr;
    probe_button_disable_ = nullptr;
    probe_button_focus_ = nullptr;
    probe_button_status_ = nullptr;
    probe_buttons_.clear();
    probe_icon_glyph_ = nullptr;
    probe_icon_texture_ = nullptr;
    probe_icon_focus_target_ = nullptr;
    probe_icon_focus_ = nullptr;
    probe_icon_disable_ = nullptr;
    probe_icon_status_ = nullptr;
    probe_icon_buttons_.clear();
    probe_text_status_ = nullptr;
    probe_input_focus_ = nullptr;
    probe_input_clear_ = nullptr;
    probe_input_read_only_ = nullptr;
    probe_input_disabled_ = nullptr;
    probe_input_secure_ = nullptr;
    probe_input_max_ = nullptr;
    probe_input_size_small_ = nullptr;
    probe_input_size_medium_ = nullptr;
    probe_input_size_large_ = nullptr;
    probe_input_undo_ = nullptr;
    probe_input_redo_ = nullptr;
    probe_input_copy_ = nullptr;
    probe_input_cut_ = nullptr;
    probe_input_paste_ = nullptr;
    probe_input_status_ = nullptr;
    probe_input_ime_status_ = nullptr;
    probe_area_focus_ = nullptr;
    probe_area_clear_ = nullptr;
    probe_area_fill_ = nullptr;
    probe_area_read_only_ = nullptr;
    probe_area_disabled_ = nullptr;
    probe_area_secure_ = nullptr;
    probe_area_max_ = nullptr;
    probe_area_size_small_ = nullptr;
    probe_area_size_medium_ = nullptr;
    probe_area_size_large_ = nullptr;
    probe_area_undo_ = nullptr;
    probe_area_redo_ = nullptr;
    probe_area_copy_ = nullptr;
    probe_area_cut_ = nullptr;
    probe_area_paste_ = nullptr;
    probe_area_status_ = nullptr;
    probe_checkbox_ = nullptr;
    probe_checkbox_indeterminate_ = nullptr;
    probe_checkbox_disable_ = nullptr;
    probe_checkbox_disabled_option_ = nullptr;
    probe_checkbox_size_small_ = nullptr;
    probe_checkbox_size_medium_ = nullptr;
    probe_checkbox_size_large_ = nullptr;
    probe_checkbox_status_ = nullptr;
    probe_radio_b_ = nullptr;
    probe_radio_disabled_ = nullptr;
    probe_radio_size_small_ = nullptr;
    probe_radio_size_medium_ = nullptr;
    probe_radio_size_large_ = nullptr;
    probe_radio_status_ = nullptr;
    probe_radios_.clear();
    probe_toggle_ = nullptr;
    probe_toggle_disabled_ = nullptr;
    probe_toggle_disable_control_ = nullptr;
    probe_toggle_small_ = nullptr;
    probe_toggle_medium_ = nullptr;
    probe_toggle_large_ = nullptr;
    probe_toggle_status_ = nullptr;
    probe_toggles_.clear();
    probe_range_ = nullptr;
    probe_range_decrease_ = nullptr;
    probe_range_increase_ = nullptr;
    probe_range_set_mid_ = nullptr;
    probe_range_size_small_ = nullptr;
    probe_range_size_medium_ = nullptr;
    probe_range_size_large_ = nullptr;
    probe_range_toggle_bounds_ = nullptr;
    probe_range_disable_ = nullptr;
    probe_range_status_ = nullptr;
    probe_badge_ = nullptr;
    probe_badge_add_ = nullptr;
    probe_badge_max_ = nullptr;
    probe_badge_reset_ = nullptr;
    probe_badge_clear_ = nullptr;
    probe_badge_text_ = nullptr;
    probe_badge_status_ = nullptr;
    probe_progress_ = nullptr;
    probe_progress_less_ = nullptr;
    probe_progress_more_ = nullptr;
    probe_progress_indeterminate_ = nullptr;
    probe_progress_vertical_ = nullptr;
    probe_progress_status_ = nullptr;
    probe_spinner_ = nullptr;
    probe_spinner_smaller_ = nullptr;
    probe_spinner_larger_ = nullptr;
    probe_spinner_status_ = nullptr;
    probe_list_ = nullptr;
    probe_list_plain_ = nullptr;
    probe_list_plain_add_ = nullptr;
    probe_list_plain_remove_ = nullptr;
    probe_list_plain_update_ = nullptr;
    probe_list_plain_clear_ = nullptr;
    probe_list_down_ = nullptr;
    probe_list_top_ = nullptr;
    probe_list_next_ = nullptr;
    probe_list_notify_ = nullptr;
    probe_list_refresh_ = nullptr;
    probe_list_status_ = nullptr;
    probe_list_plain_status_ = nullptr;
    probe_scroll_view_ = nullptr;
    probe_scroll_view_down_ = nullptr;
    probe_scroll_view_top_ = nullptr;
    probe_scroll_view_horizontal_ = nullptr;
    probe_scroll_view_h_right_ = nullptr;
    probe_scroll_view_h_left_ = nullptr;
    probe_scroll_view_h_status_ = nullptr;
    probe_scroll_area_ = nullptr;
    probe_scroll_area_down_ = nullptr;
    probe_scroll_area_top_ = nullptr;
    probe_scroll_area_end_ = nullptr;
    probe_scroll_area_status_ = nullptr;
    probe_scroll_area_horizontal_ = nullptr;
    probe_scroll_area_h_right_ = nullptr;
    probe_scroll_area_h_left_ = nullptr;
    probe_scroll_area_h_end_ = nullptr;
    probe_scroll_area_h_status_ = nullptr;
    probe_scroll_bar_ = nullptr;
    probe_scroll_bar_horizontal_ = nullptr;
    probe_scroll_bar_up_ = nullptr;
    probe_scroll_bar_down_ = nullptr;
    probe_scroll_bar_h_up_ = nullptr;
    probe_scroll_bar_h_down_ = nullptr;
    probe_scroll_bar_status_ = nullptr;
    probe_tooltip_ = nullptr;
    probe_tooltip_anchor_ = nullptr;
    probe_tooltip_show_ = nullptr;
    probe_tooltip_hide_ = nullptr;
    probe_tooltip_dismiss_ = nullptr;
    probe_tooltip_delay_ = nullptr;
    probe_tooltip_status_ = nullptr;
    probe_modal_ = nullptr;
    probe_modal_status_ = nullptr;
    probe_modal_open_ = nullptr;
    probe_modal_escape_ = nullptr;
    probe_modal_backdrop_ = nullptr;
    probe_modal_modal_ = nullptr;
    probe_modal_focus_trap_ = nullptr;
    probe_notification_ = nullptr;
    probe_notification_show_ = nullptr;
    probe_notification_hide_ = nullptr;
    probe_notification_dismiss_ = nullptr;
    probe_notification_cycle_duration_ = nullptr;
    probe_notification_cycle_delay_ = nullptr;
    probe_notification_cycle_queue_ = nullptr;
    probe_notification_status_ = nullptr;
    probe_window_open_button_ = nullptr;
    probe_window_close_button_ = nullptr;
    probe_window_status_ = nullptr;
    multi_window_status_ = nullptr;
    probe_focus_scope_ = nullptr;
    probe_focus_first_ = nullptr;
    probe_focus_last_ = nullptr;
    probe_focus_item_first_ = nullptr;
    probe_focus_item_second_ = nullptr;
    probe_focus_trap_ = nullptr;
    probe_focus_activate_ = nullptr;
    probe_focus_deactivate_ = nullptr;
    probe_focus_reset_ = nullptr;
    probe_focus_status_ = nullptr;
    probe_overlay_ = nullptr;
    probe_overlay_stage_ = nullptr;
    probe_overlay_toggle_ = nullptr;
    probe_overlay_close_ = nullptr;
    probe_overlay_button_ = nullptr;
    probe_overlay_status_ = nullptr;
    probe_canvas_handle_ = 0;
    probe_canvas_redraw_ = nullptr;
    probe_canvas_status_ = nullptr;
    probe_bind_value_input_ = nullptr;
    probe_bind_value_area_ = nullptr;
    probe_bind_value_set_ = nullptr;
    probe_bind_value_status_ = nullptr;
  }

  ui::Input* probe_input_ = nullptr;
  ui::TextArea* probe_text_area_ = nullptr;
  ui::Button* probe_button_ = nullptr;
  DemoState* probe_button_state_ = nullptr;
  ui::Checkbox* probe_button_disable_ = nullptr;
  ui::Button* probe_button_focus_ = nullptr;
  ui::Text* probe_button_status_ = nullptr;
  std::vector<ui::Button*> probe_buttons_;
  ui::IconButton* probe_icon_glyph_ = nullptr;
  ui::IconButton* probe_icon_texture_ = nullptr;
  ui::IconButton* probe_icon_focus_target_ = nullptr;
  ui::Button* probe_icon_focus_ = nullptr;
  ui::Checkbox* probe_icon_disable_ = nullptr;
  ui::Text* probe_icon_status_ = nullptr;
  std::vector<ui::IconButton*> probe_icon_buttons_;
  ui::Text* probe_text_status_ = nullptr;
  ui::Button* probe_input_focus_ = nullptr;
  ui::Button* probe_input_clear_ = nullptr;
  ui::Checkbox* probe_input_read_only_ = nullptr;
  ui::Checkbox* probe_input_disabled_ = nullptr;
  ui::Checkbox* probe_input_secure_ = nullptr;
  ui::Checkbox* probe_input_max_ = nullptr;
  ui::Button* probe_input_size_small_ = nullptr;
  ui::Button* probe_input_size_medium_ = nullptr;
  ui::Button* probe_input_size_large_ = nullptr;
  ui::Button* probe_input_undo_ = nullptr;
  ui::Button* probe_input_redo_ = nullptr;
  ui::Button* probe_input_copy_ = nullptr;
  ui::Button* probe_input_cut_ = nullptr;
  ui::Button* probe_input_paste_ = nullptr;
  ui::Text* probe_input_status_ = nullptr;
  ui::Text* probe_input_ime_status_ = nullptr;
  ui::Button* probe_area_focus_ = nullptr;
  ui::Button* probe_area_clear_ = nullptr;
  ui::Button* probe_area_fill_ = nullptr;
  ui::Checkbox* probe_area_read_only_ = nullptr;
  ui::Checkbox* probe_area_disabled_ = nullptr;
  ui::Checkbox* probe_area_secure_ = nullptr;
  ui::Checkbox* probe_area_max_ = nullptr;
  ui::Button* probe_area_size_small_ = nullptr;
  ui::Button* probe_area_size_medium_ = nullptr;
  ui::Button* probe_area_size_large_ = nullptr;
  ui::Button* probe_area_undo_ = nullptr;
  ui::Button* probe_area_redo_ = nullptr;
  ui::Button* probe_area_copy_ = nullptr;
  ui::Button* probe_area_cut_ = nullptr;
  ui::Button* probe_area_paste_ = nullptr;
  ui::Text* probe_area_status_ = nullptr;
  ui::Checkbox* probe_checkbox_ = nullptr;
  ui::Checkbox* probe_checkbox_indeterminate_ = nullptr;
  ui::Checkbox* probe_checkbox_disable_ = nullptr;
  ui::Checkbox* probe_checkbox_disabled_option_ = nullptr;
  ui::Checkbox* probe_checkbox_size_small_ = nullptr;
  ui::Checkbox* probe_checkbox_size_medium_ = nullptr;
  ui::Checkbox* probe_checkbox_size_large_ = nullptr;
  ui::Text* probe_checkbox_status_ = nullptr;
  ui::Radio* probe_radio_b_ = nullptr;
  ui::Radio* probe_radio_disabled_ = nullptr;
  ui::Radio* probe_radio_size_small_ = nullptr;
  ui::Radio* probe_radio_size_medium_ = nullptr;
  ui::Radio* probe_radio_size_large_ = nullptr;
  ui::Text* probe_radio_status_ = nullptr;
  std::vector<ui::Radio*> probe_radios_;
  ui::Toggle* probe_toggle_ = nullptr;
  ui::Toggle* probe_toggle_disabled_ = nullptr;
  ui::Checkbox* probe_toggle_disable_control_ = nullptr;
  ui::Toggle* probe_toggle_small_ = nullptr;
  ui::Toggle* probe_toggle_medium_ = nullptr;
  ui::Toggle* probe_toggle_large_ = nullptr;
  ui::Text* probe_toggle_status_ = nullptr;
  std::vector<ui::Toggle*> probe_toggles_;
  ui::Range* probe_range_ = nullptr;
  ui::Button* probe_range_decrease_ = nullptr;
  ui::Button* probe_range_increase_ = nullptr;
  ui::Button* probe_range_set_mid_ = nullptr;
  ui::Button* probe_range_size_small_ = nullptr;
  ui::Button* probe_range_size_medium_ = nullptr;
  ui::Button* probe_range_size_large_ = nullptr;
  ui::Button* probe_range_toggle_bounds_ = nullptr;
  ui::Checkbox* probe_range_disable_ = nullptr;
  ui::Text* probe_range_status_ = nullptr;
  ui::Badge* probe_badge_ = nullptr;
  ui::Button* probe_badge_add_ = nullptr;
  ui::Button* probe_badge_max_ = nullptr;
  ui::Button* probe_badge_reset_ = nullptr;
  ui::Button* probe_badge_clear_ = nullptr;
  ui::Button* probe_badge_text_ = nullptr;
  ui::Text* probe_badge_status_ = nullptr;
  ui::ProgressBar* probe_progress_ = nullptr;
  ui::Button* probe_progress_less_ = nullptr;
  ui::Button* probe_progress_more_ = nullptr;
  ui::Checkbox* probe_progress_indeterminate_ = nullptr;
  ui::Checkbox* probe_progress_vertical_ = nullptr;
  ui::Text* probe_progress_status_ = nullptr;
  ui::Spinner* probe_spinner_ = nullptr;
  ui::Button* probe_spinner_smaller_ = nullptr;
  ui::Button* probe_spinner_larger_ = nullptr;
  ui::Text* probe_spinner_status_ = nullptr;
  ui::List* probe_list_ = nullptr;
  ui::List* probe_list_plain_ = nullptr;
  ui::Button* probe_list_plain_add_ = nullptr;
  ui::Button* probe_list_plain_remove_ = nullptr;
  ui::Button* probe_list_plain_update_ = nullptr;
  ui::Button* probe_list_plain_clear_ = nullptr;
  ui::Button* probe_list_down_ = nullptr;
  ui::Button* probe_list_top_ = nullptr;
  ui::Button* probe_list_next_ = nullptr;
  ui::Button* probe_list_notify_ = nullptr;
  ui::Button* probe_list_refresh_ = nullptr;
  ui::Text* probe_list_status_ = nullptr;
  ui::Text* probe_list_plain_status_ = nullptr;
  ui::ScrollView* probe_scroll_view_ = nullptr;
  ui::Button* probe_scroll_view_down_ = nullptr;
  ui::Button* probe_scroll_view_top_ = nullptr;
  ui::ScrollView* probe_scroll_view_horizontal_ = nullptr;
  ui::Button* probe_scroll_view_h_right_ = nullptr;
  ui::Button* probe_scroll_view_h_left_ = nullptr;
  ui::Text* probe_scroll_view_h_status_ = nullptr;
  ui::ScrollArea* probe_scroll_area_ = nullptr;
  ui::Button* probe_scroll_area_down_ = nullptr;
  ui::Button* probe_scroll_area_top_ = nullptr;
  ui::Button* probe_scroll_area_end_ = nullptr;
  ui::Text* probe_scroll_area_status_ = nullptr;
  ui::ScrollArea* probe_scroll_area_horizontal_ = nullptr;
  ui::Button* probe_scroll_area_h_right_ = nullptr;
  ui::Button* probe_scroll_area_h_left_ = nullptr;
  ui::Button* probe_scroll_area_h_end_ = nullptr;
  ui::Text* probe_scroll_area_h_status_ = nullptr;
  ui::ScrollBar* probe_scroll_bar_ = nullptr;
  ui::ScrollBar* probe_scroll_bar_horizontal_ = nullptr;
  ui::Button* probe_scroll_bar_up_ = nullptr;
  ui::Button* probe_scroll_bar_down_ = nullptr;
  ui::Button* probe_scroll_bar_h_up_ = nullptr;
  ui::Button* probe_scroll_bar_h_down_ = nullptr;
  ui::Text* probe_scroll_bar_status_ = nullptr;
  ui::Tooltip* probe_tooltip_ = nullptr;
  ui::Button* probe_tooltip_anchor_ = nullptr;
  ui::Button* probe_tooltip_show_ = nullptr;
  ui::Button* probe_tooltip_hide_ = nullptr;
  ui::Button* probe_tooltip_dismiss_ = nullptr;
  ui::Button* probe_tooltip_delay_ = nullptr;
  ui::Text* probe_tooltip_status_ = nullptr;
  ui::Modal* probe_modal_ = nullptr;
  ui::Text* probe_modal_status_ = nullptr;
  ui::Button* probe_modal_open_ = nullptr;
  ui::Checkbox* probe_modal_escape_ = nullptr;
  ui::Checkbox* probe_modal_backdrop_ = nullptr;
  ui::Checkbox* probe_modal_modal_ = nullptr;
  ui::Checkbox* probe_modal_focus_trap_ = nullptr;
  ui::Notification* probe_notification_ = nullptr;
  ui::Button* probe_notification_show_ = nullptr;
  ui::Button* probe_notification_hide_ = nullptr;
  ui::Button* probe_notification_dismiss_ = nullptr;
  ui::Button* probe_notification_cycle_duration_ = nullptr;
  ui::Button* probe_notification_cycle_delay_ = nullptr;
  ui::Button* probe_notification_cycle_queue_ = nullptr;
  ui::Text* probe_notification_status_ = nullptr;
  ui::Button* probe_window_open_button_ = nullptr;
  ui::Button* probe_window_close_button_ = nullptr;
  ui::Text* probe_window_status_ = nullptr;
  ui::Text* multi_window_status_ = nullptr;
  ui::FocusScope* probe_focus_scope_ = nullptr;
  ui::Button* probe_focus_first_ = nullptr;
  ui::Button* probe_focus_last_ = nullptr;
  ui::Button* probe_focus_item_first_ = nullptr;
  ui::Button* probe_focus_item_second_ = nullptr;
  ui::Checkbox* probe_focus_trap_ = nullptr;
  ui::Button* probe_focus_activate_ = nullptr;
  ui::Button* probe_focus_deactivate_ = nullptr;
  ui::Button* probe_focus_reset_ = nullptr;
  ui::Text* probe_focus_status_ = nullptr;
  ui::Overlay* probe_overlay_ = nullptr;
  ui::Container* probe_overlay_stage_ = nullptr;
  ui::Checkbox* probe_overlay_toggle_ = nullptr;
  ui::Button* probe_overlay_close_ = nullptr;
  ui::Button* probe_overlay_button_ = nullptr;
  ui::Text* probe_overlay_status_ = nullptr;
  wy_component probe_canvas_handle_ = 0;
  ui::Button* probe_canvas_redraw_ = nullptr;
  ui::Text* probe_canvas_status_ = nullptr;
  ui::Input* probe_bind_value_input_ = nullptr;
  ui::TextArea* probe_bind_value_area_ = nullptr;
  ui::Button* probe_bind_value_set_ = nullptr;
  ui::Text* probe_bind_value_status_ = nullptr;

  std::unique_ptr<ui::Window> secondary_window_;
  std::unique_ptr<SecondaryWindowContent> secondary_content_;
  bool secondary_close_requested_ = false;
  std::string multi_window_message_;

  std::vector<DemoProbeAction> probe_actions_;
  std::vector<DemoTooltipBinding> demo_tooltip_bindings_;
  std::vector<std::function<void()>> page_tick_refreshers_;
  std::vector<client::Component> page_canvas_nodes_;
  std::vector<uint64_t> page_key_handlers_;

  wy_context* texture_context_ = nullptr;
  wy_texture github_texture_ = 0;
  wy_context* pattern_texture_context_ = nullptr;
  wy_texture pattern_texture_ = 0;
  bool chinese_ = false;
  bool show_api_reference_ = false;
  bool api_reference_mode_ = false;
  std::string current_category_;
  int summary_clicks_ = 0;
  std::string summary_name_ = "World";
  double summary_progress_ = 0.35;
};

}  // namespace

int main(int argc, char** argv) {
  const Options options = ParseOptions(argc, argv);
  if (options.language != "en" && options.language != "zh") {
    std::fprintf(stderr, "unknown language: %s\n", options.language.c_str());
    return 1;
  }

  const bool headless = options.headless || options.interaction_probe;
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 1180;
  app_options.height = 820;
  app_options.headless = headless;
  app_options.max_fps = 60;
  app_options.content_scale = options.scale;
  app_options.gpu_driver = options.gpu_driver;
  if (options.renderer == "gpu") {
    app_options.renderer = WY_RENDERER_GPU;
  } else if (options.renderer == "software") {
    app_options.renderer = WY_RENDERER_SOFTWARE;
  } else if (options.renderer == "auto") {
    app_options.renderer = WY_RENDERER_AUTO;
  } else {
    std::fprintf(stderr, "unknown renderer: %s\n", options.renderer.c_str());
    return 1;
  }

  auto app = wenyi::ui::Application::create(app_options);
  if (!app) {
    std::fprintf(stderr, "application failed: %s\n", app.error().message.c_str());
    return 1;
  }

  ui::WindowOptions window_options;
  window_options.native.title = "wenyi Capability Showcase";
  window_options.native.width = 1180;
  window_options.native.height = 820;
  window_options.native.hidden = headless;

  auto window = app->create_window(window_options);
  if (!window) {
    std::fprintf(stderr, "window failed: %s\n", window.error().message.c_str());
    return 2;
  }

  auto root = window->root();
  ApiBrowser browser(root, &window.value(), &app.value());
  if (options.language == "zh") {
    browser.toggle_language();
  }
  if (!options.category.empty()) {
    browser.open_category(options.category);
  }
  if (options.api_reference) {
    browser.set_api_reference_mode(true);
  }
  if (options.interaction_probe) {
    if (!browser.interaction_probe() || !window->ui().ok()) {
      if (!window->ui().ok()) {
        std::fprintf(stderr, "ui failure: %s (%s)\n", window->ui().failure_message().c_str(),
                     window->ui().failure_operation().c_str());
      }
      std::fprintf(stderr, "interaction probe failed\n");
      return 8;
    }
    std::printf("interaction probe: ok\n");
    return 0;
  }
  if (options.multi_window_probe && headless) {
    std::fprintf(stderr, "multi-window probe requires a visible window; run without --headless\n");
    return 9;
  }

  ui::RunOptions run;
  run.max_frames = options.frames > 0 ? options.frames : (options.headless ? 3 : 0);
  run.max_seconds = options.seconds;
  run.present = !options.headless;
  if (options.multi_window_probe) {
    if (run.max_frames == 0) {
      run.max_frames = 24;
    }
    if (run.max_seconds == 0.0) {
      run.max_seconds = 10.0;
    }
  }
  bool scroll_probe_done = false;
  bool scroll_probe_failed = false;
  int scroll_probe_frames = 0;
  bool multi_window_probe_done = false;
  bool multi_window_probe_failed = false;
  bool multi_window_probe_close_button = false;
  int multi_window_probe_frame = 0;
  int multi_window_probe_secondary_width = 0;
  int multi_window_probe_secondary_height = 0;
  run.on_frame = [&](double dt) {
    if (options.multi_window_probe && !multi_window_probe_done) {
      const auto secondary_ready = [&]() -> bool {
        ui::Window* secondary = browser.secondary_window();
        if (secondary == nullptr || !secondary->valid() || secondary->headless() ||
            !secondary->native().valid()) {
          return false;
        }
        const auto metrics = secondary->native().metrics();
        if (!metrics.ok() || metrics.value().pixel_width <= 0 ||
            metrics.value().pixel_height <= 0) {
          return false;
        }
        multi_window_probe_secondary_width = metrics.value().logical_width;
        multi_window_probe_secondary_height = metrics.value().logical_height;
        return true;
      };
      const auto window_count = [&app]() {
        return static_cast<int>(wy_context_get_window_count(app->context().native_handle()));
      };
      switch (multi_window_probe_frame) {
        case 1: {
          browser.open_secondary_window();
          if (!browser.secondary_window_open() || window_count() != 2 || !secondary_ready()) {
            multi_window_probe_failed = true;
            multi_window_probe_done = true;
          }
          break;
        }
        case 3: {
          if (!browser.trigger_secondary_close_button()) {
            multi_window_probe_failed = true;
            multi_window_probe_done = true;
          } else {
            multi_window_probe_close_button = true;
          }
          break;
        }
        case 4: {
          if (browser.secondary_window_open() || window_count() != 1) {
            multi_window_probe_failed = true;
            multi_window_probe_done = true;
            break;
          }
          browser.open_secondary_window();
          if (!browser.secondary_window_open() || window_count() != 2 || !secondary_ready()) {
            multi_window_probe_failed = true;
            multi_window_probe_done = true;
          }
          break;
        }
        case 6: {
          ui::Window* secondary = browser.secondary_window();
          if (secondary == nullptr || !secondary->request_close().ok()) {
            multi_window_probe_failed = true;
            multi_window_probe_done = true;
          }
          break;
        }
        case 8: {
          if (browser.secondary_window_open() || window_count() != 1) {
            multi_window_probe_failed = true;
          }
          multi_window_probe_done = true;
          break;
        }
        default:
          break;
      }
      ++multi_window_probe_frame;
      if (multi_window_probe_done) {
        (void)window->request_close();
      } else {
        // Keep the frame-indexed probe sequence advancing through iterations
        // that do not dirty the scene; ordinary public frame requests wake the
        // idle-driven client loop without a periodic timer.
        window->request_frame();
      }
    }
    browser.tick(dt);
    if (options.scroll > 0.0f) {
      browser.scroll_page(options.scroll);
    }
    if (options.scroll_probe && !scroll_probe_done) {
      ++scroll_probe_frames;
      if (scroll_probe_frames >= 2) {
        scroll_probe_done = true;
        scroll_probe_failed = !browser.scroll_probe();
      } else if (!headless) {
        window->request_frame();
      }
    }
  };

  if (!window->ui().ok()) {
    std::fprintf(stderr, "ui failure: %s (%s)\n", window->ui().failure_message().c_str(),
                 window->ui().failure_operation().c_str());
    return 3;
  }

  const int code = window->run(run);
  browser.close_secondary_window();
  if (scroll_probe_failed) {
    std::fprintf(stderr, "scroll probe failed\n");
    return 7;
  }
  if (options.multi_window_probe) {
    if (multi_window_probe_failed || !multi_window_probe_done || !multi_window_probe_close_button) {
      std::fprintf(stderr, "multi-window probe failed\n");
      return 9;
    }
    std::printf("multi-window probe: ok native=1 secondary=%dx%d close_button=1 event_close=1\n",
                multi_window_probe_secondary_width, multi_window_probe_secondary_height);
  }
  if (!window->ui().ok()) {
    std::fprintf(stderr, "ui failure: %s (%s)\n", window->ui().failure_message().c_str(),
                 window->ui().failure_operation().c_str());
    return 3;
  }

  if (!options.capture.empty()) {
    const auto captured = window->capture_bmp(options.capture);
    if (!captured.ok()) {
      std::fprintf(stderr, "capture failed: %s\n", captured.error().message.c_str());
      return 4;
    }
  }
  if (!options.tree.empty()) {
    const auto tree = window->dump_tree();
    if (!tree.ok()) {
      std::fprintf(stderr, "tree dump failed: %s\n", tree.error().message.c_str());
      return 5;
    }
    std::FILE* file = std::fopen(options.tree.c_str(), "wb");
    if (file == nullptr) {
      std::fprintf(stderr, "cannot open tree output: %s\n", options.tree.c_str());
      return 6;
    }
    std::fwrite(tree.value().data(), 1, tree.value().size(), file);
    std::fclose(file);
  }

  std::printf("client demo: %s headless=%d\n", browser.summary().c_str(), headless ? 1 : 0);
  return code;
}
