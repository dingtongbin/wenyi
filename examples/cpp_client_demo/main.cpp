// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Official C++ client API browser.
//
// This demo is a plain capability probe for the public API surface:
//   - the left pane is a category navigator built from native ScrollView +
//     Button components;
//   - the Overview page lists every category with counts and bilingual
//     descriptions;
//   - each category page renders every entry in that category inline, with a
//     live native demo where the entry is demonstrable.
//
// There is no theme, no design-system layer, no private framework access and no
// demo-local drawing. The catalog is generated from the public headers by
// tools/generate_demo_api_catalog.py and checked by
// tools/check_demo_api_coverage.py.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "api_catalog.hpp"
#include "wenyi/client/client.hpp"
#include "wenyi/ui/ui.hpp"
#include "wenyi/wenyi_app.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

using namespace wenyi;

struct Options {
  bool headless = false;
  bool scroll_probe = false;
  int frames = 0;
  double seconds = 0.0;
  std::string capture;
  std::string tree;
  std::string category;
  float scale = 0.0f;
  float scroll = 0.0f;
  std::string renderer = "auto";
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
    } else if (arg == "--scale") {
      options.scale = std::max(0.0f, static_cast<float>(std::atof(next("0").c_str())));
    } else if (arg == "--scroll") {
      options.scroll = std::max(0.0f, static_cast<float>(std::atof(next("0").c_str())));
    } else if (arg == "--renderer") {
      options.renderer = next("auto");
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

class DemoListModel final : public ui::ListModel {
 public:
  uint32_t count() const override { return 8; }

  ui::ListItem item(uint32_t index) const override {
    ui::ListItem result;
    result.text = "List item " + std::to_string(index + 1);
    result.a11y_name = result.text;
    result.height = 24.0f;
    result.role = client::A11yRole::kListItem;
    return result;
  }
};

// Every inline demo owns one DemoState. State and subscriptions must never be
// shared between demos on a category page.
struct DemoState {
  ui::State<int> clicks{0};
  ui::State<std::string> name{"World"};
  ui::State<bool> checked{false};
  ui::State<double> progress{0.35};
  ui::State<int64_t> count{0};
  ui::State<bool> selected{false};
};

class ApiBrowser {
 public:
  explicit ApiBrowser(ui::Element& root) : root_(&root) {
    BuildChrome();
    BuildSidebar();
    BuildDetail();
    ShowOverview();
  }

  void tick(double dt) {
    for (ui::Spinner* spinner : page_spinners_) {
      spinner->tick(dt);
    }
    for (auto& scroll : page_scroll_views_) {
      scroll->sync();
    }
    if (sidebar_scroll_ != nullptr) {
      sidebar_scroll_->sync();
    }
    if (detail_scroll_ != nullptr) {
      detail_scroll_->sync();
    }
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
        ShowCategory(category.name);
        return;
      }
    }
    for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
      if (key == wenyi_demo::kApiEntries[index].id) {
        ShowCategory(wenyi_demo::kApiEntries[index].category);
        return;
      }
    }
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

 private:
  static wenyi::client::Style root_row_style() {
    return client::Style{}
        .display(client::Display::kRow)
        .width_percent(100.0f)
        .height_percent(100.0f)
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
        .height(140.0f)
        .flex_shrink(0.0f);
  }

  static client::Style overlay_style() {
    return client::Style{}.left(24.0f).top(24.0f).padding(8.0f).gap(6.0f);
  }

  void BuildChrome() {
    auto row = std::make_unique<ui::Row>(*root_, root_row_style());
    row_ = std::move(row);
  }

  void BuildSidebar() {
    wenyi::client::Style sidebar_style;
    sidebar_style.width(320.0f).height_percent(100.0f).flex_shrink(0.0f);
    sidebar_scroll_ = std::make_unique<ui::ScrollView>(*row_, 0.0f, sidebar_style);
    split_ = std::make_unique<ui::Divider>(*row_, true);

    ui::Element& content = sidebar_scroll_->content();
    // Leave a small gutter on the right so the menu buttons do not touch the
    // client-owned scroll track/thumb.
    content.padding(8.0f, 20.0f, 8.0f, 8.0f).gap(4.0f);

    auto overview = std::make_unique<ui::Button>(content, "Overview");
    overview->on_activate([this](const client::ComponentEvent&) { RequestOverview(); });
    sidebar_buttons_.push_back(std::move(overview));

    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      const std::string name = category.name;
      if (name == "Overview") {
        continue;
      }
      auto button = std::make_unique<ui::Button>(
          content, name + " (" + std::to_string(CountCategory(name)) + ")");
      button->on_activate([this, name](const client::ComponentEvent&) { RequestCategory(name); });
      sidebar_buttons_.push_back(std::move(button));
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

  const wenyi_demo::ApiEntry* FindEntry(std::string_view id) const {
    for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
      if (id == wenyi_demo::kApiEntries[index].id) {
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
    (void)root_->ui().context().post([this, name = std::move(name)]() { ShowCategory(name); });
  }

  void ShowOverview() {
    BeginPage();
    if (const wenyi_demo::ApiEntry* overview = FindEntry("overview")) {
      KeepBlockText(*page_mount_, overview->display, ui::TextRole::kTitle);
      KeepBlockText(*page_mount_, overview->summary_zh, ui::TextRole::kBody);
      KeepBlockText(*page_mount_, overview->summary_en, ui::TextRole::kBody);
      const std::vector<std::string> api_lines = SplitLines(overview->api);
      for (const std::string& line : api_lines) {
        KeepBlockText(*page_mount_, line, ui::TextRole::kCaption);
      }
      Keep<ui::Divider>(*page_mount_);
    }

    KeepBlockText(*page_mount_, "Categories", ui::TextRole::kTitle);
    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      const std::string name = category.name;
      if (name == "Overview") {
        continue;
      }
      auto* section = Keep<ui::Column>(*page_mount_, section_style());
      auto* button =
          Keep<ui::Button>(*section, name + " (" + std::to_string(CountCategory(name)) + ")");
      button->on_activate([this, name](const client::ComponentEvent&) { RequestCategory(name); });
      KeepBlockText(*section,
                    std::string(category.title_zh) + " / " + std::string(category.title_en),
                    ui::TextRole::kCaption);
      KeepBlockText(*section, category.summary_zh, ui::TextRole::kBody);
      KeepBlockText(*section, category.summary_en, ui::TextRole::kBody);
      Keep<ui::Divider>(*section);
    }
    ResetDetailScroll();
  }

  void ShowCategory(std::string_view name) {
    BeginPage();
    const wenyi_demo::ApiCategory* category = FindCategory(name);
    KeepBlockText(*page_mount_, std::string(name), ui::TextRole::kTitle);
    if (category != nullptr) {
      KeepBlockText(*page_mount_,
                    std::string(category->title_zh) + " / " + std::string(category->title_en),
                    ui::TextRole::kCaption);
      KeepBlockText(*page_mount_, category->summary_zh, ui::TextRole::kBody);
      KeepBlockText(*page_mount_, category->summary_en, ui::TextRole::kBody);
    }
    KeepBlockText(*page_mount_, std::to_string(CountCategory(name)) + " entries in this category.",
                  ui::TextRole::kCaption);
    Keep<ui::Divider>(*page_mount_);

    for (size_t index = 0; index < wenyi_demo::kApiEntryCount; ++index) {
      const wenyi_demo::ApiEntry& entry = wenyi_demo::kApiEntries[index];
      if (name != entry.category) {
        continue;
      }
      BuildEntrySection(entry);
    }
    ResetDetailScroll();
  }

  void BuildEntrySection(const wenyi_demo::ApiEntry& entry) {
    auto* section = Keep<ui::Column>(*page_mount_, section_style());
    KeepBlockText(*section, entry.display, ui::TextRole::kBody);
    KeepBlockText(*section, entry.summary_zh, ui::TextRole::kBody);
    KeepBlockText(*section, entry.summary_en, ui::TextRole::kBody);

    KeepBlockText(*section, "API", ui::TextRole::kCaption);
    const std::vector<std::string> api_lines = SplitLines(entry.api);
    for (const std::string& line : api_lines) {
      KeepBlockText(*section, line, ui::TextRole::kCaption);
    }

    if (entry.demo) {
      KeepBlockText(*section, "Live demo", ui::TextRole::kCaption);
      BuildDemo(*section, entry.id);
    } else {
      KeepBlockText(*section, "API-only entry. No live component demo.", ui::TextRole::kCaption);
    }
    Keep<ui::Divider>(*section);
  }

  void CleanupPage() {
    page_subscriptions_.clear();
    page_scroll_views_.clear();
    page_elements_.clear();
    page_demo_states_.clear();
    page_spinners_.clear();
    for (auto& overlay : page_overlays_) {
      if (*overlay) {
        overlay->destroy();
      }
    }
    page_overlays_.clear();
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

  DemoState& NewDemoState() {
    auto state = std::make_unique<DemoState>();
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
    } else if (id == "wy_app_supports") {
      BuildAppSupportsDemo(area);
    } else if (id == "wy_diagnostics_schema_version") {
      BuildDiagnosticsSchemaVersionDemo(area);
    } else {
      Keep<ui::Text>(area, "No live demo registered for this entry.", ui::TextRole::kCaption);
    }
  }

  void BuildComponentDemo(ui::Element& area) {
    auto* component = Keep<ui::Component>(area, section_style());
    Keep<ui::Text>(*component, "Generic Component host (native type 1).", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(*component, row_style());
    Keep<ui::Button>(*row, "Child button");
    Keep<ui::Text>(*row, "Nested in Component.", ui::TextRole::kBody);
  }

  void BuildContainerDemo(ui::Element& area) {
    auto* container = Keep<ui::Container>(area, section_style());
    Keep<ui::Text>(*container, "Container groups nested layout.", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(*container, row_style());
    Keep<ui::Text>(*row, "Row child", ui::TextRole::kBody);
    Keep<ui::Button>(*row, "Action");
    auto* column = Keep<ui::Column>(*container, section_style());
    Keep<ui::Text>(*column, "Column child", ui::TextRole::kBody);
    Keep<ui::Checkbox>(*column, "Nested checkbox");
  }

  void BuildRowDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    Keep<ui::Text>(*row, "Row child 1", ui::TextRole::kBody);
    Keep<ui::Button>(*row, "Row button");
    Keep<ui::Text>(*row, "Row child 3", ui::TextRole::kBody);
  }

  void BuildColumnDemo(ui::Element& area) {
    auto* column = Keep<ui::Column>(area, section_style());
    Keep<ui::Text>(*column, "Column child 1", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(*column, row_style());
    Keep<ui::Button>(*row, "Nested row button");
    Keep<ui::Text>(*row, "Nested row text", ui::TextRole::kBody);
    Keep<ui::Text>(*column, "Column child 3", ui::TextRole::kBody);
  }

  void BuildSlotDemo(ui::Element& area) {
    auto* header = Keep<ui::Slot>(area, "header", section_style());
    Keep<ui::Text>(*header, "Named header slot", ui::TextRole::kBody);
    auto* body = Keep<ui::Slot>(area, "body", section_style());
    Keep<ui::Text>(*body, "Named body slot", ui::TextRole::kBody);
    Keep<ui::Button>(*body, "Slot action");
  }

  void BuildDividerDemo(ui::Element& area) {
    Keep<ui::Text>(area, "Above the horizontal divider.", ui::TextRole::kBody);
    Keep<ui::Divider>(area);
    Keep<ui::Text>(area, "Below the horizontal divider.", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    row->height(60.0f);
    Keep<ui::Text>(*row, "Left", ui::TextRole::kBody);
    Keep<ui::Divider>(*row, true);
    Keep<ui::Text>(*row, "Right", ui::TextRole::kBody);
  }

  void BuildSpacerDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    Keep<ui::Text>(*row, "Left text", ui::TextRole::kBody);
    Keep<ui::Spacer>(*row, 80.0f, false);
    Keep<ui::Text>(*row, "Right text", ui::TextRole::kBody);
  }

  void BuildFocusScopeDemo(ui::Element& area) {
    auto* scope = Keep<ui::FocusScope>(area, section_style());
    auto* first = Keep<ui::Button>(*scope, "First focusable");
    auto* second = Keep<ui::Button>(*scope, "Second focusable");
    scope->add_focusable(*first);
    scope->add_focusable(*second);
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* focus_first = Keep<ui::Button>(*controls, "Focus first");
    auto* focus_next = Keep<ui::Button>(*controls, "Focus next");
    focus_first->on_activate([scope](const client::ComponentEvent&) { scope->focus_first(); });
    focus_next->on_activate([scope](const client::ComponentEvent&) { scope->focus_next(); });
  }

  void BuildOverlayDemo(ui::Element& area) {
    auto* stage = Keep<ui::Container>(area, stage_style());
    Keep<ui::Text>(*stage, "Base layer content.", ui::TextRole::kBody);
    auto* overlay = Keep<ui::Overlay>(*stage, overlay_style());
    Keep<ui::Text>(*overlay, "Overlay layer content.", ui::TextRole::kBody);
    Keep<ui::Button>(*overlay, "Overlay button");
  }

  void BuildTextDemo(ui::Element& area) {
    Keep<ui::Text>(area, "Caption role", ui::TextRole::kCaption);
    Keep<ui::Text>(area, "Body role renders ordinary prose.", ui::TextRole::kBody);
    Keep<ui::Text>(area, "Title role", ui::TextRole::kTitle);
    Keep<ui::Text>(area, "Display role", ui::TextRole::kDisplay);
  }

  void BuildButtonDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = Keep<ui::Text>(area, "Clicks: 0", ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(area, "Click me");
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(
        state.clicks, [label](int value) { label->text("Clicks: " + std::to_string(value)); }));
  }

  void BuildIconButtonDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* label = Keep<ui::Text>(*row, "Count: 0", ui::TextRole::kBody);
    auto* button = Keep<ui::IconButton>(*row, "+", 32.0f);
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(
        state.clicks, [label](int value) { label->text("Count: " + std::to_string(value)); }));
  }

  void BuildInputDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* input = Keep<ui::Input>(area, "Type a name");
    auto* label = Keep<ui::Text>(area, "Value: World", ui::TextRole::kBody);
    input->on_text_input([&state, this](const client::TextEvent& event) {
      state.name.set(std::string(event.text));
      summary_name_ = event.text;
    });
    KeepSubscription(ui::bind_value(*input, state.name));
    KeepSubscription(state.name.subscribe(
        [label](const std::string& value) { label->text("Value: " + value); }));
  }

  void BuildTextAreaDemo(ui::Element& area) {
    auto* editor = Keep<ui::TextArea>(area, "Type notes");
    auto* label = Keep<ui::Text>(area, "Length: 0", ui::TextRole::kBody);
    editor->on_text_input([label](const client::TextEvent& event) {
      label->text("Length: " + std::to_string(event.text.size()));
    });
  }

  void BuildCheckboxDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, "Enable option", false);
    auto* label = Keep<ui::Text>(area, "Checked: false", ui::TextRole::kBody);
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(state.checked.subscribe([label](bool value) {
      label->text(std::string("Checked: ") + (value ? "true" : "false"));
    }));
  }

  void BuildRadioDemo(ui::Element& area) {
    auto* label = Keep<ui::Text>(area, "Selected: A", ui::TextRole::kBody);
    auto* first = Keep<ui::Radio>(area, "Option A", true, 7);
    auto* second = Keep<ui::Radio>(area, "Option B", false, 7);
    const auto refresh = [label, first, second]() {
      label->text(std::string("Selected: ") + (first->selected() ? "A" : "B"));
      (void)second;
    };
    first->on_select([refresh](int64_t) { refresh(); });
    second->on_select([refresh](int64_t) { refresh(); });
  }

  void BuildToggleDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* toggle = Keep<ui::Toggle>(area, "Toggle option", false);
    auto* label = Keep<ui::Text>(area, "Toggle: false", ui::TextRole::kBody);
    toggle->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*toggle, state.checked));
    KeepSubscription(state.checked.subscribe([label](bool value) {
      label->text(std::string("Toggle: ") + (value ? "true" : "false"));
    }));
  }

  void BuildRangeDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = Keep<ui::Text>(area, "Value: 0.35", ui::TextRole::kBody);
    auto* range = Keep<ui::Range>(area, state.progress.get(), 0.0, 1.0, 0.01);
    range->on_change([&state, this](double value) {
      state.progress.set(value);
      summary_progress_ = value;
    });
    KeepSubscription(ui::bind_value(*range, state.progress));
    KeepSubscription(state.progress.subscribe([label](double value) {
      char buffer[64] = {};
      std::snprintf(buffer, sizeof(buffer), "Value: %.2f", value);
      label->text(buffer);
    }));
  }

  void BuildBadgeDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* badge = Keep<ui::Badge>(*row, "0");
    badge->count(0);
    auto* label = Keep<ui::Text>(*row, "Count: 0", ui::TextRole::kBody);
    auto* add = Keep<ui::Button>(*row, "+1");
    add->on_activate([&state](const client::ComponentEvent&) {
      state.count.update([](int64_t value) { return value + 1; });
    });
    KeepSubscription(ui::bind_count(*badge, state.count));
    KeepSubscription(state.count.subscribe(
        [label](int64_t value) { label->text("Count: " + std::to_string(value)); }));
  }

  void BuildProgressBarDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* progress = Keep<ui::ProgressBar>(area, state.progress.get());
    KeepSubscription(ui::bind_progress(*progress, state.progress));
    auto* row = Keep<ui::Row>(area, row_style());
    auto* less = Keep<ui::Button>(*row, "-0.1");
    auto* more = Keep<ui::Button>(*row, "+0.1");
    less->on_activate([&state, this](const client::ComponentEvent&) {
      state.progress.update([](double value) { return std::max(0.0, value - 0.1); });
      summary_progress_ = state.progress.get();
    });
    more->on_activate([&state, this](const client::ComponentEvent&) {
      state.progress.update([](double value) { return std::min(1.0, value + 0.1); });
      summary_progress_ = state.progress.get();
    });
  }

  void BuildSpinnerDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    page_spinners_.push_back(Keep<ui::Spinner>(*row, 28.0f));
    Keep<ui::Text>(*row, "The host advances the spinner with tick(dt).", ui::TextRole::kBody);
  }

  void BuildListDemo(ui::Element& area) {
    auto* label = Keep<ui::Text>(area, "Selected: none", ui::TextRole::kBody);
    auto* list = Keep<ui::List>(area, 120.0f, 24.0f);
    auto model = std::make_shared<DemoListModel>();
    list->data_source(model);
    (void)list->on_selection_changed([label](const client::ComponentEvent& event) {
      label->text("Selected index: " + std::to_string(event.payload.i64));
    });
    list->select(0);
  }

  void BuildScrollViewDemo(ui::Element& area) {
    ui::ScrollView* scroll = KeepScroll(area, 120.0f);
    scroll->viewport().width_percent(100.0f);
    for (int index = 1; index <= 14; ++index) {
      Keep<ui::Text>(scroll->content(), "ScrollView row " + std::to_string(index),
                     ui::TextRole::kBody);
    }
    scroll->sync();
  }

  void BuildScrollAreaDemo(ui::Element& area) {
    auto* scroll = Keep<ui::ScrollArea>(area, 120.0f);
    for (int index = 1; index <= 14; ++index) {
      Keep<ui::Text>(*scroll, "ScrollArea row " + std::to_string(index), ui::TextRole::kBody);
    }
  }

  void BuildScrollBarDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    row->height(140.0f);
    auto* bar = Keep<ui::ScrollBar>(*row, true, 25.0, 0.0, 100.0);
    auto* label = Keep<ui::Text>(*row, "Value: 25", ui::TextRole::kBody);
    bar->on_change([label](double value) {
      char buffer[64] = {};
      std::snprintf(buffer, sizeof(buffer), "Value: %.0f", value);
      label->text(buffer);
    });
    auto* columns = Keep<ui::Column>(*row, section_style());
    auto* up = Keep<ui::Button>(*columns, "Increment");
    auto* down = Keep<ui::Button>(*columns, "Decrement");
    up->on_activate([bar](const client::ComponentEvent&) { bar->increment(); });
    down->on_activate([bar](const client::ComponentEvent&) { bar->decrement(); });
  }

  void BuildTooltipDemo(ui::Element& area) {
    auto* anchor = Keep<ui::Button>(area, "Hover or click for tooltip");
    auto owned = std::make_unique<ui::Tooltip>(*root_, "Tooltip text");
    ui::Tooltip* tooltip = owned.get();
    page_overlays_.push_back(std::move(owned));
    tooltip->anchor(*anchor);
    anchor->on_activate([tooltip](const client::ComponentEvent&) { tooltip->show(); });
  }

  void BuildModalDemo(ui::Element& area) {
    auto owned = std::make_unique<ui::Modal>(*root_, "Demo modal", "A native modal dialog.");
    ui::Modal* modal = owned.get();
    page_overlays_.push_back(std::move(owned));
    auto* row = Keep<ui::Row>(area, row_style());
    auto* open = Keep<ui::Button>(*row, "Open modal");
    open->on_activate([modal](const client::ComponentEvent&) { modal->open(true); });
    auto* close = Keep<ui::Button>(*row, "Close modal");
    close->on_activate([modal](const client::ComponentEvent&) { modal->open(false); });
  }

  void BuildNotificationDemo(ui::Element& area) {
    auto owned = std::make_unique<ui::Notification>(*root_, "Notification shown");
    ui::Notification* notification = owned.get();
    page_overlays_.push_back(std::move(owned));
    auto* row = Keep<ui::Row>(area, row_style());
    auto* show = Keep<ui::Button>(*row, "Show notification");
    show->on_activate([notification](const client::ComponentEvent&) { notification->show(); });
    auto* hide = Keep<ui::Button>(*row, "Hide notification");
    hide->on_activate([notification](const client::ComponentEvent&) { notification->hide(); });
  }

  void BuildStateDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = Keep<ui::Text>(area, "Value: 0", ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* plus = Keep<ui::Button>(*row, "+1");
    auto* minus = Keep<ui::Button>(*row, "-1");
    plus->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    minus->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return std::max(0, value - 1); });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(
        state.clicks, [label](int value) { label->text("Value: " + std::to_string(value)); }));
  }

  void BuildBindDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = Keep<ui::Text>(area, "Clicks: 0", ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(area, "Increment");
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(
        state.clicks, [label](int value) { label->text("Clicks: " + std::to_string(value)); }));
  }

  void BuildBindTextDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label = Keep<ui::Text>(area, state.name.get(), ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(area, row_style());
    auto* first = Keep<ui::Button>(*row, "Set alpha");
    auto* second = Keep<ui::Button>(*row, "Set beta");
    first->on_activate([&state](const client::ComponentEvent&) { state.name.set("alpha"); });
    second->on_activate([&state](const client::ComponentEvent&) { state.name.set("beta"); });
    KeepSubscription(ui::bind_text(*label, state.name));
  }

  void BuildBindValueDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* input = Keep<ui::Input>(area, "Bound value");
    auto* label = Keep<ui::Text>(area, "State: World", ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(area, "Set from code");
    input->on_text_input([&state, this](const client::TextEvent& event) {
      state.name.set(std::string(event.text));
      summary_name_ = event.text;
    });
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.name.set("wenyi");
      summary_name_ = "wenyi";
    });
    KeepSubscription(ui::bind_value(*input, state.name));
    KeepSubscription(state.name.subscribe(
        [label](const std::string& value) { label->text("State: " + value); }));
  }

  void BuildBindCheckedDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, "Bound checkbox", state.checked.get());
    auto* toggle = Keep<ui::Toggle>(area, "Bound toggle", state.checked.get());
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    toggle->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_checked(*toggle, state.checked));
  }

  void BuildBindSelectedDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* first = Keep<ui::Radio>(area, "Selected option", state.selected.get(), 21);
    first->on_select([&state](int64_t) { state.selected.set(true); });
    auto* button = Keep<ui::Button>(area, "Toggle selection");
    button->on_activate([&state](const client::ComponentEvent&) {
      state.selected.update([](bool value) { return !value; });
    });
    KeepSubscription(ui::bind_selected(*first, state.selected));
  }

  void BuildBindProgressDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* progress = Keep<ui::ProgressBar>(area, state.progress.get());
    auto* range = Keep<ui::Range>(area, state.progress.get(), 0.0, 1.0, 0.01);
    range->on_change([&state, this](double value) {
      state.progress.set(value);
      summary_progress_ = value;
    });
    KeepSubscription(ui::bind_progress(*progress, state.progress));
    KeepSubscription(ui::bind_value(*range, state.progress));
  }

  void BuildBindCountDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* badge = Keep<ui::Badge>(*row, "0");
    badge->count(0);
    auto* add = Keep<ui::Button>(*row, "+1");
    auto* reset = Keep<ui::Button>(*row, "Reset");
    add->on_activate([&state](const client::ComponentEvent&) {
      state.count.update([](int64_t value) { return value + 1; });
    });
    reset->on_activate([&state](const client::ComponentEvent&) { state.count.set(0); });
    KeepSubscription(ui::bind_count(*badge, state.count));
  }

  void BuildBindEnabledDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, "Target enabled", state.checked.get());
    auto* button = Keep<ui::Button>(area, "Controlled button");
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_enabled(*button, state.checked));
  }

  void BuildBindVisibleDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, "Target visible", state.checked.get());
    auto* label = Keep<ui::Text>(area, "Controlled text", ui::TextRole::kBody);
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_visible(*label, state.checked));
  }

  void BuildAppSupportsDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    const auto supported_text = []() {
      return std::string("Store feature supported: ") +
             (wy_app_supports(WY_APP_FEATURE_STORE) != 0 ? "yes" : "no");
    };
    auto* label = Keep<ui::Text>(*row, supported_text(), ui::TextRole::kBody);
    auto* probe = Keep<ui::Button>(*row, "Check runtime feature");
    probe->on_activate([label, supported_text](const client::ComponentEvent&) {
      label->text(supported_text());
    });
  }

  void BuildDiagnosticsSchemaVersionDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    const auto schema_text = []() {
      return "Diagnostics schema: " + std::to_string(wy_diagnostics_schema_version());
    };
    auto* label = Keep<ui::Text>(*row, schema_text(), ui::TextRole::kBody);
    auto* probe = Keep<ui::Button>(*row, "Read diagnostics schema");
    probe->on_activate([label, schema_text](const client::ComponentEvent&) {
      label->text(schema_text());
    });
  }

  ui::Element* root_ = nullptr;
  std::unique_ptr<ui::Row> row_;
  std::unique_ptr<ui::ScrollView> sidebar_scroll_;
  std::vector<std::unique_ptr<ui::Button>> sidebar_buttons_;
  std::unique_ptr<ui::Divider> split_;
  std::unique_ptr<ui::ScrollView> detail_scroll_;
  std::unique_ptr<ui::Column> page_mount_;

  std::vector<std::unique_ptr<ui::Element>> page_elements_;
  std::vector<std::unique_ptr<ui::Element>> page_overlays_;
  std::vector<std::unique_ptr<ui::ScrollView>> page_scroll_views_;
  std::vector<std::unique_ptr<DemoState>> page_demo_states_;
  std::vector<ui::Spinner*> page_spinners_;
  std::vector<ui::Subscription> page_subscriptions_;

  int summary_clicks_ = 0;
  std::string summary_name_ = "World";
  double summary_progress_ = 0.35;
};

}  // namespace

