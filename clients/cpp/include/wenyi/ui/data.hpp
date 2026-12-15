// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// List wrapper over native List (12). Core owns item materialization,
// virtualization, selection and scroll offset; this wrapper exposes the public
// item/selection/scroll actions and subscriptions.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/ui/visual.hpp"

namespace wenyi::ui {

struct ListItem {
  std::string text;
  std::string a11y_name;
  float height = 0.0f;
  client::A11yRole role = client::A11yRole::kNone;
};

// Client-owned model for the native List data-provider contract. The model
// must outlive the List binding; List retains a shared_ptr while bound.
class ListModel {
 public:
  virtual ~ListModel() = default;
  virtual uint32_t count() const = 0;
  virtual ListItem item(uint32_t index) const = 0;
  virtual std::string text(uint32_t index) const { return item(index).text; }
};

class List : public Element {
 public:
  explicit List(Element& parent, float height = 240.0f, float item_height = 28.0f)
      : Element(parent.ui(), parent.handle(), WY_TYPE_LIST, list_style(height)) {
    text_style(detail::label_style(detail::kText));
    component().set_f64(WY_PROP_ITEM_HEIGHT, item_height);
    a11y(client::A11yRole::kList, "List");
  }

  ~List() override { clear_data_source(); }

  List& item_height(float value) {
    component().set_f64(WY_PROP_ITEM_HEIGHT, value);
    return *this;
  }

  List& append_item(std::string_view text) {
    ui().report(component().as_void(component().invoke_str(WY_ACTION_APPEND_ITEM, text)),
                "list.append_item");
    return *this;
  }

  List& clear_items() {
    ui().report(component().as_void(component().invoke(WY_ACTION_CLEAR_ITEMS)), "list.clear_items");
    return *this;
  }

  List& set_item_count(int64_t count) {
    ui().report(component().as_void(component().invoke_i64(WY_ACTION_SET_ITEM_COUNT, count)),
                "list.set_item_count");
    return *this;
  }

  List& set_item_text(int64_t index, std::string_view text) {
    wy_value args[2] = {wy_value_i64(index),
                        wy_value_str(text.data(), static_cast<uint32_t>(text.size()))};
    ui().report(component().as_void(component().invoke(WY_ACTION_SET_ITEM_TEXT, args, 2)),
                "list.set_item_text");
    return *this;
  }

  List& remove_item(int64_t index) {
    ui().report(component().as_void(component().invoke_i64(WY_ACTION_REMOVE_ITEM, index)),
                "list.remove_item");
    return *this;
  }

  List& select(int64_t index) {
    ui().report(component().as_void(component().invoke_i64(WY_ACTION_SELECT_INDEX, index)),
                "list.select");
    return *this;
  }

  int64_t selected_index() const {
    return const_cast<List*>(this)->component().get_i64(WY_PROP_SELECTED_INDEX).value_or(-1);
  }

  int64_t item_count() const {
    return const_cast<List*>(this)->component().get_i64(WY_PROP_ITEM_COUNT).value_or(0);
  }

  List& offset(double value) {
    ui().report(component().set_f64(WY_PROP_OFFSET, value), "list.offset");
    return *this;
  }

  double offset() const {
    return const_cast<List*>(this)->component().get_f64(WY_PROP_OFFSET).value_or(0.0);
  }

  List& max_offset(double value) {
    component().set_f64(WY_PROP_MAX_OFFSET, value);
    return *this;
  }

  List& scroll_to(double value) {
    ui().report(component().as_void(component().invoke_f64(WY_ACTION_SCROLL_TO, value)),
                "list.scroll_to");
    return *this;
  }

  List& scroll_by(double delta) {
    ui().report(component().as_void(component().invoke_f64(WY_ACTION_SCROLL_BY, delta)),
                "list.scroll_by");
    return *this;
  }

  // ensure_visible takes an item node handle in core, and List item nodes are
  // internal implementation details. It is intentionally not exposed here.

