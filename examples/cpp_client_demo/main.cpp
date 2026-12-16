// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Official C++ client API browser.
//
// This demo is a plain capability probe for the public API surface:
//   - the top navigation bar links to the project GitHub page and switches the
//     whole page between English and Chinese;
//   - the left pane is a category navigator built from native ScrollView +
//     Button components;
//   - pages show one language at a time (English by default);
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

class DemoListModel final : public ui::ListModel {
 public:
  explicit DemoListModel(bool chinese) : chinese_(chinese) {}

  uint32_t count() const override { return 8; }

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
};

class ApiBrowser {
 public:
  explicit ApiBrowser(ui::Element& root, ui::Window* window) : root_(&root), window_(window) {
    BuildChrome();
    BuildSidebar();
    BuildDetail();
    ShowOverview();
  }

  ~ApiBrowser() {
    if (texture_context_ != nullptr && github_texture_ != 0) {
      wy_texture_release(texture_context_, github_texture_);
    }
  }

  void toggle_language() { ToggleLanguage(); }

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
  const char* T(const char* en, const char* zh) const { return chinese_ ? zh : en; }

  const char* EntrySummary(const wenyi_demo::ApiEntry& entry) const {
    return chinese_ ? entry.summary_zh : entry.summary_en;
  }

  const char* CategorySummary(const wenyi_demo::ApiCategory& category) const {
    return chinese_ ? category.summary_zh : category.summary_en;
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

  std::string CategoryButtonLabel(const wenyi_demo::ApiCategory& category) const {
    return CategoryLabel(category) + " (" + std::to_string(CountCategory(category.name)) + ")";
  }

  void OpenProjectPage() const {
#if defined(_WIN32)
    // Use the shell directly instead of spawning cmd.exe on the UI thread.
    constexpr int kShowNormal = 1;
    const std::intptr_t result = ShellExecuteW(
        nullptr, L"open", L"https://github.com/dingtongbin/wenyi", nullptr, nullptr, kShowNormal);
    (void)result;
#else
    static constexpr const char* kProjectUrl = "https://github.com/dingtongbin/wenyi";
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
      nav_title_->text(T("wenyi C++ API Browser", "wenyi C++ API 浏览器"));
    }
    if (language_button_ != nullptr) {
      language_button_->label(T("English", "中文"));
    }
    if (github_button_ != nullptr) {
      github_button_->a11y(client::A11yRole::kButton, T("GitHub repository", "GitHub 仓库"));
    }
    if (window_ != nullptr) {
      (void)window_->set_title(T("wenyi C++ API Browser", "wenyi C++ API 浏览器"));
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
        .height(140.0f)
        .flex_shrink(0.0f);
  }

  static client::Style overlay_style() {
    return client::Style{}.left(24.0f).top(24.0f).padding(8.0f).gap(6.0f);
  }

  void BuildChrome() {
    shell_ = std::make_unique<ui::Column>(*root_, shell_style());
    nav_bar_ = std::make_unique<ui::Row>(*shell_, nav_bar_style());
    nav_title_ = std::make_unique<ui::Text>(
        *nav_bar_, T("wenyi C++ API Browser", "wenyi C++ API 浏览器"), ui::TextRole::kTitle);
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

  void BuildSidebar() {
    if (sidebar_scroll_ == nullptr) {
      wenyi::client::Style sidebar_style;
      sidebar_style.width(320.0f).height_percent(100.0f).flex_shrink(0.0f);
      sidebar_scroll_ = std::make_unique<ui::ScrollView>(*row_, 0.0f, sidebar_style);
      split_ = std::make_unique<ui::Divider>(*row_, true);
    }
    for (auto& button : sidebar_buttons_) {
      if (button) {
        button->destroy();
      }
    }
    sidebar_buttons_.clear();
    ui::Element& content = sidebar_scroll_->content();
    // Leave a small gutter on the right so the menu buttons do not touch the
    // client-owned scroll track/thumb.
    content.padding(8.0f, 20.0f, 8.0f, 8.0f).gap(4.0f);

    auto overview = std::make_unique<ui::Button>(content, T("Overview", "概览"));
    overview->on_activate([this](const client::ComponentEvent&) { RequestOverview(); });
    sidebar_buttons_.push_back(std::move(overview));

    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      const std::string name = category.name;
      if (name == "Overview") {
        continue;
      }
      auto button = std::make_unique<ui::Button>(content, CategoryButtonLabel(category));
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
    current_category_.clear();
    BeginPage();
    if (const wenyi_demo::ApiEntry* overview = FindEntry("overview")) {
      KeepBlockText(*page_mount_, T("Overview", "概览"), ui::TextRole::kTitle);
      KeepBlockText(*page_mount_, EntrySummary(*overview), ui::TextRole::kBody);
      const std::vector<std::string> api_lines = SplitLines(overview->api);
      for (const std::string& line : api_lines) {
        KeepBlockText(*page_mount_, line, ui::TextRole::kCaption);
      }
      Keep<ui::Divider>(*page_mount_);
    }

    KeepBlockText(*page_mount_, T("Categories", "分类"), ui::TextRole::kTitle);
    for (const wenyi_demo::ApiCategory& category : wenyi_demo::kApiCategories) {
      const std::string name = category.name;
      if (name == "Overview") {
        continue;
      }
      auto* section = Keep<ui::Column>(*page_mount_, section_style());
      auto* button = Keep<ui::Button>(*section, CategoryButtonLabel(category));
      button->on_activate([this, name](const client::ComponentEvent&) { RequestCategory(name); });
      KeepBlockText(*section, CategorySummary(category), ui::TextRole::kBody);
      Keep<ui::Divider>(*section);
    }
    ResetDetailScroll();
  }

  void ShowCategory(std::string_view name) {
    current_category_ = std::string(name);
    BeginPage();
    const wenyi_demo::ApiCategory* category = FindCategory(name);
    KeepBlockText(*page_mount_, category != nullptr ? CategoryLabel(*category) : std::string(name),
                  ui::TextRole::kTitle);
    if (category != nullptr) {
      KeepBlockText(*page_mount_, CategorySummary(*category), ui::TextRole::kBody);
    }
    KeepBlockText(
        *page_mount_,
        std::to_string(CountCategory(name)) + T(" entries in this category.", " 个条目。"),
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
    auto* component = Keep<ui::Component>(area, section_style());
    Keep<ui::Text>(
        *component,
        T("Generic Component host (native type 1).", "通用 Component 宿主（原生类型 1）。"),
        ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(*component, row_style());
    Keep<ui::Button>(*row, T("Child button", "子按钮"));
    Keep<ui::Text>(*row, T("Nested in Component.", "嵌套在 Component 中。"), ui::TextRole::kBody);
  }

  void BuildContainerDemo(ui::Element& area) {
    auto* container = Keep<ui::Container>(area, section_style());
    Keep<ui::Text>(*container, T("Container groups nested layout.", "Container 组合嵌套布局。"),
                   ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(*container, row_style());
    Keep<ui::Text>(*row, T("Row child", "Row 子项"), ui::TextRole::kBody);
    Keep<ui::Button>(*row, T("Action", "操作"));
    auto* column = Keep<ui::Column>(*container, section_style());
    Keep<ui::Text>(*column, T("Column child", "Column 子项"), ui::TextRole::kBody);
    Keep<ui::Checkbox>(*column, T("Nested checkbox", "嵌套复选框"));
  }

  void BuildRowDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    Keep<ui::Text>(*row, T("Row child 1", "Row 子项 1"), ui::TextRole::kBody);
    Keep<ui::Button>(*row, T("Row button", "Row 按钮"));
    Keep<ui::Text>(*row, T("Row child 3", "Row 子项 3"), ui::TextRole::kBody);
  }

  void BuildColumnDemo(ui::Element& area) {
    auto* column = Keep<ui::Column>(area, section_style());
    Keep<ui::Text>(*column, T("Column child 1", "Column 子项 1"), ui::TextRole::kBody);
    auto* row = Keep<ui::Row>(*column, row_style());
    Keep<ui::Button>(*row, T("Nested row button", "嵌套 Row 按钮"));
    Keep<ui::Text>(*row, T("Nested row text", "嵌套 Row 文本"), ui::TextRole::kBody);
    Keep<ui::Text>(*column, T("Column child 3", "Column 子项 3"), ui::TextRole::kBody);
  }

  void BuildSlotDemo(ui::Element& area) {
    auto* header = Keep<ui::Slot>(area, "header", section_style());
    Keep<ui::Text>(*header, T("Named header slot", "命名 header 插槽"), ui::TextRole::kBody);
    auto* body = Keep<ui::Slot>(area, "body", section_style());
    Keep<ui::Text>(*body, T("Named body slot", "命名 body 插槽"), ui::TextRole::kBody);
    Keep<ui::Button>(*body, T("Slot action", "插槽操作"));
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
    auto* controls = Keep<ui::Row>(area, row_style());
    auto* focus_first = Keep<ui::Button>(*controls, T("Focus first", "聚焦第一个"));
    auto* focus_next = Keep<ui::Button>(*controls, T("Focus next", "聚焦下一个"));
    focus_first->on_activate([scope](const client::ComponentEvent&) { scope->focus_first(); });
    focus_next->on_activate([scope](const client::ComponentEvent&) { scope->focus_next(); });
  }

  void BuildOverlayDemo(ui::Element& area) {
    auto* stage = Keep<ui::Container>(area, stage_style());
    Keep<ui::Text>(*stage, T("Base layer content.", "基础层内容。"), ui::TextRole::kBody);
    auto* overlay = Keep<ui::Overlay>(*stage, overlay_style());
    Keep<ui::Text>(*overlay, T("Overlay layer content.", "覆盖层内容。"), ui::TextRole::kBody);
    Keep<ui::Button>(*overlay, T("Overlay button", "覆盖层按钮"));
  }

  void BuildTextDemo(ui::Element& area) {
    Keep<ui::Text>(area, T("Caption role", "说明文字角色"), ui::TextRole::kCaption);
    Keep<ui::Text>(area, T("Body role renders ordinary prose.", "正文角色渲染普通文本。"),
                   ui::TextRole::kBody);
    Keep<ui::Text>(area, T("Title role", "标题角色"), ui::TextRole::kTitle);
    Keep<ui::Text>(area, T("Display role", "展示角色"), ui::TextRole::kDisplay);
  }

  void BuildButtonDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label =
        Keep<ui::Text>(area, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(area, T("Click me", "点我"));
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Clicks: ", "点击次数：")) + std::to_string(value));
    }));
  }

  void BuildIconButtonDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* row = Keep<ui::Row>(area, row_style());
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Count: ", "计数：")) + "0", ui::TextRole::kBody);
    auto* button = Keep<ui::IconButton>(*row, "+", 32.0f);
    button->a11y(client::A11yRole::kButton, T("Increment count", "增加计数"));
    button->on_activate([&state, this](const client::ComponentEvent&) {
      state.clicks.update([](int value) { return value + 1; });
      ++summary_clicks_;
    });
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Count: ", "计数：")) + std::to_string(value));
    }));
  }

  void BuildInputDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* input = Keep<ui::Input>(area, T("Type a name", "输入名称"));
    auto* label = Keep<ui::Text>(area, std::string(T("Value: ", "值：")) + state.name.get(),
                                 ui::TextRole::kBody);
    input->on_text_input([&state, this](const client::TextEvent& event) {
      state.name.set(std::string(event.text));
      summary_name_ = event.text;
    });
    KeepSubscription(ui::bind_value(*input, state.name));
    KeepSubscription(state.name.subscribe([this, label](const std::string& value) {
      label->text(std::string(T("Value: ", "值：")) + value);
    }));
  }

  void BuildTextAreaDemo(ui::Element& area) {
    auto* editor = Keep<ui::TextArea>(area, T("Type notes", "输入备注"));
    auto* label =
        Keep<ui::Text>(area, std::string(T("Length: ", "长度：")) + "0", ui::TextRole::kBody);
    editor->on_text_input([this, label](const client::TextEvent& event) {
      label->text(std::string(T("Length: ", "长度：")) + std::to_string(event.text.size()));
    });
  }

  void BuildCheckboxDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, T("Enable option", "启用选项"), false);
    auto* label = Keep<ui::Text>(area, std::string(T("Checked: ", "已勾选：")) + T("false", "否"),
                                 ui::TextRole::kBody);
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(state.checked.subscribe([this, label](bool value) {
      label->text(std::string(T("Checked: ", "已勾选：")) +
                  (value ? T("true", "是") : T("false", "否")));
    }));
  }

  void BuildRadioDemo(ui::Element& area) {
    auto* label =
        Keep<ui::Text>(area, std::string(T("Selected: ", "已选：")) + "A", ui::TextRole::kBody);
    auto* first = Keep<ui::Radio>(area, T("Option A", "选项 A"), true, 7);
    auto* second = Keep<ui::Radio>(area, T("Option B", "选项 B"), false, 7);
    const auto refresh = [this, label, first, second]() {
      label->text(std::string(T("Selected: ", "已选：")) + (first->selected() ? "A" : "B"));
      (void)second;
    };
    first->on_select([refresh](int64_t) { refresh(); });
    second->on_select([refresh](int64_t) { refresh(); });
  }

  void BuildToggleDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* toggle = Keep<ui::Toggle>(area, T("Toggle option", "切换选项"), false);
    auto* label = Keep<ui::Text>(area, std::string(T("Toggle: ", "开关：")) + T("false", "否"),
                                 ui::TextRole::kBody);
    toggle->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*toggle, state.checked));
    KeepSubscription(state.checked.subscribe([this, label](bool value) {
      label->text(std::string(T("Toggle: ", "开关：")) +
                  (value ? T("true", "是") : T("false", "否")));
    }));
  }

  void BuildRangeDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label =
        Keep<ui::Text>(area, std::string(T("Value: ", "值：")) + "0.35", ui::TextRole::kBody);
    auto* range = Keep<ui::Range>(area, state.progress.get(), 0.0, 1.0, 0.01);
    range->a11y(client::A11yRole::kSlider, T("Value", "数值"));
    range->on_change([&state, this](double value) {
      state.progress.set(value);
      summary_progress_ = value;
    });
    KeepSubscription(ui::bind_value(*range, state.progress));
    KeepSubscription(state.progress.subscribe([this, label](double value) {
      char buffer[64] = {};
      std::snprintf(buffer, sizeof(buffer), chinese_ ? "值：%.2f" : "Value: %.2f", value);
      label->text(buffer);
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
    add->on_activate([&state](const client::ComponentEvent&) {
      state.count.update([](int64_t value) { return value + 1; });
    });
    KeepSubscription(ui::bind_count(*badge, state.count));
    KeepSubscription(state.count.subscribe([this, label](int64_t value) {
      label->text(std::string(T("Count: ", "计数：")) + std::to_string(value));
    }));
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
    Keep<ui::Text>(
        *row,
        T("The host advances the spinner with tick(dt).", "宿主通过 tick(dt) 推进加载指示器。"),
        ui::TextRole::kBody);
  }

  void BuildListDemo(ui::Element& area) {
    auto* label = Keep<ui::Text>(area, std::string(T("Selected: ", "已选：")) + T("none", "无"),
                                 ui::TextRole::kBody);
    auto* list = Keep<ui::List>(area, 120.0f, 24.0f);
    auto model = std::make_shared<DemoListModel>(chinese_);
    list->data_source(model);
    (void)list->on_selection_changed([this, label](const client::ComponentEvent& event) {
      label->text(std::string(T("Selected index: ", "已选索引：")) +
                  std::to_string(event.payload.i64));
    });
    list->select(0);
  }

  void BuildScrollViewDemo(ui::Element& area) {
    ui::ScrollView* scroll = KeepScroll(area, 120.0f);
    scroll->viewport().width_percent(100.0f);
    for (int index = 1; index <= 14; ++index) {
      Keep<ui::Text>(scroll->content(),
                     std::string(T("ScrollView row ", "ScrollView 行 ")) + std::to_string(index),
                     ui::TextRole::kBody);
    }
    scroll->sync();
  }

  void BuildScrollAreaDemo(ui::Element& area) {
    auto* scroll = Keep<ui::ScrollArea>(area, 120.0f);
    for (int index = 1; index <= 14; ++index) {
      Keep<ui::Text>(*scroll,
                     std::string(T("ScrollArea row ", "ScrollArea 行 ")) + std::to_string(index),
                     ui::TextRole::kBody);
    }
  }

  void BuildScrollBarDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    row->height(140.0f);
    auto* bar = Keep<ui::ScrollBar>(*row, true, 25.0, 0.0, 100.0);
    auto* label =
        Keep<ui::Text>(*row, std::string(T("Value: ", "值：")) + "25", ui::TextRole::kBody);
    bar->on_change([this, label](double value) {
      char buffer[64] = {};
      std::snprintf(buffer, sizeof(buffer), chinese_ ? "值：%.0f" : "Value: %.0f", value);
      label->text(buffer);
    });
    auto* columns = Keep<ui::Column>(*row, section_style());
    auto* up = Keep<ui::Button>(*columns, T("Increment", "增加"));
    auto* down = Keep<ui::Button>(*columns, T("Decrement", "减少"));
    up->on_activate([bar](const client::ComponentEvent&) { bar->increment(); });
    down->on_activate([bar](const client::ComponentEvent&) { bar->decrement(); });
  }

  void BuildTooltipDemo(ui::Element& area) {
    auto* anchor = Keep<ui::Button>(area, T("Hover or click for tooltip", "悬停或点击查看提示"));
    auto owned = std::make_unique<ui::Tooltip>(*root_, T("Tooltip text", "提示文本"));
    ui::Tooltip* tooltip = owned.get();
    page_overlays_.push_back(std::move(owned));
    tooltip->anchor(*anchor);
    anchor->on_activate([tooltip](const client::ComponentEvent&) { tooltip->show(); });
  }

  void BuildModalDemo(ui::Element& area) {
    auto owned = std::make_unique<ui::Modal>(*root_, T("Demo modal", "演示对话框"),
                                             T("A native modal dialog.", "原生模态对话框。"));
    ui::Modal* modal = owned.get();
    page_overlays_.push_back(std::move(owned));
    auto* row = Keep<ui::Row>(area, row_style());
    auto* open = Keep<ui::Button>(*row, T("Open modal", "打开对话框"));
    open->on_activate([modal](const client::ComponentEvent&) { modal->open(true); });
    auto* close = Keep<ui::Button>(*row, T("Close modal", "关闭对话框"));
    close->on_activate([modal](const client::ComponentEvent&) { modal->open(false); });
  }

  void BuildNotificationDemo(ui::Element& area) {
    auto owned = std::make_unique<ui::Notification>(*root_, T("Notification shown", "通知已显示"));
    ui::Notification* notification = owned.get();
    page_overlays_.push_back(std::move(owned));
    auto* row = Keep<ui::Row>(area, row_style());
    auto* show = Keep<ui::Button>(*row, T("Show notification", "显示通知"));
    show->on_activate([notification](const client::ComponentEvent&) { notification->show(); });
    auto* hide = Keep<ui::Button>(*row, T("Hide notification", "隐藏通知"));
    hide->on_activate([notification](const client::ComponentEvent&) { notification->hide(); });
  }

  void BuildStateDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label =
        Keep<ui::Text>(area, std::string(T("Value: ", "值：")) + "0", ui::TextRole::kBody);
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
    KeepSubscription(ui::bind(state.clicks, [this, label](int value) {
      label->text(std::string(T("Value: ", "值：")) + std::to_string(value));
    }));
  }

  void BuildBindDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* label =
        Keep<ui::Text>(area, std::string(T("Clicks: ", "点击次数：")) + "0", ui::TextRole::kBody);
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
    auto* label = Keep<ui::Text>(area, state.name.get(), ui::TextRole::kBody);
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
    auto* label = Keep<ui::Text>(area, std::string(T("State: ", "状态：")) + state.name.get(),
                                 ui::TextRole::kBody);
    auto* button = Keep<ui::Button>(area, T("Set from code", "由代码设置"));
    input->on_text_input([&state, this](const client::TextEvent& event) {
      state.name.set(std::string(event.text));
      summary_name_ = event.text;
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
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    toggle->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_checked(*toggle, state.checked));
  }

  void BuildBindSelectedDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* first = Keep<ui::Radio>(area, T("Selected option", "选择选项"), state.selected.get(), 21);
    first->on_select([&state](int64_t) { state.selected.set(true); });
    auto* button = Keep<ui::Button>(area, T("Toggle selection", "切换选择"));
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
    auto* reset = Keep<ui::Button>(*row, T("Reset", "重置"));
    add->on_activate([&state](const client::ComponentEvent&) {
      state.count.update([](int64_t value) { return value + 1; });
    });
    reset->on_activate([&state](const client::ComponentEvent&) { state.count.set(0); });
    KeepSubscription(ui::bind_count(*badge, state.count));
  }

  void BuildBindEnabledDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, T("Target enabled", "启用目标"), state.checked.get());
    auto* button = Keep<ui::Button>(area, T("Controlled button", "受控按钮"));
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_enabled(*button, state.checked));
  }

  void BuildBindVisibleDemo(ui::Element& area) {
    DemoState& state = NewDemoState();
    auto* checkbox = Keep<ui::Checkbox>(area, T("Target visible", "显示目标"), state.checked.get());
    auto* label = Keep<ui::Text>(area, T("Controlled text", "受控文本"), ui::TextRole::kBody);
    checkbox->on_change([&state](bool value) { state.checked.set(value); });
    KeepSubscription(ui::bind_checked(*checkbox, state.checked));
    KeepSubscription(ui::bind_visible(*label, state.checked));
  }

  void BuildAppSupportsDemo(ui::Element& area) {
    auto* row = Keep<ui::Row>(area, row_style());
    const auto supported_text = [this]() {
      return std::string(T("Store feature supported: ", "Store 特性支持：")) + T("yes", "是");
    };
    const auto unsupported_text = [this]() {
      return std::string(T("Store feature supported: ", "Store 特性支持：")) + T("no", "否");
    };
    const auto status_text = [this, supported_text, unsupported_text]() {
      return wy_app_supports(WY_APP_FEATURE_STORE) != 0 ? supported_text() : unsupported_text();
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
  std::unique_ptr<ui::Column> shell_;
  std::unique_ptr<ui::Row> nav_bar_;
  std::unique_ptr<ui::Text> nav_title_;
  std::unique_ptr<ui::Spacer> nav_spacer_;
  std::unique_ptr<ui::Button> language_button_;
  std::unique_ptr<ui::IconButton> github_button_;
  std::unique_ptr<ui::Divider> nav_divider_;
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

  wy_context* texture_context_ = nullptr;
  wy_texture github_texture_ = 0;
  bool chinese_ = false;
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

  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 1180;
  app_options.height = 820;
  app_options.headless = options.headless;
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
  if (!options.headless && options.renderer == "auto") {
    app_options.renderer = WY_RENDERER_GPU;
  }
#if defined(_WIN32)
  if (!options.headless && app_options.renderer != WY_RENDERER_SOFTWARE &&
      app_options.gpu_driver.empty()) {
    // Native D3D12 avoids the large private driver/runtime residency that the
    // Vulkan path allocates on Windows while keeping the same 2D output.
    app_options.gpu_driver = "d3d12";
  }
#endif

  auto app = wenyi::ui::Application::create(app_options);
  if (!app) {
    std::fprintf(stderr, "application failed: %s\n", app.error().message.c_str());
    return 1;
  }

  ui::WindowOptions window_options;
  window_options.native.title = "wenyi C++ API Browser";
  window_options.native.width = 1180;
  window_options.native.height = 820;
  window_options.native.hidden = options.headless;

  auto window = app->create_window(window_options);
  if (!window) {
    std::fprintf(stderr, "window failed: %s\n", window.error().message.c_str());
    return 2;
  }

  auto root = window->root();
  ApiBrowser browser(root, &window.value());
  if (options.language == "zh") {
    browser.toggle_language();
  }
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