int main(int argc, char** argv) {
  const Options options = ParseOptions(argc, argv);

  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 1180;
  app_options.height = 820;
  app_options.headless = options.headless;
  app_options.max_fps = 60;
  app_options.content_scale = options.scale;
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
  if (!options.headless && options.renderer == "auto") {
    app_options.renderer = WY_RENDERER_GPU;
  }

  auto app = wenyi::ui::Application::create(app_options);
  if (!app) {
    std::fprintf(stderr, "application failed: %s\n", app.error().message.c_str());
    return 1;
  }

  ui::WindowOptions window_options;
  window_options.native.title = "wenyi C++ API browser";
  window_options.native.width = 1180;
  window_options.native.height = 820;
  window_options.native.hidden = options.headless;

  auto window = app->create_window(window_options);
  if (!window) {
    std::fprintf(stderr, "window failed: %s\n", window.error().message.c_str());
    return 2;
  }

  auto root = window->root();
  ApiBrowser browser(root);
  if (!options.category.empty()) {
    browser.open_category(options.category);
  }

  ui::RunOptions run;
  run.max_frames = options.frames > 0 ? options.frames : (options.headless ? 3 : 0);
  run.max_seconds = options.seconds;
  run.present = !options.headless;
  bool scroll_probe_done = false;
  bool scroll_probe_failed = false;
  int scroll_probe_frames = 0;
  run.on_frame = [&](double dt) {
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
  if (scroll_probe_failed) {
    std::fprintf(stderr, "scroll probe failed\n");
    return 7;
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

  std::printf("client demo: %s headless=%d\n", browser.summary().c_str(), options.headless ? 1 : 0);
  return code;
}