  List& refresh() {
    ui().report(component().as_void(component().invoke(WY_ACTION_REFRESH)), "list.refresh");
    return *this;
  }

  template <typename F>
  client::Result<void> on_selection_changed(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().subscribe(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SELECTION), WY_EVENT_ITEM_SELECTED,
                              std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "list.on_selection_changed");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  template <typename F>
  client::Result<void> on_scrolled(F&& callback) {
    client::Result<client::Subscription> subscription = component().subscribe(
        WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_SCROLL), WY_EVENT_SCROLLED, std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "list.on_scrolled");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  template <typename F>
  client::Result<void> on_item_activated(F&& callback) {
    client::Result<client::Subscription> subscription =
        component().subscribe(WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_ACTIVATION),
                              WY_EVENT_ITEM_ACTIVATED, std::forward<F>(callback));
    if (!subscription.ok()) {
      ui().report(subscription.status(), "list.on_item_activated");
      return client::Result<void>(subscription.status(), subscription.error());
    }
    subscriptions_.push_back(std::move(subscription).value());
    return client::success();
  }

  // Binds the native data-provider contract. Items are materialized by core
  // from ListModel; the wrapper never creates item nodes.
  List& data_source(std::shared_ptr<ListModel> model) {
    if (!model) {
      return clear_data_source();
    }
    auto state = std::make_shared<ProviderState>();
    state->model = std::move(model);
    wy_data_provider provider{};
    provider.struct_size = WY_DATA_PROVIDER_MIN_SIZE;
    provider.user = state.get();
    provider.count = &List::CountThunk;
    provider.item = &List::ItemThunk;
    provider.text = &List::TextThunk;
    ui().report(component().set_data_provider(&provider), "list.data_source");
    ui().report(component().notify_data(0, UINT32_MAX), "list.notify_data");
    provider_state_ = std::move(state);
    return *this;
  }

  List& clear_data_source() {
    if (valid()) {
      ui().report(component().set_data_provider(nullptr), "list.clear_data_source");
    }
    provider_state_.reset();
    return *this;
  }

  List& notify_data(uint32_t start = 0, uint32_t count = UINT32_MAX) {
    ui().report(component().notify_data(start, count), "list.notify_data");
    return *this;
  }

  client::Result<std::string> item_text(int64_t index) {
    if (index < 0) {
      return client::Result<std::string>(client::Status(WY_ERR_INVALID_ARGUMENT));
    }
    std::string result;
    const wy_value argument = wy_value_index(static_cast<uint32_t>(index));
    const client::Result<void> queried =
        component().query(WY_QUERY_ITEM_TEXT, &argument, 1, &List::CopyItemText, &result);
    if (!queried.ok()) {
      return client::Result<std::string>(queried.status(), queried.error());
    }
    return client::Result<std::string>(std::move(result));
  }

  client::Result<wy_visible_range> visible_range() {
    wy_visible_range range{};
    range.struct_size = WY_VISIBLE_RANGE_MIN_SIZE;
    const client::Result<void> queried =
        component().query(WY_QUERY_VISIBLE_RANGE, nullptr, 0, &List::CopyVisibleRange, &range);
    if (!queried.ok()) {
      return client::Result<wy_visible_range>(queried.status(), queried.error());
    }
    return client::Result<wy_visible_range>(range);
  }

  client::Result<wy_scroll_metrics> scroll_metrics() {
    wy_scroll_metrics metrics{};
    metrics.struct_size = WY_SCROLL_METRICS_MIN_SIZE;
    const client::Result<void> queried =
        component().query(WY_QUERY_SCROLL_METRICS, nullptr, 0, &List::CopyScrollMetrics, &metrics);
    if (!queried.ok()) {
      return client::Result<wy_scroll_metrics>(queried.status(), queried.error());
    }
    return client::Result<wy_scroll_metrics>(metrics);
  }

