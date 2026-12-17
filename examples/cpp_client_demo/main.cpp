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
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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
  ui::State<bool> checked{false};
  ui::State<double> progress{0.35};
  ui::State<int64_t> count{0};
  ui::State<bool> selected{false};
  std::string action;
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
               ? "Tooltip、Modal 与 Notification 仍是同一窗口内的场景树浮层；此窗口是真实多窗口。"
               : "Tooltip, Modal and Notification remain in-window scene-tree overlays; this is a "
                 "real second window.";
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
      const std::string text = std::string(T("Offset: ", "偏移：")) +
                               FormatNumber(entry.first->offset(), 0) + T(" / max ", " / 最大 ") +
                               FormatNumber(entry.first->maximum(), 0);
      if (entry.second->text() != text) {
        entry.second->text(text);
      }
    }
    for (auto& entry : page_scroll_area_status_) {
      const std::string text = std::string(T("Offset: ", "偏移：")) +
                               FormatNumber(entry.first->offset(), 0) + T(" / max ", " / 最大 ") +
                               FormatNumber(entry.first->max_offset(), 0);
      if (entry.second->text() != text) {
        entry.second->text(text);
      }
    }
    if (sidebar_scroll_ != nullptr) {
      sidebar_scroll_->sync();
    }
    if (detail_scroll_ != nullptr) {
      detail_scroll_->sync();
    }
    TickSecondaryWindow();
  }

  void scroll_page(float offset) {
    if (detail_scroll_ != nullptr) {
      detail_scroll_->scroll_to(offset);
      detail_scroll_->sync();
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

  // Exercises the real public-API event paths through the diagnostics input
  // injectors and walks every category page in both page modes and languages.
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
    const auto click = [this, ctx](ui::Element& element) {
      const auto rect = element.layout();
      if (!rect.ok()) {
        return false;
      }
      const float x = rect.value().x + rect.value().w * 0.5f;
      const float y = rect.value().y + rect.value().h * 0.5f;
      return wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, y, 1) == WY_OK &&
             wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, y, 1) == WY_OK;
    };

    if (!check(open_category_for("wenyi::ui::Button"), "open controls category")) {
      return false;
    }
    if (!check(commit(), "commit controls category")) {
      return false;
    }
    if (!check(
            probe_input_ != nullptr && probe_button_ != nullptr && probe_button_state_ != nullptr,
            "controls probe handles")) {
      return false;
    }
    probe_input_->clear();
    probe_input_->focus();
    if (!check(probe_input_->is_focused(), "input focus")) {
      return false;
    }
    if (!check(wy_context_inject_text(ctx, "Hi", 2) == WY_OK, "input inject text")) {
      return false;
    }
    const auto input_text = probe_input_->value();
    if (!check(input_text.ok() && input_text.value() == "Hi", "input value after text")) {
      return false;
    }
    if (!check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_BACKSPACE, 0) == WY_OK,
               "input inject backspace")) {
      return false;
    }
    const auto edited_text = probe_input_->value();
    if (!check(edited_text.ok() && edited_text.value() == "H", "input value after backspace")) {
      return false;
    }
    if (!check(wy_context_inject_text_editing(ctx, "ni", 2, 2, 2, 0, 2) == WY_OK,
               "input inject ime editing")) {
      return false;
    }
    const auto composition = probe_input_->component().get_str(WY_PROP_COMPOSITION_TEXT);
    if (!check(composition.ok() && composition.value() == "ni", "input ime composition")) {
      return false;
    }
    if (!check(probe_text_area_ != nullptr, "text area probe handle")) {
      return false;
    }
    probe_text_area_->clear();
    probe_text_area_->focus();
    if (!check(probe_text_area_->is_focused(), "text area focus")) {
      return false;
    }
    if (!check(wy_context_inject_text(ctx, "ab", 2) == WY_OK, "text area inject text")) {
      return false;
    }
    const auto area_text = probe_text_area_->value();
    if (!check(area_text.ok() && area_text.value() == "ab", "text area value after text")) {
      return false;
    }
    if (!check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_BACKSPACE, 0) == WY_OK,
               "text area inject backspace")) {
      return false;
    }
    const auto area_edited = probe_text_area_->value();
    if (!check(area_edited.ok() && area_edited.value() == "a", "text area value after backspace")) {
      return false;
    }
    probe_input_->clear();
    if (!check(click(*probe_button_), "button pointer click")) {
      return false;
    }
    if (!check(probe_button_state_->clicks.get() == 1, "button activation state")) {
      return false;
    }

    if (!check(open_category_for("wenyi::ui::Checkbox"), "open form category")) {
      return false;
    }
    if (!check(commit(), "commit form category")) {
      return false;
    }
    if (!check(probe_checkbox_ != nullptr && probe_radio_b_ != nullptr &&
                   probe_toggle_ != nullptr && probe_range_ != nullptr,
               "form probe handles")) {
      return false;
    }
    if (!check(!probe_checkbox_->checked(), "checkbox initial state")) {
      return false;
    }
    if (!check(click(*probe_checkbox_), "checkbox pointer click")) {
      return false;
    }
    if (!check(probe_checkbox_->checked(), "checkbox toggled state")) {
      return false;
    }
    if (!check(click(*probe_radio_b_), "radio pointer click")) {
      return false;
    }
    if (!check(probe_radio_b_->selected(), "radio selected state")) {
      return false;
    }
    if (!check(click(*probe_toggle_), "toggle pointer click")) {
      return false;
    }
    if (!check(probe_toggle_->checked(), "toggle toggled state")) {
      return false;
    }
    probe_range_->focus();
    const double range_before = probe_range_->value();
    if (!check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, 0) == WY_OK,
               "range inject key")) {
      return false;
    }
    if (!check(probe_range_->value() > range_before, "range keyboard increment")) {
      return false;
    }

    if (!check(open_category_for("wenyi::ui::List"), "open list category")) {
      return false;
    }
    if (!check(commit(), "commit list category")) {
      return false;
    }
    if (!check(probe_list_ != nullptr, "list probe handle")) {
      return false;
    }
    const auto list_rect = probe_list_->layout();
    if (!check(list_rect.ok(), "list layout")) {
      return false;
    }
    const float list_x = list_rect.value().x + list_rect.value().w * 0.5f;
    const float list_y = list_rect.value().y + 24.0f * 2.5f;
    if (!check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, list_x, list_y, 1) == WY_OK &&
                   wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, list_x, list_y, 1) == WY_OK,
               "list pointer select")) {
      return false;
    }
    if (!check(probe_list_->selected_index() == 2, "list selected index")) {
      return false;
    }
    if (!check(wy_context_inject_wheel(ctx, list_x, list_rect.value().y + 20.0f, 0.0f, 48.0f, 0) ==
                   WY_OK,
               "list wheel scroll")) {
      return false;
    }
    if (!check(probe_list_->offset() > 0.0, "list scroll offset")) {
      return false;
    }
    if (!check(probe_scroll_view_ != nullptr && probe_scroll_area_ != nullptr &&
                   probe_scroll_bar_ != nullptr,
               "scroll probe handles")) {
      return false;
    }
    probe_scroll_view_->sync();
    const auto scroll_view_rect = probe_scroll_view_->viewport().layout();
    if (!check(scroll_view_rect.ok(), "scroll view layout")) {
      return false;
    }
    if (!check(wy_context_inject_wheel(ctx, scroll_view_rect.value().x + 20.0f,
                                       scroll_view_rect.value().y + 20.0f, 0.0f, 48.0f, 0) == WY_OK,
               "scroll view wheel")) {
      return false;
    }
    if (!check(probe_scroll_view_->offset() > 0.0f, "scroll view offset")) {
      return false;
    }
    probe_scroll_area_->scroll_by(48.0);
    if (!check(probe_scroll_area_->offset() > 0.0, "scroll area offset")) {
      return false;
    }
    const double bar_before = probe_scroll_bar_->value();
    probe_scroll_bar_->increment();
    if (!check(probe_scroll_bar_->value() > bar_before, "scroll bar increment")) {
      return false;
    }

    if (!check(open_category_for("wenyi::ui::Modal"), "open overlays category")) {
      return false;
    }
    if (!check(commit(), "commit overlays category")) {
      return false;
    }
    if (!check(
            probe_tooltip_ != nullptr && probe_modal_ != nullptr && probe_notification_ != nullptr,
            "overlay probe handles")) {
      return false;
    }
    probe_tooltip_->show();
    if (!check(probe_tooltip_->open(), "tooltip show state")) {
      return false;
    }
    probe_tooltip_->hide();
    if (!check(!probe_tooltip_->open(), "tooltip hide state")) {
      return false;
    }
    probe_modal_->open(true);
    if (!check(probe_modal_->open(), "modal open state")) {
      return false;
    }
    if (!check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0) == WY_OK,
               "modal inject escape")) {
      return false;
    }
    if (!check(!probe_modal_->open(), "modal escape close")) {
      return false;
    }
    probe_modal_->open(true);
    probe_modal_->confirm();
    if (!check(!probe_modal_->open(), "modal confirm close")) {
      return false;
    }
    probe_modal_->open(true);
    probe_modal_->cancel();
    if (!check(!probe_modal_->open(), "modal cancel close")) {
      return false;
    }
    probe_modal_->open(true);
    probe_modal_->open(false);
    if (!check(!probe_modal_->open(), "modal close state")) {
      return false;
    }
    probe_modal_->open(true);
    if (!check(commit(), "modal close button commit") ||
        !check(probe_modal_->open(), "modal open before close button")) {
      return false;
    }
    const wy_component modal_close = FindModalCloseButton();
    if (!check(modal_close != 0, "modal built-in close button exists")) {
      return false;
    }
    client::Component modal_close_view =
        client::Component::view(root_->ui().context(), modal_close);
    const auto modal_close_rect = modal_close_view.layout();
    if (!check(modal_close_rect.ok(), "modal built-in close button layout")) {
      return false;
    }
    const float modal_close_x = modal_close_rect.value().x + modal_close_rect.value().w * 0.5f;
    const float modal_close_y = modal_close_rect.value().y + modal_close_rect.value().h * 0.5f;
    if (!check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, modal_close_x, modal_close_y,
                                         1) == WY_OK &&
                   wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, modal_close_x, modal_close_y,
                                             1) == WY_OK,
               "modal built-in close click")) {
      return false;
    }
    if (!check(!probe_modal_->open(), "modal built-in close state")) {
      return false;
    }
    if (!check(probe_modal_status_ != nullptr &&
                   probe_modal_status_->text().find(T("dismissed", "已关闭")) != std::string::npos,
               "modal built-in close event status")) {
      return false;
    }
    probe_notification_->show();
    if (!check(probe_notification_->open(), "notification show state")) {
      return false;
    }
    probe_notification_->dismiss();
    if (!check(!probe_notification_->open(), "notification dismiss state")) {
      return false;
    }

    if (!check(open_category_for("wenyi::ui::Window"), "open app/window category")) {
      return false;
    }
    if (!check(commit(), "commit app/window category")) {
      return false;
    }
    if (!check(probe_window_open_button_ != nullptr && probe_window_close_button_ != nullptr &&
                   probe_window_status_ != nullptr,
               "window probe handles")) {
      return false;
    }
    const std::string window_status_before = probe_window_status_->text();
    if (!check(click(*probe_window_open_button_), "window open button click")) {
      return false;
    }
    root_->ui().pump_posted();
    if (!check(
            probe_window_status_ != nullptr && probe_window_status_->text() != window_status_before,
            "window status update")) {
      return false;
    }
    if (!check(!secondary_window_open(), "headless window keeps shared context root") ||
        !check(root_->ui().ok(), "window probe ui state")) {
      return false;
    }

    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      const std::string name = category.name;
      if (name == "Overview") {
        continue;
      }
      for (int mode = 0; mode < 2; ++mode) {
        current_category_ = name;
        api_reference_mode_ = mode == 1 || !CategoryHasDemo(name);
        ShowCategory(name);
        if (!check(commit(), "category page commit")) {
          return false;
        }
        if (!check(root_->ui().ok(), "category page ui state")) {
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
    return name.rfind("C++ UI · ", 0) == 0 && name != "C++ UI · Options";
  }

  std::string YesNo(bool value) const { return value ? T("yes", "是") : T("no", "否"); }

  std::string TrueFalse(bool value) const { return value ? T("true", "是") : T("false", "否"); }

  std::string DemoUsageNote(std::string_view key) const {
    if (key == "wy_app_supports") {
      return T("Button probes the application runtime feature bit.", "按钮查询应用运行时特性位。");
    }
    if (key == "wy_diagnostics_schema_version") {
      return T("Button reads the diagnostics schema version.", "按钮读取诊断架构版本。");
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
      return T("Horizontal and vertical native separators.", "原生水平与垂直分隔线。");
    }
    if (key == "wenyi::ui::Spacer") {
      return T("Fixed empty space between row items.", "行项目之间的固定空白。");
    }
    if (key == "wenyi::ui::FocusScope") {
      return T("Move keyboard focus between registered buttons.", "在已注册按钮之间移动键盘焦点。");
    }
    if (key == "wenyi::ui::Overlay") {
      return T("Overlay layer with its own button and visibility toggle.",
               "覆盖层拥有独立按钮与可见性开关。");
    }
    if (key == "wenyi::ui::Text") {
      return T("Text roles and a live text property updated by buttons.",
               "展示文本角色以及由按钮更新的实时文本属性。");
    }
    if (key == "wenyi::ui::Button") {
      return T("Click, disable, and focus the native button.", "点击、禁用并聚焦原生按钮。");
    }
    if (key == "wenyi::ui::IconButton") {
      return T("Click, disable, and focus the icon button.", "点击、禁用并聚焦图标按钮。");
    }
    if (key == "wenyi::ui::Input") {
      return T("Focus, type, edit, clear, and toggle read-only.",
               "聚焦、输入、编辑、清空并切换只读。");
    }
    if (key == "wenyi::ui::TextArea") {
      return T("Focus, type multiline text, clear, and toggle read-only.",
               "聚焦、输入多行文本、清空并切换只读。");
    }
    if (key == "wenyi::ui::Checkbox") {
      return T("Toggle the native checkbox and read its state.", "切换原生复选框并读取其状态。");
    }
    if (key == "wenyi::ui::Radio") {
      return T("Select options in a radio group.", "在单选组中选择选项。");
    }
    if (key == "wenyi::ui::Toggle") {
      return T("Switch the native toggle on and off.", "打开或关闭原生开关。");
    }
    if (key == "wenyi::ui::Range") {
      return T("Drag, use keys, or buttons to change the value.",
               "拖动、使用方向键或按钮改变数值。");
    }
    if (key == "wenyi::ui::Badge") {
      return T("Increment, reset, or clear the badge count.", "增加、重置或清空徽标计数。");
    }
    if (key == "wenyi::ui::ProgressBar") {
      return T("Adjust progress and toggle the indeterminate segment.",
               "调整进度并切换不确定进度段。");
    }
    if (key == "wenyi::ui::Spinner") {
      return T("The host tick advances the spinner; resize it with buttons.",
               "宿主 tick 推进加载指示器，可用按钮调整尺寸。");
    }
    if (key == "wenyi::ui::List") {
      return T("Click, scroll, and select items in the virtual list.",
               "在虚拟列表中点击、滚动并选择条目。");
    }
    if (key == "wenyi::ui::ScrollView") {
      return T("Scroll with the wheel, thumb drag, or buttons.", "使用滚轮、拇指拖动或按钮滚动。");
    }
    if (key == "wenyi::ui::ScrollArea") {
      return T("Scroll clipped content with wheel, keys, or buttons.",
               "使用滚轮、按键或按钮滚动裁剪内容。");
    }
    if (key == "wenyi::ui::ScrollBar") {
      return T("Drag the native scrollbar or use the step buttons.",
               "拖动原生滚动条或使用步进按钮。");
    }
    if (key == "wenyi::ui::Tooltip") {
      return T("Show, hide, or click the anchor to open the tooltip.",
               "显示、隐藏提示，或点击锚点打开提示。");
    }
    if (key == "wenyi::ui::Modal") {
      return T("Open, confirm, cancel, close, press Escape, or use the built-in close button.",
               "打开、确认、取消、关闭、按 Esc，或使用内置关闭按钮。");
    }
    if (key == "wenyi::ui::Window") {
      return T(
          "Open and close a real second native window created with Application::create_window.",
          "通过 Application::create_window 打开并关闭真实的第二个原生窗口。");
    }
    if (key == "wenyi::ui::Notification") {
      return T("Show, hide, or dismiss; the host tick expires duration.",
               "显示、隐藏或关闭通知；宿主 tick 推进持续时间。");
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
      return T("State and input stay linked through one-way binding.",
               "状态与输入框通过单向绑定保持同步。");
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
    return client::Style{}.left(24.0f).top(72.0f).padding(8.0f).gap(6.0f);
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

  struct ModalChildSearch {
    client::Context* context = nullptr;
    wy_component button = 0;
  };

  static wy_status FindCloseButtonChild(void* user, const wy_query_item* item) {
    auto* search = static_cast<ModalChildSearch*>(user);
    if (search == nullptr || item == nullptr || item->value.kind != WY_VALUE_HANDLE) {
      return WY_OK;
    }
    client::Component child =
        client::Component::view(*search->context, static_cast<wy_component>(item->value.handle));
    const client::Result<client::ComponentInfo> info = child.info();
    if (info.ok() && info.value().type_id == WY_TYPE_BUTTON) {
      const client::Result<std::string> name = child.get_str(WY_PROP_A11Y_NAME);
      if (name.ok() && name.value() == "Close") {
        search->button = static_cast<wy_component>(item->value.handle);
        return WY_QUERY_STOP;
      }
    }
    return WY_OK;
  }

  wy_component FindModalCloseButton() {
    if (probe_modal_ == nullptr) {
      return 0;
    }
    ModalChildSearch search;
    search.context = &root_->ui().context();
    const client::Result<void> queried = probe_modal_->component().query(
        WY_QUERY_CHILDREN, nullptr, 0, &ApiBrowser::FindCloseButtonChild, &search);
    return queried.ok() ? search.button : 0;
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
          T("Tooltip, Modal and Notification are in-window scene-tree overlays. Open a real "
            "second native top-level window here.",
            "Tooltip、Modal 与 Notification "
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

  ui::ScrollView* KeepScroll(ui::Element& parent, float height) {
    auto owned = std::make_unique<ui::ScrollView>(parent, height, client::Style{});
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

  DemoState& NewDemoState() {
    auto state = std::make_unique<DemoState>(chinese_);
    DemoState* raw = state.get();
    page_demo_states_.push_back(std::move(state));
    return *raw;
  }

  void BuildDemo(ui::Element& parent, std::string_view id) {
    ui::Column& area = *Keep<ui::Column>(parent, section_style());
    if (id == "wenyi::ui::Component") {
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
  }

  void BuildDividerDemo(ui::Element& area) {
    Keep<ui::Text>(area, T("Above the horizontal divider.", "水平分隔线上方。"),
                   ui::TextRole::kBody);
    Keep<ui::Divider>(area);
    Keep<ui::Text>(area, T("Below the horizontal divider.", "水平分隔线下方。"),
                   ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    row->height(60.0f);
    Keep<ui::Text>(*row, T("Left", "左"), ui::TextRole::kBody);
    Keep<ui::Divider>(*row, true);
    Keep<ui::Text>(*row, T("Right", "右"), ui::TextRole::kBody);
  }

  void BuildSpacerDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    Keep<ui::Text>(*row, T("Left text", "左侧文本"), ui::TextRole::kBody);
    Keep<ui::Spacer>(*row, 80.0f, false);
    Keep<ui::Text>(*row, T("Right text", "右侧文本"), ui::TextRole::kBody);
  }

  void BuildFocusScopeDemo(ui::Element& area) {
    auto* scope = Keep<ui::FocusScope>(area, section_style());
    auto* first = Keep<ui::Button>(*scope, T("First focusable", "第一个可聚焦项"));
    auto* second = Keep<ui::Button>(*scope, T("Second focusable", "第二个可聚焦项"));
    scope->add_focusable(*first);
    scope->add_focusable(*second);
    auto* status = KeepBlockText(area, std::string(T("Focus index: ", "焦点索引：")) + "-1",
                                 ui::TextRole::kBody);
    auto refresh = [this, scope, status]() {
      status->text(std::string(T("Focus index: ", "焦点索引：")) +
                   std::to_string(scope->focus_index()));
    };
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* focus_first = Keep<ui::Button>(*controls, T("Focus first", "聚焦第一个"));
    auto* focus_next = Keep<ui::Button>(*controls, T("Focus next", "聚焦下一个"));
    auto* focus_prev = Keep<ui::Button>(*controls, T("Focus previous", "聚焦上一个"));
    auto* focus_last = Keep<ui::Button>(*controls, T("Focus last", "聚焦最后一个"));
    focus_first->on_activate([scope, refresh](const client::ComponentEvent&) {
      scope->focus_first();
      refresh();
    });
    focus_next->on_activate([scope, refresh](const client::ComponentEvent&) {
      scope->focus_next();
      refresh();
    });
    focus_prev->on_activate([scope, refresh](const client::ComponentEvent&) {
      scope->focus_prev();
      refresh();
    });
    focus_last->on_activate([scope, refresh](const client::ComponentEvent&) {
      scope->focus_last();
      refresh();
    });
    auto on_focus = [refresh](const client::FocusEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      refresh();
    };
    KeepClientSubscription(first->component().on_focus(on_focus));
    KeepClientSubscription(second->component().on_focus(on_focus));
  }

  void BuildOverlayDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* stage = Keep<ui::Container>(area, stage_style());
    auto* base = Keep<ui::Column>(*stage, section_style());
    Keep<ui::Text>(*base, T("Base layer content.", "基础层内容。"), ui::TextRole::kBody);
    auto* toggle = Keep<ui::Checkbox>(*base, T("Show overlay", "显示覆盖层"), true);
    auto* overlay = Keep<ui::Overlay>(*stage, overlay_style());
    Keep<ui::Text>(*overlay, T("Overlay layer content.", "覆盖层内容。"), ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(*overlay, T("Overlay button", "覆盖层按钮"));
    auto* label = Keep<ui::Text>(*overlay, std::string(T("Clicks: ", "点击次数：")) + "0",
                                 ui::TextRole::kBody);
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
    toggle->on_change([overlay](bool value) { overlay->visible(value); });
  }

  void BuildTextDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* live = KeepBlockText(area, state.name.get(), ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* alpha = Keep<ui::Button>(*row, T("Set alpha", "设为 alpha"));
    auto* beta = Keep<ui::Button>(*row, T("Set beta", "设为 beta"));
    alpha->on_activate([&state](const client::ComponentEvent&) { state.name.set("alpha"); });
    beta->on_activate([&state](const client::ComponentEvent&) { state.name.set("beta"); });
    KeepSubscription(ui::bind_text(*live, state.name));
    Keep<ui::Text>(area, T("Caption role", "说明文字角色"), ui::TextRole::kCaption);
    Keep<ui::Text>(area, T("Body role renders ordinary prose.", "正文角色渲染普通文本。"),
                   ui::TextRole::kBody);
    Keep<ui::Text>(area, T("Title role", "标题角色"), ui::TextRole::kTitle);
    Keep<ui::Text>(area, T("Display role", "展示角色"), ui::TextRole::kDisplay);
  }

  void BuildButtonDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* click = Keep<ui::Button>(*row, T("Click me", "点我"));
    probe_button_ = click;
    probe_button_state_ = &state;
    auto* focus = Keep<ui::Button>(*row, T("Focus button", "聚焦按钮"));
    auto* disabled = Keep<ui::Checkbox>(*row, T("Disabled", "禁用"), false);
    auto render = [this, status, click, &state]() {
      status->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(state.clicks.get()) +
                   T(" | enabled: ", " | 启用：") + YesNo(!click->disabled()) +
                   T(" | focused: ", " | 已聚焦：") + YesNo(click->is_focused()));
    };
    click->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    focus->on_activate([click](const client::ComponentEvent&) { click->focus(); });
    disabled->on_change([click, focus, render](bool value) {
      click->disabled(value);
      focus->disabled(value);
      render();
    });
    KeepSubscription(ui::bind(state.clicks, [render](int) { render(); }));
    KeepClientSubscription(click->component().on_focus([render](const client::FocusEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      render();
    }));
  }

  void BuildIconButtonDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* button = Keep<ui::IconButton>(*row, "+", 32.0f);
    button->a11y(client::A11yRole::kButton, T("Increment count", "增加计数"));
    auto* focus = Keep<ui::Button>(*row, T("Focus icon button", "聚焦图标按钮"));
    auto* disabled = Keep<ui::Checkbox>(*row, T("Disabled", "禁用"), false);
    auto render = [this, status, button, &state]() {
      status->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(state.clicks.get()) +
                   T(" | enabled: ", " | 启用：") + YesNo(!button->disabled()) +
                   T(" | focused: ", " | 已聚焦：") + YesNo(button->is_focused()));
    };
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    focus->on_activate([button](const client::ComponentEvent&) { button->focus(); });
    disabled->on_change([button, focus, render](bool value) {
      button->enabled(!value);
      focus->disabled(value);
      render();
    });
    KeepSubscription(ui::bind(state.clicks, [render](int) { render(); }));
    KeepClientSubscription(button->component().on_focus([render](const client::FocusEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      render();
    }));
  }

  void BuildInputDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* input = Keep<ui::Input>(area, T("Type a name", "输入名称"));
    probe_input_ = input;
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* ime_status = KeepBlockText(area, T("IME/text event: idle", "输入法/文本事件：空闲"),
                                     ui::TextRole::kCaption);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* focus_button = Keep<ui::Button>(*row, T("Focus", "聚焦"));
    auto* clear_button = Keep<ui::Button>(*row, T("Clear", "清空"));
    auto* read_only = Keep<ui::Checkbox>(*row, T("Read-only", "只读"), false);
    auto render = [this, status, input, &state]() {
      status->text(std::string(T("Value: ", "值：")) + state.name.get() +
                   T(" | focused: ", " | 已聚焦：") + YesNo(input->is_focused()) +
                   T(" | read-only: ", " | 只读：") + YesNo(input->read_only()));
    };
    input->on_text_input([&state, this, input](const client::TextEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      const auto current = input->value();
      const std::string text = current.ok() ? current.value() : std::string(event.text);
      state.name.set(text);
      summary_name_ = text;
    });
    input->on_ime([this, ime_status](const client::ImeEvent& event) {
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
      ime_status->text(detail);
    });
    focus_button->on_activate([input](const client::ComponentEvent&) { input->focus(); });
    clear_button->on_activate([input, &state, this, render](const client::ComponentEvent&) {
      input->clear();
      state.name.set("");
      summary_name_.clear();
      render();
    });
    read_only->on_change([input, render](bool value) {
      input->read_only(value);
      render();
    });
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
    render();
  }

  void BuildTextAreaDemo(ui::Element& area) {
    auto* editor = Keep<ui::TextArea>(area, T("Type notes", "输入备注"));
    probe_text_area_ = editor;
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* focus_button = Keep<ui::Button>(*row, T("Focus", "聚焦"));
    auto* clear_button = Keep<ui::Button>(*row, T("Clear", "清空"));
    auto* read_only = Keep<ui::Checkbox>(*row, T("Read-only", "只读"), false);
    auto render = [this, editor, status]() {
      const auto current = editor->value();
      const std::string text = current.ok() ? current.value() : std::string();
      status->text(std::string(T("Length: ", "长度：")) + std::to_string(text.size()) +
                   T(" | focused: ", " | 已聚焦：") + YesNo(editor->is_focused()) +
                   T(" | read-only: ", " | 只读：") + YesNo(editor->read_only()));
    };
    editor->on_text_input([render](const client::TextEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      render();
    });
    focus_button->on_activate([editor](const client::ComponentEvent&) { editor->focus(); });
    clear_button->on_activate([editor, render](const client::ComponentEvent&) {
      editor->clear();
      render();
    });
    read_only->on_change([editor, render](bool value) {
      editor->read_only(value);
      render();
    });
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
    render();
  }

  void BuildCheckboxDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, T("Enable option", "启用选项"), false);
    probe_checkbox_ = checkbox;
    auto* label = KeepBlockText(area, std::string(T("Checked: ", "已勾选：")) + TrueFalse(false),
                                ui::TextRole::kBody);
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(state.checked.subscribe([this, label](bool value) {
      label->text(std::string(T("Checked: ", "已勾选：")) + TrueFalse(value));
    }));
  }

  void BuildRadioDemo(ui::Element& area) {
    auto* label =
        KeepBlockText(area, std::string(T("Selected: ", "已选：")) + "A", ui::TextRole::kBody);
    auto* first = Keep<ui::Radio>(area, T("Option A", "选项 A"), true, 7);
    auto* second = Keep<ui::Radio>(area, T("Option B", "选项 B"), false, 7);
    auto* third = Keep<ui::Radio>(area, T("Option C", "选项 C"), false, 7);
    probe_radio_b_ = second;
    const auto refresh = [this, label, first, second, third]() {
      (void)third;
      const std::string selected = first->selected() ? "A" : (second->selected() ? "B" : "C");
      label->text(std::string(T("Selected: ", "已选：")) + selected);
    };
    first->on_select([refresh](int64_t) { refresh(); });
    second->on_select([refresh](int64_t) { refresh(); });
    third->on_select([refresh](int64_t) { refresh(); });
  }

  void BuildToggleDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* toggle = Keep<ui::Toggle>(area, T("Toggle option", "切换选项"), false);
    probe_toggle_ = toggle;
    auto* label = KeepBlockText(area, std::string(T("Toggle: ", "开关：")) + TrueFalse(false),
                                ui::TextRole::kBody);
    toggle->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*toggle, state.checked));
    KeepSubscription(state.checked.subscribe([this, label](bool value) {
      label->text(std::string(T("Toggle: ", "开关：")) + TrueFalse(value));
    }));
  }

  void BuildRangeDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = KeepBlockText(
        area, std::string(T("Value: ", "值：")) + FormatNumber(state.progress.get(), 2),
        ui::TextRole::kBody);
    auto* range = Keep<ui::Range>(area, state.progress.get(), 0.0, 1.0, 0.05);
    probe_range_ = range;
    range->a11y(client::A11yRole::kSlider, T("Value", "数值"));
    range->on_change([&state, this](double value) {
      state.progress.set(value);
      summary_progress_ = value;
    });
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* less = Keep<ui::Button>(*controls, T("Decrease", "减少"));
    auto* more = Keep<ui::Button>(*controls, T("Increase", "增加"));
    auto* set_mid = Keep<ui::Button>(*controls, T("Set 0.5", "设为 0.5"));
    less->on_activate([range](const client::ComponentEvent&) { range->decrement(); });
    more->on_activate([range](const client::ComponentEvent&) { range->increment(); });
    set_mid->on_activate([&state, this](const client::ComponentEvent&) {
      state.progress.set(0.5);
      summary_progress_ = 0.5;
    });
    KeepSubscription(ui::bind_value(*range, state.progress));
    KeepSubscription(state.progress.subscribe([this, label](double value) {
      label->text(std::string(T("Value: ", "值：")) + FormatNumber(value, 2));
    }));
  }

  void BuildBadgeDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* badge = Keep<ui::Badge>(*row, "0");
    badge->count(0);
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Count: ", "计数：")) + "0", ui::TextRole::kBody);
    auto* add = Keep<ui::Button>(*row, "+1");
    auto* reset = Keep<ui::Button>(*row, T("Reset", "重置"));
    auto* clear = Keep<ui::Button>(*row, T("Clear", "清空"));
    add->on_activate([&state](const client::ComponentEvent&) {
      state.count.update([](int64_t value) { return value + 1; });
    });
    reset->on_activate([&state](const client::ComponentEvent&) { state.count.set(0); });
    clear->on_activate([&state, badge](const client::ComponentEvent&) {
      badge->clear();
      state.count.set(0);
    });
    KeepSubscription(ui::bind_count(*badge, state.count));
    KeepSubscription(state.count.subscribe([this, label](int64_t value) {
      label->text(std::string(T("Count: ", "计数：")) + std::to_string(value));
    }));
  }

  void BuildProgressBarDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* progress = Keep<ui::ProgressBar>(area, state.progress.get());
    KeepProgressBar(progress);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* less = Keep<ui::Button>(*row, "-0.1");
    auto* more = Keep<ui::Button>(*row, "+0.1");
    auto* indeterminate = Keep<ui::Checkbox>(*row, T("Indeterminate", "不确定进度"), false);
    auto render = [this, status, progress, &state]() {
      status->text(std::string(T("Progress: ", "进度：")) + FormatNumber(state.progress.get(), 2) +
                   T(" | indeterminate: ", " | 不确定进度：") + YesNo(progress->indeterminate()));
    };
    less->on_activate([&state, this](const client::ComponentEvent&) {
      state.progress.update([](double value) { return std::max(0.0, value - 0.1); });
      summary_progress_ = state.progress.get();
    });
    more->on_activate([&state, this](const client::ComponentEvent&) {
      state.progress.update([](double value) { return std::min(1.0, value + 0.1); });
      summary_progress_ = state.progress.get();
    });
    indeterminate->on_change([progress, render](bool value) {
      progress->indeterminate(value);
      render();
    });
    KeepSubscription(ui::bind_progress(*progress, state.progress));
    KeepSubscription(state.progress.subscribe([render](double) { render(); }));
    render();
  }

  void BuildSpinnerDemo(ui::Element& area) {
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* spinner = Keep<ui::Spinner>(*row, 28.0f);
    page_spinners_.push_back(spinner);
    auto render = [this, status, spinner]() {
      status->text(std::string(T("Spinner size: ", "加载指示器尺寸：")) +
                   FormatNumber(spinner->size(), 0) + T(" px", " 像素"));
    };
    auto* smaller = Keep<ui::Button>(*row, T("Smaller", "变小"));
    auto* larger = Keep<ui::Button>(*row, T("Larger", "变大"));
    smaller->on_activate([spinner, render](const client::ComponentEvent&) {
      spinner->size(std::max(16.0f, spinner->size() - 4.0f));
      render();
    });
    larger->on_activate([spinner, render](const client::ComponentEvent&) {
      spinner->size(std::min(64.0f, spinner->size() + 4.0f));
      render();
    });
    render();
  }

  void BuildListDemo(ui::Element& area) {
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto* list = Keep<ui::List>(area, 144.0f, 24.0f);
    probe_list_ = list;
    auto model = std::make_shared<DemoListModel>(chinese_);
    list->data_source(model);
    auto render = [this, list, status]() {
      const int64_t selected = list->selected_index();
      const std::string selected_text =
          selected >= 0 ? std::to_string(selected + 1) : std::string(T("none", "无"));
      status->text(std::string(T("Selected: ", "已选：")) + selected_text +
                   T(" | offset: ", " | 偏移：") + FormatNumber(list->offset(), 0));
    };
    (void)list->on_selection_changed([render](const client::ComponentEvent&) { render(); });
    (void)list->on_scrolled([render](const client::ComponentEvent&) { render(); });
    auto* buttons = Keep<ui::Row>(area, row_style());
    auto* down = Keep<ui::Button>(*buttons, T("Scroll down", "向下滚动"));
    auto* top = Keep<ui::Button>(*buttons, T("Back to top", "回到顶部"));
    auto* next = Keep<ui::Button>(*buttons, T("Select next", "选择下一项"));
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
    list->select(0);
    render();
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
      status->text(std::string(T("Offset: ", "偏移：")) + FormatNumber(scroll->offset(), 0) +
                   T(" / max ", " / 最大 ") + FormatNumber(scroll->maximum(), 0));
    };
    page_scroll_status_.push_back({scroll, status});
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
    render();
  }

  void BuildScrollAreaDemo(ui::Element& area) {
    auto* scroll = Keep<ui::ScrollArea>(area, 140.0f);
    probe_scroll_area_ = scroll;
    ui::Text* last = nullptr;
    for (int index = 1; index <= 16; ++index) {
      last = Keep<ui::Text>(
          *scroll, std::string(T("ScrollArea row ", "ScrollArea 行 ")) + std::to_string(index),
          ui::TextRole::kBody);
    }
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, scroll, status]() {
      status->text(std::string(T("Offset: ", "偏移：")) + FormatNumber(scroll->offset(), 0) +
                   T(" / max ", " / 最大 ") + FormatNumber(scroll->max_offset(), 0));
    };
    page_scroll_area_status_.push_back({scroll, status});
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
    render();
  }

  void BuildScrollBarDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    row->height(140.0f);
    auto* bar = Keep<ui::ScrollBar>(*row, true, 25.0, 0.0, 100.0);
    probe_scroll_bar_ = bar;
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Value: ", "值：")) + "25", ui::TextRole::kBody);
    bar->on_change([this, label](double value) {
      label->text(std::string(T("Value: ", "值：")) + FormatNumber(value, 0));
    });
    auto* columns = Keep<ui::Column>(*row, section_style());
    auto* up = Keep<ui::Button>(*columns, T("Increment", "增加"));
    auto* down = Keep<ui::Button>(*columns, T("Decrement", "减少"));
    up->on_activate([bar](const client::ComponentEvent&) { bar->increment(); });
    down->on_activate([bar](const client::ComponentEvent&) { bar->decrement(); });
  }

  void BuildTooltipDemo(ui::Element& area) {
    auto* anchor = Keep<ui::Button>(area, T("Anchor button", "锚点按钮"));
    auto owned = std::make_unique<ui::Tooltip>(*root_, T("Tooltip text", "提示文本"));
    ui::Tooltip* tooltip = owned.get();
    page_overlays_.push_back(std::move(owned));
    probe_tooltip_ = tooltip;
    tooltip->anchor(*anchor);
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto render = [this, tooltip, status]() {
      status->text(std::string(T("Tooltip open: ", "提示打开：")) + YesNo(tooltip->open()));
    };
    (void)tooltip->on_shown([render](const client::ComponentEvent&) { render(); });
    (void)tooltip->on_hidden([render](const client::ComponentEvent&) { render(); });
    auto* row = Keep<ui::Row>(area, row_style());
    auto* show = Keep<ui::Button>(*row, T("Show tooltip", "显示提示"));
    auto* hide = Keep<ui::Button>(*row, T("Hide tooltip", "隐藏提示"));
    anchor->on_activate([tooltip](const client::ComponentEvent&) { tooltip->show(); });
    show->on_activate([tooltip](const client::ComponentEvent&) { tooltip->show(); });
    hide->on_activate([tooltip](const client::ComponentEvent&) { tooltip->hide(); });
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
        .cancel_label(T("Cancel", "取消"));
    auto render = [this, modal, status, &state]() {
      status->text(std::string(T("Modal: ", "对话框：")) + state.action +
                   T(" | open: ", " | 已打开：") + YesNo(modal->open()));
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
    auto* row = Keep<ui::Row>(area, row_style());
    auto* open = Keep<ui::Button>(*row, T("Open modal", "打开对话框"));
    auto* confirm = Keep<ui::Button>(*row, T("Confirm", "确认"));
    auto* cancel = Keep<ui::Button>(*row, T("Cancel", "取消"));
    auto* close = Keep<ui::Button>(*row, T("Close", "关闭"));
    modal->return_focus(*open);
    open->on_activate([modal](const client::ComponentEvent&) { modal->open(true); });
    confirm->on_activate([modal](const client::ComponentEvent&) { modal->confirm(); });
    cancel->on_activate([modal](const client::ComponentEvent&) { modal->cancel(); });
    close->on_activate([modal](const client::ComponentEvent&) { modal->open(false); });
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
  }

  void BuildNotificationDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.action = T("hidden", "已隐藏");
    auto* status = KeepBlockText(area, "", ui::TextRole::kBody);
    auto owned = std::make_unique<ui::Notification>(*root_, T("Notification shown", "通知已显示"));
    ui::Notification* notification = owned.get();
    page_overlays_.push_back(std::move(owned));
    probe_notification_ = notification;
    notification->duration_ms(4000).delay_ms(0).queue_max(4);
    KeepNotification(notification);
    auto render = [this, notification, status, &state]() {
      status->text(std::string(T("Notification: ", "通知：")) + state.action +
                   T(" | open: ", " | 已显示：") + YesNo(notification->open()));
    };
    (void)notification->on_shown([render](const client::ComponentEvent&) { render(); });
    (void)notification->on_hidden([render](const client::ComponentEvent&) { render(); });
    (void)notification->on_dismissed([&state, this, render](const client::ComponentEvent&) {
      state.action = T("dismissed", "已关闭");
      render();
    });
    auto* row = Keep<ui::Row>(area, row_style());
    auto* show = Keep<ui::Button>(*row, T("Show notification", "显示通知"));
    auto* hide = Keep<ui::Button>(*row, T("Hide notification", "隐藏通知"));
    auto* dismiss = Keep<ui::Button>(*row, T("Dismiss notification", "关闭通知"));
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
  }

  void BuildBindTextDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = KeepBlockText(area, state.name.get(), ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* first = Keep<ui::Button>(*row, T("Set alpha", "设为 alpha"));
    auto* second = Keep<ui::Button>(*row, T("Set beta", "设为 beta"));
    first->on_activate([&state](const client::ComponentEvent&) { state.name.set("alpha"); });
    second->on_activate([&state](const client::ComponentEvent&) { state.name.set("beta"); });
    KeepSubscription(ui::bind_text(*label, state.name));
  }

  void BuildBindValueDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* input = Keep<ui::Input>(area, T("Bound value", "绑定值"));
    auto* label = KeepBlockText(area, std::string(T("State: ", "状态：")) + state.name.get(),
                                ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(area, T("Set from code", "由代码设置"));
    input->on_text_input([&state, this, input](const client::TextEvent& event) {
      if (event.capture_phase()) {
        return;
      }
      const auto current = input->value();
      const std::string text = current.ok() ? current.value() : std::string(event.text);
      state.name.set(text);
      summary_name_ = text;
    });
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.name.set("wenyi");
      summary_name_ = "wenyi";
    });
    KeepSubscription(ui::bind_value(*input, state.name));
    KeepSubscription(state.name.subscribe([this, label](const std::string& value) {
      label->text(std::string(T("State: ", "状态：")) + value);
    }));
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
    KeepSubscription(state.checked.subscribe([this, label](bool value) {
      label->text(std::string(T("Checked: ", "已勾选：")) + TrueFalse(value));
    }));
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
  }

  void BuildBindProgressDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* progress = Keep<ui::ProgressBar>(area, state.progress.get());
    auto* range = Keep<ui::Range>(area, state.progress.get(), 0.0, 1.0, 0.01);
    auto* label = KeepBlockText(
        area, std::string(T("Value: ", "值：")) + FormatNumber(state.progress.get(), 2),
        ui::TextRole::kBody);
    range->on_change([&state, this](double value) {
      state.progress.set(value);
      summary_progress_ = value;
    });
    KeepSubscription(ui::bind_progress(*progress, state.progress));
    KeepSubscription(ui::bind_value(*range, state.progress));
    KeepSubscription(state.progress.subscribe([this, label](double value) {
      label->text(std::string(T("Value: ", "值：")) + FormatNumber(value, 2));
    }));
  }

  void BuildBindCountDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* badge = Keep<ui::Badge>(*row, "0");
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
  }

  void BuildBindEnabledDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, T("Target enabled", "启用目标"), state.checked.get());
    auto* button = Keep<ui::Button>(area, T("Controlled button", "受控按钮"));
    auto* label =
        KeepBlockText(area, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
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
  }

  void BuildBindVisibleDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    state.checked.set(true);
    auto* checkbox = Keep<ui::Checkbox>(area, T("Target visible", "显示目标"), state.checked.get());
    auto* label = KeepBlockText(area, T("Controlled text", "受控文本"), ui::TextRole::kBody);
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_visible(*label, state.checked));
  }

  void BuildAppSupportsDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    const auto status_text = [this]() {
      return std::string(T("Store feature supported: ", "Store 特性支持：")) +
             T(wy_app_supports(WY_APP_FEATURE_STORE) != 0 ? "yes" : "no",
               wy_app_supports(WY_APP_FEATURE_STORE) != 0 ? "是" : "否");
    };
    auto* label = Keep<ui::Text>(*row, status_text(), ui::TextRole::kBody);
    auto* probe = Keep<ui::Button>(*row, T("Check runtime feature", "检查运行时特性"));
    probe->on_activate(
        [label, status_text](const client::ComponentEvent&) { label->text(status_text()); });
  }

  void BuildDiagnosticsSchemaVersionDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    const auto schema_text = [this]() {
      return std::string(T("Diagnostics schema: ", "诊断架构版本：")) +
             std::to_string(wy_diagnostics_schema_version());
    };
    auto* label = Keep<ui::Text>(*row, schema_text(), ui::TextRole::kBody);
    auto* probe = Keep<ui::Button>(*row, T("Read diagnostics schema", "读取诊断架构版本"));
    probe->on_activate(
        [label, schema_text](const client::ComponentEvent&) { label->text(schema_text()); });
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
  std::vector<std::pair<ui::ScrollView*, ui::Text*>> page_scroll_status_;
  std::vector<std::pair<ui::ScrollArea*, ui::Text*>> page_scroll_area_status_;
  std::vector<std::unique_ptr<DemoState>> page_demo_states_;
  std::vector<ui::Spinner*> page_spinners_;
  std::vector<ui::ProgressBar*> page_progress_bars_;
  std::vector<ui::Notification*> page_notifications_;
  std::vector<ui::Subscription> page_subscriptions_;
  std::vector<client::Subscription> page_client_subscriptions_;

  ui::Input* probe_input_ = nullptr;
  ui::TextArea* probe_text_area_ = nullptr;
  ui::Button* probe_button_ = nullptr;
  DemoState* probe_button_state_ = nullptr;
  ui::Checkbox* probe_checkbox_ = nullptr;
  ui::Radio* probe_radio_b_ = nullptr;
  ui::Toggle* probe_toggle_ = nullptr;
  ui::Range* probe_range_ = nullptr;
  ui::List* probe_list_ = nullptr;
  ui::ScrollView* probe_scroll_view_ = nullptr;
  ui::ScrollArea* probe_scroll_area_ = nullptr;
  ui::ScrollBar* probe_scroll_bar_ = nullptr;
  ui::Tooltip* probe_tooltip_ = nullptr;
  ui::Modal* probe_modal_ = nullptr;
  ui::Text* probe_modal_status_ = nullptr;
  ui::Notification* probe_notification_ = nullptr;
  ui::Button* probe_window_open_button_ = nullptr;
  ui::Button* probe_window_close_button_ = nullptr;
  ui::Text* probe_window_status_ = nullptr;
  ui::Text* multi_window_status_ = nullptr;

  std::unique_ptr<ui::Window> secondary_window_;
  std::unique_ptr<SecondaryWindowContent> secondary_content_;
  bool secondary_close_requested_ = false;
  std::string multi_window_message_;

  wy_context* texture_context_ = nullptr;
  wy_texture github_texture_ = 0;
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
  if (!headless && options.renderer == "auto") {
    app_options.renderer = WY_RENDERER_GPU;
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