  int64_t materialized_count() const {
    return const_cast<List*>(this)->component().get_i64(WY_PROP_MATERIALIZED_COUNT).value_or(0);
  }

  int64_t first_materialized() const {
    return const_cast<List*>(this)->component().get_i64(WY_PROP_FIRST_MATERIALIZED).value_or(-1);
  }

  int64_t last_materialized() const {
    return const_cast<List*>(this)->component().get_i64(WY_PROP_LAST_MATERIALIZED).value_or(-1);
  }

 private:
  struct ProviderState {
    std::shared_ptr<ListModel> model;
    std::string text;
    std::string a11y_name;
  };

  static wy_status WY_CALL CountThunk(void* user, uint32_t* out_count) {
    auto* state = static_cast<ProviderState*>(user);
    if (state == nullptr || out_count == nullptr || !state->model) {
      return WY_ERR_INVALID_STATE;
    }
    try {
      *out_count = state->model->count();
      return WY_OK;
    } catch (...) {
      return WY_ERR_INVALID_STATE;
    }
  }

  static wy_status WY_CALL ItemThunk(void* user, uint32_t index, wy_data_item* out) {
    auto* state = static_cast<ProviderState*>(user);
    if (state == nullptr || out == nullptr || !state->model) {
      return WY_ERR_INVALID_STATE;
    }
    try {
      const ListItem item = state->model->item(index);
      state->text = item.text;
      state->a11y_name = item.a11y_name;
      out->struct_size = WY_DATA_ITEM_MIN_SIZE;
      out->height = item.height;
      out->a11y_role = static_cast<int32_t>(item.role);
      out->text = client::borrowed(state->text);
      out->a11y_name = client::borrowed(state->a11y_name);
      return WY_OK;
    } catch (...) {
      return WY_ERR_INVALID_STATE;
    }
  }

  static wy_status WY_CALL TextThunk(void* user, uint32_t index, wy_str* out) {
    auto* state = static_cast<ProviderState*>(user);
    if (state == nullptr || out == nullptr || !state->model) {
      return WY_ERR_INVALID_STATE;
    }
    try {
      state->text = state->model->text(index);
      *out = client::borrowed(state->text);
      return WY_OK;
    } catch (...) {
      return WY_ERR_INVALID_STATE;
    }
  }

  static wy_status WY_CALL CopyItemText(void* user, const wy_query_item* item) {
    auto* text = static_cast<std::string*>(user);
    if (text == nullptr || item == nullptr || item->value.kind != WY_VALUE_STR) {
      return WY_QUERY_STOP;
    }
    *text = client::to_string(item->value.str);
    return WY_QUERY_STOP;
  }

  static wy_status WY_CALL CopyVisibleRange(void* user, const wy_query_item* item) {
    auto* out = static_cast<wy_visible_range*>(user);
    if (out == nullptr || item == nullptr || item->data == nullptr) {
      return WY_QUERY_STOP;
    }
    *out = *static_cast<const wy_visible_range*>(item->data);
    return WY_QUERY_STOP;
  }

  static wy_status WY_CALL CopyScrollMetrics(void* user, const wy_query_item* item) {
    auto* out = static_cast<wy_scroll_metrics*>(user);
    if (out == nullptr || item == nullptr || item->data == nullptr) {
      return WY_QUERY_STOP;
    }
    *out = *static_cast<const wy_scroll_metrics*>(item->data);
    return WY_QUERY_STOP;
  }

  static client::Style list_style(float height) {
    client::Style style;
    style.width_percent(100.0f)
        .height(height)
        .background(detail::kSurface)
        .border(detail::kBorderWidth, detail::kBorder)
        .radius(detail::kRadiusMedium)
        .overflow(client::Overflow::kHidden)
        .flex_shrink(0.0f);
    return style;
  }

  std::shared_ptr<ProviderState> provider_state_;
  std::vector<client::Subscription> subscriptions_;
};

}  // namespace wenyi::ui
