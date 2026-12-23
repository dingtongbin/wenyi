// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Focused tests for the thin client wrapper and the composable UI layer.
// These tests use only public headers and an already-built core library.

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "wenyi/client/client.hpp"
#include "wenyi/client/diagnostics.hpp"
#include "wenyi/ui/ui.hpp"
#include "wenyi/wenyi_diagnostics.h"
#include "wenyi/wenyi_platform.h"

namespace test_state_codec {

struct Point {
  int32_t x = 0;
  int32_t y = 0;
};

inline bool EncodePoint(const Point& value, std::string& bytes) {
  if (value.x < 0 || value.y < 0) {
    return false;
  }
  const int32_t fields[2] = {value.x, value.y};
  bytes.clear();
  for (int32_t field : fields) {
    const uint32_t bits = static_cast<uint32_t>(field);
    for (int shift = 0; shift < 32; shift += 8) {
      bytes.push_back(static_cast<char>((bits >> shift) & 0xFFu));
    }
  }
  return true;
}

inline bool DecodePoint(std::string_view bytes, Point* out) {
  if (out == nullptr || bytes.size() != 8) {
    return false;
  }
  int32_t fields[2] = {0, 0};
  for (size_t index = 0; index < 2; ++index) {
    uint32_t bits = 0;
    for (int byte_index = 0; byte_index < 4; ++byte_index) {
      const unsigned char byte =
          static_cast<unsigned char>(bytes[index * 4 + static_cast<size_t>(byte_index)]);
      bits |= static_cast<uint32_t>(byte) << (byte_index * 8);
    }
    fields[index] = static_cast<int32_t>(bits);
  }
  out->x = fields[0];
  out->y = fields[1];
  return true;
}

}  // namespace test_state_codec

namespace wenyi::ui {

template <>
struct StateCodec<test_state_codec::Point> {
  static constexpr uint64_t type_id = UINT64_C(0x504F494E54535431);
  static bool encode(const test_state_codec::Point& value, std::string& bytes) {
    return test_state_codec::EncodePoint(value, bytes);
  }
  static bool decode(std::string_view bytes, test_state_codec::Point* out) {
    return test_state_codec::DecodePoint(bytes, out);
  }
};

}  // namespace wenyi::ui

namespace {

int failures = 0;

void Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "client check failed: %s\n", label);
    ++failures;
  }
}

template <typename T>
void CheckOk(const wenyi::client::Result<T>& result, const char* label) {
  Check(result.ok(), label);
  if (!result.ok()) {
    std::fprintf(stderr, "  status=%s operation=%s message=%s\n",
                 wenyi::client::status_name(result.status()).c_str(),
                 result.error().operation.c_str(), result.error().message.c_str());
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
        wenyi::client::view(name) == debug_name) {
      return current;
    }
    const std::vector<wy_component> children = ChildComponents(context, current);
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
      stack.push_back(*it);
    }
  }
  return 0;
}

void TestContextAndResult() {
  wenyi::client::Config config;
  config.width = 640;
  config.height = 400;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "context create");
  if (!context.ok()) {
    return;
  }
  Check(context->valid(), "context valid");
  Check(context->is_owner_thread(), "context owner thread");
  const auto scale = context->scale_info();
  CheckOk(scale, "context scale info");
  if (scale.ok()) {
    Check(scale.value().layout_width == 640, "scale layout width");
    Check(scale.value().layout_height == 400, "scale layout height");
  }

  int posted = 0;
  context->post([&posted] { ++posted; });
  context->pump_posted();
  Check(posted == 1, "post/pump owner thread");

  std::thread producer([&context, &posted] { context->post([&posted] { posted += 2; }); });
  producer.join();
  context->pump_posted();
  Check(posted == 3, "cross-thread post is drained on the owner");

  context->post_now([&posted] { ++posted; });
  Check(posted == 4, "post_now owner thread");

  auto status = wenyi::client::Status(WY_ERR_INVALID_ARGUMENT);
  Check(!status.ok(), "status error");
  Check(!wenyi::client::status_name(status).empty(), "status name");

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 20.0f;
  auto metrics = context->text_measure("Hello", text_style, 0.0f, 0);
  CheckOk(metrics, "text measure");
  if (metrics.ok()) {
    Check(metrics.value().line_count == 1, "text measure line count");
    Check(metrics.value().width > 0.0f, "text measure width");
    Check(metrics.value().height > 0.0f, "text measure height");
    Check(metrics.value().ascent > 0.0f, "text measure ascent");
  }
  auto bad_metrics = context->text_measure("Hello", text_style, -1.0f, 0);
  Check(!bad_metrics.ok(), "text measure rejects negative max_width");

  wenyi::client::TextStyle client_style;
  client_style.family("Segoe UI").weight(600).style(wenyi::client::FontStyle::kItalic).size(20.0f);
  Check(std::strcmp(client_style.wy().font_family, "Segoe UI") == 0, "client text style family");
  Check(client_style.wy().font_weight == 600, "client text style weight");
  Check(client_style.wy().font_style == WY_FONT_STYLE_ITALIC, "client text style slant");
  auto styled_metrics = context->text_measure("Hello", client_style.wy(), 0.0f, 0);
  CheckOk(styled_metrics, "styled text measure");
  wenyi::client::Style transition_style;
  transition_style
      .transition(WY_STYLE_TRANSITION_BACKGROUND | WY_STYLE_TRANSITION_GEOMETRY, 150,
                  WY_EASING_EASE_IN_OUT)
      .transition_delay(25)
      .transition_ignore_reduced_motion(true);
  Check(
      transition_style.wy().transition_properties ==
              static_cast<uint32_t>(WY_STYLE_TRANSITION_BACKGROUND |
                                    WY_STYLE_TRANSITION_GEOMETRY) &&
          transition_style.wy().transition_duration_ms == 150u &&
          transition_style.wy().transition_delay_ms == 25u &&
          transition_style.wy().transition_easing == static_cast<int32_t>(WY_EASING_EASE_IN_OUT) &&
          transition_style.wy().transition_flags ==
              static_cast<uint32_t>(WY_STYLE_TRANSITION_FLAG_IGNORE_REDUCED_MOTION),
      "transition style wrapper");
  wenyi::client::Style ambient_style;
  ambient_style.ambient_shadow(wenyi::client::Color(1, 2, 3, 4), 5.0f, 6.0f, 7.0f);
  Check(ambient_style.wy().shadow_ambient_color.r == 1 &&
            ambient_style.wy().shadow_ambient_color.g == 2 &&
            ambient_style.wy().shadow_ambient_offset_x == 5.0f &&
            ambient_style.wy().shadow_ambient_offset_y == 6.0f &&
            ambient_style.wy().shadow_ambient_blur == 7.0f,
        "ambient shadow style wrapper");
}

void TestComponentRaiiAndErrors() {
  wenyi::client::Config config;
  config.width = 640;
  config.height = 400;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "component context");
  if (!context.ok()) {
    return;
  }
  const wenyi::client::Scene scene = wenyi::client::Scene::context_root(*context);
  wenyi::client::Component root = wenyi::client::Component::view(*context, scene.handle());
  Check(root.valid(), "root view valid");

  wenyi::client::Style style;
  style.width(180.0f).height(44.0f).background(wenyi::client::Color::rgb(0x3B5BFF));
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_BUTTON;
  desc.parent = root.handle();
  desc.style = &style.wy();
  std::string label = "RAII";
  wy_prop prop = wy_prop_zero();
  prop.id = WY_PROP_LABEL;
  prop.value = wy_value_str(label.data(), static_cast<uint32_t>(label.size()));
  desc.props = &prop;
  desc.prop_count = 1;

  wy_component created_handle = 0;
  {
    auto component = wenyi::client::Component::create(*context, desc);
    CheckOk(component, "component create");
    if (component.ok()) {
      created_handle = component->handle();
      Check(component->valid(), "component valid");
      Check(component->info().ok(), "component info");
      if (component->info().ok()) {
        Check(component->info().value().type_id == WY_TYPE_BUTTON, "button type id");
      }
      Check(component->layout().ok(), "component layout query");
    }
  }
  Check(created_handle != 0, "component handle captured");
  Check(wy_component_is_valid(context->native_handle(), created_handle) == 0,
        "owning Component destroys its handle");
  Check(wy_component_is_valid(context->native_handle(), 0) == 0, "zero handle invalid");

  // The current core creates all 29 public types (25 original 2D types plus
  // View3D type 26, Term type 27, ContextMenu type 28 and MediaView type 29).
  // Keep this test tied to the live library rather than an old slice-1 DLL.
  for (uint32_t type = 1; type <= 29; ++type) {
    wy_component_desc create = wy_component_desc_zero();
    create.type_id = type;
    create.parent = root.handle();
    auto component = wenyi::client::Component::create(*context, create);
    CheckOk(component, "creatable type 1..29");
    if (!component.ok()) {
      std::fprintf(stderr, "  type id %u failed\n", type);
      continue;
    }
    const auto info = component->info();
    CheckOk(info, "creatable type info");
    if (info.ok()) {
      Check(info.value().type_id == type, "creatable type id round-trip");
    }
    if (type == WY_TYPE_LIST) {
      Check(component->valid(), "List is live in the current core");
    }
    if (type == WY_TYPE_VIEW3D) {
      Check(component->valid(), "View3D is live in the current core");
    }
    if (type == WY_TYPE_TERM) {
      Check(component->valid(), "Term is live in the current core");
    }
    if (type == WY_TYPE_MEDIA_VIEW) {
      Check(component->valid(), "MediaView is live in the current core");
    }
    component->destroy();
  }

  wy_component_desc reserved = wy_component_desc_zero();
  reserved.type_id = 31;  // Unknown/future types are not creatable yet.
  reserved.parent = root.handle();
  auto view3d = wenyi::client::Component::create(*context, reserved);
  Check(!view3d.ok(), "Unknown type 31 is not creatable");
  Check(view3d.status().is(WY_ERR_INVALID_ARGUMENT), "Unknown type returns invalid argument");
  Check(view3d.error().message.find("not creatable") != std::string::npos,
        "Unknown type error is explicit");

  auto missing = wenyi::client::Component::view(*context, 123456789);
  Check(!missing.valid(), "stale handle invalid");
}

void TestEvents() {
  wenyi::client::Config config;
  config.width = 480;
  config.height = 320;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "event context");
  if (!context.ok()) {
    return;
  }
  const wenyi::client::Scene scene = wenyi::client::Scene::context_root(*context);
  wenyi::client::Component root = wenyi::client::Component::view(*context, scene.handle());
  wy_component_desc button_desc = wy_component_desc_zero();
  button_desc.type_id = WY_TYPE_BUTTON;
  button_desc.parent = root.handle();
  auto button = wenyi::client::Component::create(*context, button_desc);
  CheckOk(button, "button host");
  if (!button.ok()) {
    return;
  }

  int activations = 0;
  auto subscription =
      button->on_activated([&activations](const wenyi::client::ComponentEvent& event) {
        Check(event.event_id == WY_EVENT_ACTIVATED, "activated event id");
        ++activations;
      });
  CheckOk(subscription, "button subscription");
  if (!subscription.ok()) {
    return;
  }
  Check(subscription->active(), "subscription active");

  CheckOk(button->activate(), "button activate");
  Check(activations == 1, "activation callback count");
  subscription->reset();
  Check(!subscription->active(), "subscription reset");
  CheckOk(button->activate(), "button activate after reset");
  Check(activations == 1, "unsubscribed callback does not run");
}

void TestSlots() {
  wenyi::client::Config config;
  config.width = 320;
  config.height = 200;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "slot context");
  if (!context.ok()) {
    return;
  }
  const wenyi::client::Scene scene = wenyi::client::Scene::context_root(*context);
  wenyi::client::Component root = wenyi::client::Component::view(*context, scene.handle());

  wy_component_desc child_desc = wy_component_desc_zero();
  child_desc.type_id = WY_TYPE_TEXT;
  child_desc.parent = root.handle();
  auto first = wenyi::client::Component::create(*context, child_desc);
  auto second = wenyi::client::Component::create(*context, child_desc);
  CheckOk(first, "slot first child");
  CheckOk(second, "slot second child");
  if (!first.ok() || !second.ok()) {
    return;
  }

  wy_slot slots[2] = {};
  slots[0].struct_size = WY_SLOT_MIN_SIZE;
  slots[0].slot_id = 41;
  slots[0].child = first->handle();
  slots[1].struct_size = WY_SLOT_MIN_SIZE;
  slots[1].slot_id = 42;
  slots[1].child = second->handle();
  wy_component_desc host_desc = wy_component_desc_zero();
  host_desc.type_id = WY_TYPE_CONTAINER;
  host_desc.parent = root.handle();
  host_desc.slots = slots;
  host_desc.slot_count = 2;
  auto host = wenyi::client::Component::create(*context, host_desc);
  CheckOk(host, "slot host");
  if (!host.ok()) {
    return;
  }
  const auto queried = host->slots();
  CheckOk(queried, "slots query");
  if (queried.ok()) {
    Check(queried.value().size() == 2, "slot count");
    if (queried.value().size() == 2) {
      Check(queried.value()[0].id == 41 && queried.value()[1].id == 42, "slot ids");
      Check(queried.value()[0].child == first->handle() &&
                queried.value()[1].child == second->handle(),
            "slot child handles");
    }
  }

  wy_component_desc third_desc = wy_component_desc_zero();
  third_desc.type_id = WY_TYPE_TEXT;
  third_desc.parent = root.handle();
  auto third = wenyi::client::Component::create(*context, third_desc);
  CheckOk(third, "slot third child");
  if (!third.ok()) {
    return;
  }
  int slot_events = 0;
  auto slot_sub = host->on_slot_changed([&](const wenyi::client::ComponentEvent& event) {
    ++slot_events;
    Check(event.event_id == WY_EVENT_SLOT_CHANGED, "slot event id");
  });
  CheckOk(slot_sub, "slot changed subscription");
  CheckOk(host->slot_attach(43, third->handle(), "footer"), "slot attach wrapper");
  Check(slot_events == 1, "slot attach event");
  auto dynamic_slots = host->slots();
  CheckOk(dynamic_slots, "slot dynamic query");
  if (dynamic_slots.ok()) {
    Check(dynamic_slots.value().size() == 3, "slot attach count");
    if (dynamic_slots.value().size() == 3) {
      Check(dynamic_slots.value()[2].id == 43 && dynamic_slots.value()[2].name == "footer" &&
                dynamic_slots.value()[2].child == third->handle(),
            "slot attach record");
    }
  }
  CheckOk(host->slot_detach(43), "slot detach wrapper");
  Check(slot_events == 2, "slot detach event");
  Check(third->valid(), "slot detach keeps child");
  CheckOk(host->slot_clear(), "slot clear wrapper");
  Check(slot_events == 3, "slot clear event");
  dynamic_slots = host->slots();
  Check(dynamic_slots.ok() && dynamic_slots.value().empty(), "slot clear empties host");
}

void TestA11yRelationsAndValidation() {
  wenyi::client::Config config;
  config.width = 320;
  config.height = 200;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "a11y relation context");
  if (!context.ok()) {
    return;
  }
  const wenyi::client::Scene scene = wenyi::client::Scene::context_root(*context);
  auto owner = wenyi::client::Component::view(*context, scene.handle());
  auto container =
      wenyi::client::Component::create_generic(*context, owner.handle(), wenyi::client::Style{});
  CheckOk(container, "a11y relation owner");
  if (!container.ok()) {
    return;
  }
  wy_component_desc target_desc = wy_component_desc_zero();
  target_desc.type_id = WY_TYPE_BUTTON;
  target_desc.parent = owner.handle();
  auto target = wenyi::client::Component::create(*context, target_desc);
  CheckOk(target, "a11y relation target");
  if (!target.ok()) {
    return;
  }
  wy_component_desc child_desc = wy_component_desc_zero();
  child_desc.type_id = WY_TYPE_TEXT;
  child_desc.parent = container->handle();
  auto child = wenyi::client::Component::create(*context, child_desc);
  CheckOk(child, "a11y relation descendant");
  if (!child.ok()) {
    return;
  }
  CheckOk(container->set_a11y_labelled_by(target->handle()), "set labelled_by wrapper");
  CheckOk(container->set_a11y_described_by(target->handle()), "set described_by wrapper");
  CheckOk(container->set_a11y_controls(target->handle()), "set controls wrapper");
  CheckOk(container->set_a11y_owns(target->handle()), "set owns wrapper");
  CheckOk(container->set_a11y_active_descendant(child->handle()), "set active descendant wrapper");
  auto relations = container->a11y_relations();
  CheckOk(relations, "query a11y relations wrapper");
  if (relations.ok()) {
    Check(relations.value().struct_size == WY_A11Y_RELATIONS_MIN_SIZE, "relations struct size");
    Check(relations.value().labelled_by == target->handle() &&
              relations.value().described_by == target->handle() &&
              relations.value().controls == target->handle() &&
              relations.value().owns == target->handle() &&
              relations.value().active_descendant == child->handle(),
          "relation handles round trip");
  }
  int invalid_events = 0;
  auto invalid_sub = container->on_invalid_changed([&](const wenyi::client::ComponentEvent& event) {
    ++invalid_events;
    Check(event.payload.kind == WY_VALUE_BOOL && event.payload.u64 != 0, "invalid changed payload");
  });
  CheckOk(invalid_sub, "invalid changed subscription");
  CheckOk(container->set_invalid(true), "set invalid wrapper");
  Check(invalid_events == 1, "invalid changed event");
  CheckOk(container->set_required(true), "set required wrapper");
  relations = container->a11y_relations();
  Check(relations.ok() && relations.value().invalid == 1 && relations.value().required == 1 &&
            (relations.value().flags & WY_A11Y_INVALID) != 0 &&
            (relations.value().flags & WY_A11Y_REQUIRED) != 0,
        "invalid required relation state");
  CheckOk(container->set_description("Help"), "set description wrapper");
  wy_a11y_info a11y{};
  a11y.struct_size = sizeof(a11y);
  Check(wy_component_get_a11y(context->native_handle(), container->handle(), &a11y) == WY_OK,
        "get a11y after description");
  Check(a11y.description != nullptr && std::string(a11y.description) == "Help",
        "description mirrors a11y description");
  CheckOk(target->destroy(), "destroy relation target");
  relations = container->a11y_relations();
  Check(relations.ok() && relations.value().labelled_by == 0 &&
            relations.value().described_by == 0 && relations.value().controls == 0 &&
            relations.value().owns == 0 && relations.value().active_descendant == child->handle(),
        "destroyed relation target auto-clears");
}

void TestCompositionAndReactive() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 900;
  app_options.height = 700;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "ui application");
  if (!app.ok()) {
    return;
  }

  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "client tests";
  window_options.native.width = 900;
  window_options.native.height = 700;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "ui window");
  if (!window.ok()) {
    return;
  }
  Check(window->ui().ok(), "ui context ok");

  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).display(wenyi::client::Display::kColumn);

  auto card_a = wenyi::ui::Container(page);
  card_a.flex_grow(1.0f).padding(16.0f).gap(8.0f);
  auto text_a = wenyi::ui::Text(card_a, "First card");

  auto card_b = wenyi::ui::Container(page);
  card_b.width_percent(100.0f).padding(16.0f).gap(8.0f);
  auto text_b = wenyi::ui::Text(card_b, "Second card");

  wenyi::ui::Button primary(card_b, "Primary", wenyi::ui::ButtonVariant::kSolid);
  const auto button_info = primary.component().info();
  CheckOk(button_info, "button info");
  if (button_info.ok()) {
    Check(button_info.value().type_id == WY_TYPE_BUTTON, "native button type");
  }
  const auto button_style = primary.component().get_style();
  CheckOk(button_style, "button explicit style");
  if (button_style.ok()) {
    Check(button_style.value().wy().background.r == wenyi::ui::detail::kPrimary.r,
          "button uses the base primary background");
    const wy_style& rounded = button_style.value().wy();
    Check(rounded.border_radius[0] == wenyi::ui::detail::kButtonRadius &&
              rounded.border_radius[1] == wenyi::ui::detail::kButtonRadius &&
              rounded.border_radius[2] == wenyi::ui::detail::kButtonRadius &&
              rounded.border_radius[3] == wenyi::ui::detail::kButtonRadius,
          "button uses the base rounded corners on all four corners");
  }

  wenyi::ui::Input input(card_b, "Native input");
  input.value("value");
  const auto input_info = input.component().info();
  CheckOk(input_info, "input info");
  if (input_info.ok()) {
    Check(input_info.value().type_id == WY_TYPE_INPUT, "native input type");
  }

  wenyi::ui::Text text(card_b, "Native text");
  const auto text_info = text.component().info();
  CheckOk(text_info, "text info");
  if (text_info.ok()) {
    Check(text_info.value().type_id == WY_TYPE_TEXT, "native text type");
  }

  wenyi::ui::Input editor(card_b, "Editor");
  editor.value("abc");
  editor.component().invoke_i64(WY_ACTION_SET_CARET, 3);
  editor.focus(true);
  Check(wy_context_inject_key(window->context().native_handle(), WY_EVENT_KEY_DOWN,
                              WY_KEY_BACKSPACE, 0) == WY_OK,
        "editor backspace injection");
  const auto edited = editor.value();
  Check(edited.ok() && edited.value() == "ab", "editor backspace edits text");
  Check(wy_context_inject_key(window->context().native_handle(), WY_EVENT_KEY_DOWN, WY_KEY_HOME,
                              0) == WY_OK,
        "editor home injection");
  Check(wy_context_inject_key(window->context().native_handle(), WY_EVENT_KEY_DOWN, WY_KEY_DELETE,
                              0) == WY_OK,
        "editor delete injection");
  const auto deleted = editor.value();
  Check(deleted.ok() && deleted.value() == "b", "editor delete edits text");

  // Reactive state pushes into an existing retained component and can be
  // detached with the RAII subscription.
  wenyi::ui::State<int> count{0};
  wenyi::ui::Text count_text(card_b, "0");
  wenyi::ui::Subscription count_binding =
      wenyi::ui::bind(count, [&count_text](int value) { count_text.text(std::to_string(value)); });
  count.set(2);
  Check(count_text.text() == "2", "state binding updates text");
  count.update([](int value) { return value + 1; });
  Check(count_text.text() == "3", "state update notifies binding");
  count_binding.reset();
  count.set(9);
  Check(count_text.text() == "3", "detached binding stops updating");

  wenyi::ui::State<int> shared = count;
  Check(shared.get() == 9 && count.get() == 9, "state copies share the value");

  wenyi::ui::State<std::string> bound_name{"first"};
  wenyi::ui::Text bound_text(card_b, "");
  wenyi::ui::Subscription text_binding = wenyi::ui::bind_text(bound_text, bound_name);
  bound_name.set("second");
  Check(bound_text.text() == "second", "bind_text pushes state into Text");

  wenyi::ui::State<bool> bound_checked{false};
  wenyi::ui::Checkbox bound_checkbox(card_b, "Bound checkbox");
  wenyi::ui::Subscription checkbox_binding = wenyi::ui::bind_checked(bound_checkbox, bound_checked);
  bound_checked.set(true);
  Check(bound_checkbox.checked(), "bind_checked pushes state into Checkbox");

  wenyi::ui::Overlay overlay(card_b);
  overlay.right(8.0f).top(8.0f).width(80.0f).height(30.0f);
  Check(overlay.valid(), "client overlay is a generic component");
  const auto overlay_info = overlay.component().info();
  if (overlay_info.ok()) {
    Check(overlay_info.value().type_id == WY_TYPE_CONTAINER,
          "overlay uses native Container composition type");
  }

  wenyi::ui::ScrollView scroll(page, 140.0f);
  scroll.viewport().width_percent(100.0f);
  auto& content = scroll.content();
  content.gap(8.0f);
  std::vector<std::unique_ptr<wenyi::ui::Text>> rows;
  for (int index = 0; index < 12; ++index) {
    rows.push_back(
        std::make_unique<wenyi::ui::Text>(content, "Scroll row " + std::to_string(index)));
  }
  const auto frame = window->commit(WY_COMMIT_FORCE);
  Check(frame.ok(), "force commit for layout");
  scroll.sync();
  Check(scroll.maximum() > 0.0f, "client scroll view has a positive range");
  scroll.scroll_to(40.0f);
  Check(scroll.offset() > 0.0f, "client scroll offset applies");

  wenyi::ui::FunctionFragment fragment(
      [](wenyi::ui::Element& parent) { wenyi::ui::Text(parent, "Fragment child"); });
  fragment.mount(page);

  const auto page_layout = page.layout();
  CheckOk(page_layout, "page layout");
  if (page_layout.ok()) {
    Check(page_layout.value().w > 0.0f && page_layout.value().h > 0.0f, "page layout is non-empty");
  }

  // Explicit rebuild keeps the old wrappers fail-closed.
  wenyi::ui::Text old_text(card_b, "old");
  auto old_handle = old_text.handle();
  card_b.destroy();
  Check(!old_text.valid(), "destroyed subtree wrapper is stale");
  Check(wy_component_is_valid(window->context().native_handle(), old_handle) == 0,
        "destroyed subtree handle is invalid");

  window->commit(WY_COMMIT_FORCE);
}

constexpr const char* kEditorRepeatPlatformId = "client-test-editor-repeat";

struct EditorRepeatPlatformState {
  std::vector<wy_platform_event> events;
  std::string clipboard;
  int clipboard_writes = 0;
  double next_timestamp = 1.0;
};

EditorRepeatPlatformState g_editor_repeat_platform;

extern "C" int EditorRepeatPollEvent(void*, wy_platform_window*, wy_platform_event* out) {
  if (out == nullptr || g_editor_repeat_platform.events.empty()) {
    return 0;
  }
  *out = g_editor_repeat_platform.events.front();
  g_editor_repeat_platform.events.erase(g_editor_repeat_platform.events.begin());
  return 1;
}

extern "C" int EditorRepeatClipboardRead(void*, const char** out_utf8, uint32_t* out_len) {
  if (out_utf8 == nullptr || out_len == nullptr) {
    return 0;
  }
  *out_utf8 = g_editor_repeat_platform.clipboard.c_str();
  *out_len = static_cast<uint32_t>(g_editor_repeat_platform.clipboard.size());
  return 1;
}

extern "C" int EditorRepeatClipboardWrite(void*, const char* utf8, uint32_t len) {
  g_editor_repeat_platform.clipboard.assign(utf8 == nullptr ? "" : utf8, len);
  ++g_editor_repeat_platform.clipboard_writes;
  return 1;
}

void PushEditorRepeatKey(int32_t type, int32_t key, uint32_t modifiers, bool repeat) {
  wy_platform_event event = {};
  event.struct_size = sizeof(event);
  event.type = type;
  event.timestamp = g_editor_repeat_platform.next_timestamp;
  g_editor_repeat_platform.next_timestamp += 0.01;
  event.key = key;
  event.modifiers = modifiers;
  event.repeat = repeat ? 1u : 0u;
  g_editor_repeat_platform.events.push_back(event);
}

void TestEditorKeyRepeat() {
  g_editor_repeat_platform = EditorRepeatPlatformState{};
  wy_platform_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = kEditorRepeatPlatformId;
  adapter.capabilities = WY_PLATFORM_CAPABILITY_EVENTS | WY_PLATFORM_CAPABILITY_CLIPBOARD;
  adapter.poll_event = &EditorRepeatPollEvent;
  adapter.clipboard_read_text = &EditorRepeatClipboardRead;
  adapter.clipboard_write_text = &EditorRepeatClipboardWrite;
  Check(wy_register_platform_adapter(&adapter) == WY_OK, "editor repeat platform adapter register");

  wenyi::ui::ApplicationOptions options;
  options.width = 480;
  options.height = 320;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  options.platform_id = kEditorRepeatPlatformId;
  auto app = wenyi::ui::Application::create(options);
  CheckOk(app, "editor repeat application");
  if (!app.ok()) {
    return;
  }

  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "editor repeat";
  window_options.native.width = 480;
  window_options.native.height = 320;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "editor repeat window");
  if (!window.ok()) {
    return;
  }

  wy_context* context = window->context().native_handle();
  wenyi::client::Component& root_component = window->ui().root();
  int raw_key_downs = 0;
  int raw_key_ups = 0;
  bool last_key_down_repeat = false;
  bool last_repeat_flag_matches = false;
  auto root_key_subscription =
      root_component.on_key([&](const wenyi::client::KeyInputEvent& event) {
        if (!event.capture_phase() || !event.raw_input()) {
          return false;
        }
        if (event.event_id == WY_COMPONENT_EVENT_KEY_DOWN) {
          ++raw_key_downs;
          last_key_down_repeat = event.repeat;
          last_repeat_flag_matches = event.repeat == event.repeat_flag();
        } else if (event.event_id == WY_COMPONENT_EVENT_KEY_UP) {
          ++raw_key_ups;
        }
        return false;
      });
  CheckOk(root_key_subscription, "editor repeat raw key probe");

  auto dispatch_key = [&](int32_t key, uint32_t modifiers, bool repeat, bool down = true) {
    const int before_downs = raw_key_downs;
    const int before_ups = raw_key_ups;
    PushEditorRepeatKey(down ? WY_PLATFORM_EVENT_KEY_DOWN : WY_PLATFORM_EVENT_KEY_UP, key,
                        modifiers, repeat);
    Check(wy_context_poll_events(context) == WY_OK, "editor repeat poll event");
    if (down) {
      Check(raw_key_downs == before_downs + 1, "editor repeat raw key down reaches root capture");
      Check(last_key_down_repeat == repeat, "editor repeat raw key down repeat payload");
      Check(last_repeat_flag_matches, "editor repeat raw key down repeat flag matches payload");
    } else {
      Check(raw_key_ups == before_ups + 1, "editor repeat raw key up reaches root capture");
    }
  };
  auto expect_value = [&](auto& editor, const std::string& expected, const char* label) {
    const auto current = editor.value();
    Check(current.ok() && current.value() == expected, label);
  };
  auto set_selection = [&](auto& editor, int64_t start, int64_t end, const char* label) {
    wy_value args[2] = {wy_value_i64(start), wy_value_i64(end)};
    CheckOk(editor.component().invoke(WY_ACTION_SET_SELECTION, args, 2), label);
  };
  auto set_caret = [&](auto& editor, int64_t caret, const char* label) {
    CheckOk(editor.component().invoke_i64(WY_ACTION_SET_CARET, caret), label);
  };

  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f);
  wenyi::ui::Input input(page, "Repeat input");
  wenyi::ui::TextArea area(page, "Repeat area");

  const std::string cjk = "\xE4\xBD\xA0";
  const std::string emoji = "\xF0\x9F\x98\x80";
  const std::string mixed = "A" + cjk + emoji + "B";
  const std::string area_text = "A" + cjk + emoji + "BC";

  // Repeated Backspace erases one UTF-8 scalar per event across ASCII, CJK and
  // a four-byte emoji in both editor wrappers.
  input.value(mixed);
  set_caret(input, static_cast<int64_t>(mixed.size()), "editor repeat input caret");
  input.focus(true);
  dispatch_key(WY_KEY_BACKSPACE, 0, false);
  expect_value(input, "A" + cjk + emoji, "editor repeat input backspace initial");
  Check(input.caret() == 8, "editor repeat input backspace initial caret");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(input, "A" + cjk, "editor repeat input backspace removes emoji");
  Check(input.caret() == 4, "editor repeat input backspace emoji caret");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(input, "A", "editor repeat input backspace removes cjk");
  Check(input.caret() == 1, "editor repeat input backspace cjk caret");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(input, "", "editor repeat input backspace removes ascii");
  Check(input.caret() == 0, "editor repeat input backspace ascii caret");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(input, "", "editor repeat input backspace start is a no-op");
  Check(input.caret() == 0, "editor repeat input backspace start caret");

  area.value(mixed);
  set_caret(area, static_cast<int64_t>(mixed.size()), "editor repeat text area caret");
  area.focus(true);
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(area, "A" + cjk + emoji, "editor repeat text area backspace removes ascii");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(area, "A" + cjk, "editor repeat text area backspace removes emoji");

  // A repeated Backspace with a selection removes the selection once, then
  // collapses to the caret and erases preceding scalars.
  area.value(area_text);
  set_selection(area, 1, 8, "editor repeat text area selection");
  Check(area.selection_start() == 1 && area.selection_end() == 8,
        "editor repeat text area selection stored");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(area, "ABC", "editor repeat text area backspace removes selection once");
  Check(area.caret() == 1 && area.selection_start() == 1 && area.selection_end() == 1,
        "editor repeat text area selection collapses to caret");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(area, "BC", "editor repeat text area backspace continues after selection");
  Check(area.caret() == 0, "editor repeat text area backspace caret after selection");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(area, "BC", "editor repeat text area backspace start is a no-op");

  // Repeated Delete moves forward through the same UTF-8 scalar boundaries.
  input.focus(true);
  input.value(mixed);
  set_caret(input, 0, "editor repeat input delete caret");
  dispatch_key(WY_KEY_DELETE, 0, false);
  expect_value(input, cjk + emoji + "B", "editor repeat input delete initial");
  Check(input.caret() == 0, "editor repeat input delete initial caret");
  dispatch_key(WY_KEY_DELETE, 0, true);
  expect_value(input, emoji + "B", "editor repeat input delete removes cjk");
  dispatch_key(WY_KEY_DELETE, 0, true);
  expect_value(input, "B", "editor repeat input delete removes emoji");
  dispatch_key(WY_KEY_DELETE, 0, true);
  expect_value(input, "", "editor repeat input delete removes ascii");
  dispatch_key(WY_KEY_DELETE, 0, true);
  expect_value(input, "", "editor repeat input delete end is a no-op");

  // Repeated Left/Right navigation moves across UTF-8 scalars.
  input.value(mixed);
  set_caret(input, 0, "editor repeat input left right caret");
  dispatch_key(WY_KEY_RIGHT, 0, true);
  Check(input.caret() == 1, "editor repeat right over ascii");
  dispatch_key(WY_KEY_RIGHT, 0, true);
  Check(input.caret() == 4, "editor repeat right over cjk");
  dispatch_key(WY_KEY_RIGHT, 0, true);
  Check(input.caret() == 8, "editor repeat right over emoji");
  dispatch_key(WY_KEY_RIGHT, 0, true);
  Check(input.caret() == 9, "editor repeat right reaches end");
  dispatch_key(WY_KEY_RIGHT, 0, true);
  Check(input.caret() == 9, "editor repeat right clamps at end");
  dispatch_key(WY_KEY_LEFT, 0, true);
  Check(input.caret() == 8, "editor repeat left over ascii");
  dispatch_key(WY_KEY_LEFT, 0, true);
  Check(input.caret() == 4, "editor repeat left over emoji");
  dispatch_key(WY_KEY_LEFT, 0, true);
  Check(input.caret() == 1, "editor repeat left over cjk");
  dispatch_key(WY_KEY_LEFT, 0, true);
  Check(input.caret() == 0, "editor repeat left reaches start");
  dispatch_key(WY_KEY_LEFT, 0, true);
  Check(input.caret() == 0, "editor repeat left clamps at start");

  // Repeated Home/End and shifted navigation update the selection.
  input.value("abc");
  set_caret(input, 0, "editor repeat input home end caret");
  dispatch_key(WY_KEY_END, 0, true);
  Check(input.caret() == 3, "editor repeat end moves caret");
  dispatch_key(WY_KEY_HOME, 0, true);
  Check(input.caret() == 0, "editor repeat home moves caret");
  dispatch_key(WY_KEY_RIGHT, WY_MOD_SHIFT, true);
  Check(input.selection_start() == 0 && input.selection_end() == 1 && input.caret() == 1,
        "editor repeat shift right extends selection to 1");
  dispatch_key(WY_KEY_RIGHT, WY_MOD_SHIFT, true);
  Check(input.selection_start() == 0 && input.selection_end() == 2 && input.caret() == 2,
        "editor repeat shift right extends selection to 2");
  dispatch_key(WY_KEY_RIGHT, WY_MOD_SHIFT, true);
  Check(input.selection_start() == 0 && input.selection_end() == 3 && input.caret() == 3,
        "editor repeat shift right extends selection to 3");
  dispatch_key(WY_KEY_LEFT, WY_MOD_SHIFT, true);
  Check(input.selection_start() == 0 && input.selection_end() == 2 && input.caret() == 2,
        "editor repeat shift left shrinks selection");

  // Ctrl+A and C/V/X/Z/Y stay edge-triggered under key repeat.
  set_selection(input, 1, 1, "editor repeat ctrl a setup");
  dispatch_key('a', WY_MOD_CTRL, true);
  Check(input.selection_start() == 1 && input.selection_end() == 1,
        "editor repeat ctrl+a repeat suppressed");
  dispatch_key('a', WY_MOD_CTRL, false);
  Check(input.selection_start() == 0 && input.selection_end() == 3,
        "editor repeat ctrl+a selects all");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(input, "", "editor repeat backspace removes ctrl+a selection");
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(input, "", "editor repeat backspace after ctrl+a collapse is a no-op");

  g_editor_repeat_platform.clipboard = "Z";
  g_editor_repeat_platform.clipboard_writes = 0;
  input.value("abc");
  set_caret(input, 3, "editor repeat paste caret");
  input.focus(true);
  dispatch_key('v', WY_MOD_CTRL, false);
  expect_value(input, "abcZ", "editor repeat ctrl+v pastes once");
  Check(input.caret() == 4, "editor repeat ctrl+v caret");
  dispatch_key('v', WY_MOD_CTRL, true);
  expect_value(input, "abcZ", "editor repeat ctrl+v repeat suppressed");
  set_selection(input, 1, 1, "editor repeat ctrl a paste setup");
  dispatch_key('a', WY_MOD_CTRL, true);
  Check(input.selection_start() == 1 && input.selection_end() == 1,
        "editor repeat ctrl+a after paste repeat suppressed");
  dispatch_key('a', WY_MOD_CTRL, false);
  Check(input.selection_start() == 0 && input.selection_end() == 4,
        "editor repeat ctrl+a selects pasted text");

  g_editor_repeat_platform.clipboard = "Z";
  g_editor_repeat_platform.clipboard_writes = 0;
  dispatch_key('c', WY_MOD_CTRL, true);
  Check(g_editor_repeat_platform.clipboard_writes == 0 && g_editor_repeat_platform.clipboard == "Z",
        "editor repeat ctrl+c repeat suppressed");
  dispatch_key('c', WY_MOD_CTRL, false);
  Check(g_editor_repeat_platform.clipboard_writes == 1 &&
            g_editor_repeat_platform.clipboard == "abcZ",
        "editor repeat ctrl+c copies selection");
  dispatch_key('c', WY_MOD_CTRL, true);
  Check(g_editor_repeat_platform.clipboard_writes == 1, "editor repeat ctrl+c does not copy again");
  dispatch_key('x', WY_MOD_CTRL, true);
  expect_value(input, "abcZ", "editor repeat ctrl+x repeat suppressed");
  Check(g_editor_repeat_platform.clipboard_writes == 1, "editor repeat ctrl+x repeat does not cut");
  dispatch_key('x', WY_MOD_CTRL, false);
  expect_value(input, "", "editor repeat ctrl+x cuts selection");
  Check(g_editor_repeat_platform.clipboard_writes == 2 &&
            g_editor_repeat_platform.clipboard == "abcZ",
        "editor repeat ctrl+x writes clipboard once");
  dispatch_key('x', WY_MOD_CTRL, true);
  Check(g_editor_repeat_platform.clipboard_writes == 2,
        "editor repeat ctrl+x repeat after cut suppressed");

  CheckOk(input.component().invoke_str(WY_ACTION_SET_VALUE, "one"), "editor repeat undo base");
  CheckOk(input.component().invoke_str(WY_ACTION_SET_VALUE, "two"), "editor repeat undo head");
  dispatch_key('z', WY_MOD_CTRL, true);
  expect_value(input, "two", "editor repeat ctrl+z repeat suppressed");
  dispatch_key('z', WY_MOD_CTRL, false);
  expect_value(input, "one", "editor repeat ctrl+z undoes once");
  dispatch_key('z', WY_MOD_CTRL, true);
  expect_value(input, "one", "editor repeat ctrl+z second repeat suppressed");
  dispatch_key('y', WY_MOD_CTRL, true);
  expect_value(input, "one", "editor repeat ctrl+y repeat suppressed");
  dispatch_key('y', WY_MOD_CTRL, false);
  expect_value(input, "two", "editor repeat ctrl+y redoes once");
  dispatch_key('y', WY_MOD_CTRL, true);
  expect_value(input, "two", "editor repeat ctrl+y second repeat suppressed");

  input.value("abc");
  set_caret(input, 3, "editor repeat key up caret");
  input.focus(true);
  dispatch_key(WY_KEY_BACKSPACE, 0, true, false);
  expect_value(input, "abc", "editor repeat key up with repeat does not delete");
  Check(input.caret() == 3, "editor repeat key up leaves caret");

  input.value("keep");
  set_caret(input, 4, "editor repeat read only input caret");
  input.read_only(true);
  input.focus(true);
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(input, "keep", "editor repeat read only input blocks backspace");
  dispatch_key(WY_KEY_DELETE, 0, true);
  expect_value(input, "keep", "editor repeat read only input blocks delete");
  Check(input.caret() == 4, "editor repeat read only input leaves caret");
  input.read_only(false);

  area.value("keep");
  set_caret(area, 4, "editor repeat read only text area caret");
  area.read_only(true);
  area.focus(true);
  dispatch_key(WY_KEY_BACKSPACE, 0, true);
  expect_value(area, "keep", "editor repeat read only text area blocks backspace");
  area.read_only(false);

  Check(window->ui().ok(), "editor repeat ui ok");
}

class TestListModel final : public wenyi::ui::ListModel {
 public:
  uint32_t count() const override { return 5; }
  wenyi::ui::ListItem item(uint32_t index) const override {
    wenyi::ui::ListItem result;
    result.text = "Model " + std::to_string(index);
    result.a11y_name = "Model item " + std::to_string(index);
    result.height = 24.0f;
    result.role = wenyi::client::A11yRole::kListItem;
    return result;
  }
};

void TestNativeWrappers() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 900;
  app_options.height = 700;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "wrapper application");
  if (!app.ok()) {
    return;
  }

  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "wrapper tests";
  window_options.native.width = 900;
  window_options.native.height = 700;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "wrapper window");
  if (!window.ok()) {
    return;
  }

  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).gap(8.0f);
  auto card = wenyi::ui::Container(page);
  card.width_percent(100.0f).padding(16.0f).gap(8.0f);

  auto check_type = [](wenyi::ui::Element& element, uint32_t expected, const char* label) {
    const auto info = element.component().info();
    CheckOk(info, label);
    if (info.ok()) {
      Check(info.value().type_id == expected, label);
    }
    CheckOk(element.component().layout(), label);
  };

  wenyi::ui::Element generic(card);
  check_type(generic, WY_TYPE_COMPONENT, "generic Element wrapper");
  wenyi::ui::Component named_component(card);
  check_type(named_component, WY_TYPE_COMPONENT, "named Component wrapper");

  wenyi::ui::Button button(card, "Button", wenyi::ui::ButtonVariant::kSoft,
                           wenyi::ui::ControlSize::kLarge);
  check_type(button, WY_TYPE_BUTTON, "button native type");
  Check(button.variant() == wenyi::ui::ButtonVariant::kSoft &&
            button.size() == wenyi::ui::ControlSize::kLarge,
        "button variant and size");
  Check(button.label() == "Button", "button label getter");
  button.disabled(true);
  Check(button.disabled(), "button disabled getter");
  button.disabled(false);

  wenyi::ui::Text text(card, "Text wrapper");
  check_type(text, WY_TYPE_TEXT, "text native type");
  Check(text.text() == "Text wrapper", "text getter");

  wenyi::ui::Checkbox checkbox(card, "Checkbox", false);
  check_type(checkbox, WY_TYPE_CHECKBOX, "checkbox native type");
  checkbox.checked(true);
  Check(checkbox.checked(), "checkbox checked property");
  int checkbox_changes = 0;
  CheckOk(checkbox.on_change([&checkbox_changes](bool) { ++checkbox_changes; }),
          "checkbox on_change");
  checkbox.toggle();
  Check(checkbox_changes >= 1, "checkbox toggle event");
  Check(!checkbox.checked(), "checkbox toggle value");
  checkbox.indeterminate(true).size(wenyi::ui::ControlSize::kLarge);
  Check(checkbox.indeterminate(), "checkbox indeterminate property");
  Check(checkbox.size() == wenyi::ui::ControlSize::kLarge, "checkbox size variant");
  checkbox.disabled(true);
  Check(checkbox.disabled(), "checkbox disabled property");
  checkbox.disabled(false);

  wenyi::ui::Radio radio(card, "Radio", false, 3, wenyi::ui::ControlSize::kSmall);
  check_type(radio, WY_TYPE_RADIO, "radio native type");
  radio.select();
  Check(radio.selected(), "radio select action");
  Check(radio.group() == 3, "radio group property");
  Check(radio.size() == wenyi::ui::ControlSize::kSmall, "radio size variant");

  wenyi::ui::Toggle toggle(card, "Toggle", false);
  check_type(toggle, WY_TYPE_TOGGLE, "toggle native type");
  toggle.toggle();
  Check(toggle.checked(), "toggle action");
  toggle.size(wenyi::ui::ControlSize::kLarge);
  Check(toggle.size() == wenyi::ui::ControlSize::kLarge, "toggle size variant");

  wenyi::ui::Range range(card, 0.25, 0.0, 1.0, 0.05);
  check_type(range, WY_TYPE_RANGE, "range native type");
  range.value(0.75);
  Check(range.value() > 0.7, "range value property");
  Check(range.minimum() == 0.0 && range.maximum() == 1.0 && range.step() == 0.05,
        "range bounds and step getters");
  range.size(wenyi::ui::ControlSize::kSmall);
  Check(range.size() == wenyi::ui::ControlSize::kSmall, "range size variant");
  range.increment();
  Check(range.value() > 0.75, "range increment action");

  wenyi::ui::TextArea text_area(card, "Multiline placeholder");
  check_type(text_area, WY_TYPE_TEXT_AREA, "text area native type");
  text_area.value("line one\nline two");
  CheckOk(text_area.value(), "text area value getter");
  if (text_area.value().ok()) {
    Check(text_area.value().value().find("line two") != std::string::npos,
          "text area value round-trip");
  }
  text_area.max_length(120).size(wenyi::ui::ControlSize::kLarge);
  Check(text_area.max_length() == 120, "text area max length");
  Check(text_area.size() == wenyi::ui::ControlSize::kLarge, "text area size variant");
  text_area.secure(true);
  Check(text_area.secure(), "text area secure property");
  text_area.secure(false);
  text_area.read_only(true);
  Check(text_area.read_only(), "text area read-only getter");
  text_area.read_only(false);
  text_area.undo();
  text_area.redo();
  text_area.clear();

  wenyi::ui::Input input_field(card, "Input field");
  check_type(input_field, WY_TYPE_INPUT, "input native type");
  input_field.value("selection");
  input_field.max_length(64).read_only(true).secure(true);
  Check(input_field.max_length() == 64 && input_field.read_only() && input_field.secure(),
        "input property surface");
  input_field.read_only(false).secure(false);
  input_field.undo();
  input_field.redo();
  input_field.clear();
  Check(input_field.caret() >= 0 && input_field.selection_start() >= 0,
        "input caret/selection getters");

  wenyi::ui::Term term(card, wenyi::client::Style{}.width(240.0f).height(64.0f));
  check_type(term, WY_TYPE_TERM, "term native type");
  term.cell_size(8.0, 16.0);
  term.write("hello\r\nworld");
  const auto term_row = term.row_text(0);
  Check(term_row.ok() && term_row.value() == "hello", "term row text query");
  Check(term.columns() > 0 && term.rows() > 0, "term grid dimensions");
  term.set_selection(0, 0, 0, 5);
  const auto term_selection = term.selected_text();
  Check(term_selection.ok() && term_selection.value() == "hello", "term selected text query");
  term.clear_selection();
  int64_t term_matches = 0;
  term.search("world", 0, &term_matches);
  Check(term_matches == 1, "term search count");
  term.write("\x1b]2;Client Term\x07");
  const auto term_title = term.title();
  Check(term_title.ok() && term_title.value() == "Client Term", "term title property");
  term.set_palette_color(1, wenyi::client::Color{1, 2, 3, 255});
  term.clear_scrollback();
  term.reset();
  Check(term.title().ok() && term.title().value().empty(), "term reset clears title");

#if defined(WY_MEDIA_TEST_CORE_PATH)
#if defined(_WIN32)
  _putenv_s("WENYI_MEDIA_CORE", WY_MEDIA_TEST_CORE_PATH);
#else
  setenv("WENYI_MEDIA_CORE", WY_MEDIA_TEST_CORE_PATH, 1);
#endif
  wenyi::ui::MediaView media(card, wenyi::client::Style{}.width(160.0f).height(100.0f));
  check_type(media, WY_TYPE_MEDIA_VIEW, "media view native type");
  Check(media.backend_available(), "media view test backend available");
  media.source("test:video");
  Check(media.state() == WY_MEDIA_STATE_PAUSED, "media source loads paused");
  Check(media.duration() == 4000, "media duration");
  const auto media_title = media.title();
  Check(media_title.ok() && media_title.value() == "Test Clip", "media title");
  media.play();
  Check(media.state() == WY_MEDIA_STATE_PLAYING, "media play state");
  media.pause();
  media.volume(0.25).loop(true).controls_visible(true);
  Check(media.state() == WY_MEDIA_STATE_PAUSED, "media pause state");
  media.toggle_mute();
  media.seek(500);
  Check(media.position() == 500, "media seek position");
  media.seek_relative(-200);
  Check(media.position() == 300, "media relative seek position");
  media.stop();
  Check(media.state() == WY_MEDIA_STATE_STOPPED, "media stop state");
#endif

  wenyi::ui::Slot slot(card, "test-slot");
  check_type(slot, WY_TYPE_CONTAINER, "slot wraps native Container");
  Check(slot.name() == "test-slot", "slot keeps its composition name");

  wenyi::ui::Divider divider(card);
  check_type(divider, WY_TYPE_DIVIDER, "divider native type");
  divider.vertical(true).thickness(2.0f).color(wenyi::client::Color::rgb(0x223344));
  Check(divider.vertical() && divider.thickness() == 2.0f, "divider getters");
  CheckOk(divider.color(), "divider color getter");
  wenyi::ui::Spacer spacer(card, 12.0f);
  check_type(spacer, WY_TYPE_SPACER, "spacer native type");
  Check(spacer.size() == 12.0f && !spacer.vertical(), "spacer getters");
  spacer.vertical(true);
  Check(spacer.vertical(), "spacer vertical property");
  wenyi::ui::FocusScope focus(card);
  check_type(focus, WY_TYPE_FOCUS_SCOPE, "focus scope native type");
  auto focus_child = wenyi::ui::Container(focus);
  focus_child.width(40.0f).height(20.0f);
  focus.add_focusable(focus_child);
  focus.focus_next();
  Check(focus.focusable_count() >= 1, "focus scope focusable count");
  Check(!focus.trap_focus(), "focus scope trap getter");

  wenyi::ui::Badge badge(card, "9");
  check_type(badge, WY_TYPE_BADGE, "badge native type");
  badge.count(12, 99);
  Check(badge.count() == 12 && badge.max_count() == 99, "badge count properties");
  CheckOk(badge.text(), "badge text getter");

  wenyi::ui::ProgressBar progress(card, 0.4);
  check_type(progress, WY_TYPE_PROGRESS_BAR, "progress native type");
  progress.progress(0.7);
  Check(progress.progress() > 0.6, "progress property");
  progress.vertical(true);
  Check(progress.vertical(), "progress vertical property");

  wenyi::ui::Spinner spinner(card, 24.0f);
  check_type(spinner, WY_TYPE_SPINNER, "spinner native type");
  Check(spinner.size() > 20.0f, "spinner size getter");
  spinner.tick(0.016);

  int icon_clicks = 0;
  wenyi::ui::IconButton icon(card, "+");
  check_type(icon, WY_TYPE_ICON_BUTTON, "icon button native type");
  icon.variant(wenyi::ui::ButtonVariant::kSoft).size(wenyi::ui::ControlSize::kLarge);
  Check(icon.variant() == wenyi::ui::ButtonVariant::kSoft, "icon button variant");
  Check(icon.control_size() == wenyi::ui::ControlSize::kLarge, "icon button size");
  CheckOk(icon.on_activate([&icon_clicks](const wenyi::client::ComponentEvent&) { ++icon_clicks; }),
          "icon button subscription");
  CheckOk(icon.activate(), "icon button activate");
  Check(icon_clicks == 1, "icon button activation event");

  wenyi::ui::ScrollBar scrollbar(card, true, 0.3, 0.0, 1.0, 6.0f);
  check_type(scrollbar, WY_TYPE_SCROLLBAR, "scrollbar native type");
  scrollbar.value(0.8);
  Check(scrollbar.value() > 0.7, "scrollbar value property");
  Check(scrollbar.vertical() && scrollbar.minimum() == 0.0 && scrollbar.maximum() == 1.0,
        "scrollbar bounds getters");
  Check(!scrollbar.dragging(), "scrollbar dragging getter");

  wenyi::ui::ScrollArea scroll_area(card, 80.0f);
  check_type(scroll_area, WY_TYPE_SCROLL_AREA, "scroll area native type");
  scroll_area.max_offset(200.0);
  scroll_area.offset(40.0);
  Check(scroll_area.offset() > 30.0, "scroll area offset property");

  auto scroll_content = wenyi::ui::Text(scroll_area, "Scroll content");
  scroll_content.absolute().left(0.0f).top(0.0f).width(100.0f).height(200.0f);
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll area layout commit");
  Check(scroll_area.viewport_extent() > 0.0, "scroll area viewport extent");
  Check(scroll_area.content_extent() >= 0.0, "scroll area content extent");

  // Core applies ScrollArea offsets as a post-layout transform. Exercise the
  // same wheel path that the C ABI acceptance test covers; changing the offset
  // to its existing value is not a transform transition.
  const auto scroll_rect = scroll_area.layout();
  Check(scroll_rect.ok(), "scroll area layout available");
  if (scroll_rect.ok()) {
    scroll_area.offset(0.0).max_offset(200.0);
    CheckOk(window->commit(WY_COMMIT_FORCE), "scroll area wheel reset");
    const auto reset_before = scroll_content.layout();
    Check(reset_before.ok(), "scroll area content layout before wheel");
    const wy_status wheel_status =
        wy_context_inject_wheel(window->context().native_handle(), scroll_rect.value().x + 10.0f,
                                scroll_rect.value().y + 10.0f, 0.0f, 30.0f, 0);
    Check(wheel_status == WY_OK, "scroll area wheel injection");
    CheckOk(window->commit(WY_COMMIT_FORCE), "scroll area wheel commit");
    const auto wheel_after = scroll_content.layout();
    Check(wheel_after.ok(), "scroll area content layout after wheel");
    if (reset_before.ok() && wheel_after.ok()) {
      Check(std::fabs((reset_before.value().y - wheel_after.value().y) - 30.0f) < 0.01f,
            "scroll area applies core wheel transform");
      Check(scroll_area.offset() >= 29.0, "scroll area wheel updated offset");
    }

    scroll_area.offset(0.0);
    CheckOk(window->commit(WY_COMMIT_FORCE), "scroll area action reset");
    const auto action_before = scroll_content.layout();
    Check(action_before.ok(), "scroll area content layout before scroll-to");
    scroll_area.scroll_to(30.0);
    const auto action_after = scroll_content.layout();
    Check(action_after.ok(), "scroll area content layout after scroll-to");
    if (action_before.ok() && action_after.ok()) {
      Check(std::fabs((action_before.value().y - action_after.value().y) - 30.0f) < 0.01f,
            "scroll area applies core scroll-to transform");
    }
  }

  wenyi::ui::Popup popup(card);
  check_type(popup, WY_TYPE_POPUP, "popup native type");
  wenyi::ui::Text popup_label(popup, "Popup");
  popup_label.width(120.0f).height(40.0f);
  int popup_requested = 0;
  int popup_dismissed = 0;
  bool popup_veto = false;
  CheckOk(popup.on_dismiss_requested(
              [&popup_requested, &popup_veto](const wenyi::client::ComponentEvent&) -> int32_t {
                ++popup_requested;
                return popup_veto ? WY_EVENT_STOP : WY_EVENT_CONTINUE;
              }),
          "popup dismiss request subscription");
  CheckOk(popup.on_dismissed(
              [&popup_dismissed](const wenyi::client::ComponentEvent&) { ++popup_dismissed; }),
          "popup dismissed subscription");
  popup.anchor(button)
      .placement(WY_POPUP_PLACEMENT_BOTTOM_START)
      .collision_padding(4.0)
      .arrow_size(6.0)
      .match_anchor_width(true)
      .rtl(false)
      .layer_z(80)
      .close_on_escape(true)
      .close_on_backdrop(true)
      .close_on_focus_loss(true)
      .scroll_lock(true)
      .focus_trap(true)
      .modal(false)
      .return_focus(button)
      .return_focus_fallback(button);
  popup.show();
  CheckOk(window->commit(WY_COMMIT_FORCE), "popup show commit");
  const auto popup_placement = popup.placement_info();
  CheckOk(popup_placement, "popup placement query");
  if (popup_placement.ok()) {
    Check((popup_placement.value().flags & WY_OVERLAY_PLACEMENT_FLAG_MATCH_WIDTH) != 0,
          "popup match-anchor-width flag");
    Check((popup_placement.value().flags & WY_OVERLAY_PLACEMENT_FLAG_ARROW) != 0,
          "popup arrow geometry flag");
    Check(popup_placement.value().requested_placement == WY_POPUP_PLACEMENT_BOTTOM_START,
          "popup requested placement");
  }
  const auto popup_layer = popup.layer_info();
  CheckOk(popup_layer, "popup layer query");
  if (popup_layer.ok()) {
    Check((popup_layer.value().flags & WY_OVERLAY_LAYER_FLAG_OPEN) != 0, "popup open layer flag");
    Check((popup_layer.value().flags & WY_OVERLAY_LAYER_FLAG_FOCUS_TRAP) != 0,
          "popup focus trap layer flag");
    Check((popup_layer.value().flags & WY_OVERLAY_LAYER_FLAG_SCROLL_LOCK) != 0,
          "popup scroll lock layer flag");
    Check(popup_layer.value().z_index == 80, "popup explicit layer z");
    Check(popup_layer.value().scroll_lock_depth == 1u, "popup scroll lock depth");
    Check((popup_layer.value().dismiss_policy & WY_OVERLAY_DISMISS_POLICY_ESCAPE) != 0,
          "popup escape dismiss policy");
  }
  popup.dismiss(WY_OVERLAY_DISMISS_REASON_FOCUS_LOSS);
  Check(!popup.open() && popup_requested == 1 && popup_dismissed == 1,
        "popup dismiss reason action");
  popup.show();
  CheckOk(window->commit(WY_COMMIT_FORCE), "popup reopen commit");
  popup_veto = true;
  popup.dismiss();
  Check(popup.open() && popup_requested == 2 && popup_dismissed == 1,
        "popup dismiss veto keeps layer open");
  popup_veto = false;
  popup.dismiss();
  Check(!popup.open() && popup_requested == 3 && popup_dismissed == 2,
        "popup dismiss after clearing veto");
  popup.open_at(20.0, 30.0);
  Check(popup.open(), "popup open-at action");
  CheckOk(window->commit(WY_COMMIT_FORCE), "popup open-at commit");
  popup.hide();
  Check(!popup.open(), "popup hide action");

  int popup_trigger_events = 0;
  CheckOk(popup.on_trigger_changed([&popup_trigger_events](const wenyi::client::ComponentEvent&) {
    ++popup_trigger_events;
  }),
          "popup trigger changed subscription");
  popup.trigger(button);
  Check(popup_trigger_events == 1, "popup trigger attach emits event");
  const auto popup_trigger = popup.component().trigger();
  CheckOk(popup_trigger, "popup trigger property read");
  Check(popup_trigger.ok() && popup_trigger.value() == button.handle(),
        "popup trigger property matches attached element");
  popup.open_at(20.0, 30.0);
  Check(popup.open(), "popup trigger open-at action");
  CheckOk(window->commit(WY_COMMIT_FORCE), "popup trigger open-at commit");
  const auto open_at_placement = popup.placement_info();
  CheckOk(open_at_placement, "popup trigger open-at placement query");
  if (open_at_placement.ok()) {
    Check(open_at_placement.value().anchor == 0, "popup open-at ignores trigger anchor");
    Check(std::fabs(open_at_placement.value().rect.x - 20.0f) < 0.1f, "popup open-at point x");
    Check(std::fabs(open_at_placement.value().rect.y - 30.0f) < 0.1f, "popup open-at point y");
  }
  popup.hide();
  CheckOk(popup.component().set_handle(WY_PROP_ANCHOR, 0), "popup anchor reset after open-at");
  CheckOk(window->commit(WY_COMMIT_FORCE), "popup anchor reset commit");
  CheckOk(button.component().activate(), "popup trigger activation opens");
  Check(popup.open(), "popup opened through trigger activation");
  const auto trigger_placement = popup.placement_info();
  CheckOk(trigger_placement, "popup trigger placement query");
  if (trigger_placement.ok()) {
    Check(trigger_placement.value().anchor == button.handle(),
          "popup trigger activation restores trigger anchor");
  }
  wy_a11y_info trigger_a11y = {};
  trigger_a11y.struct_size = sizeof(trigger_a11y);
  Check(wy_component_get_a11y(window->context().native_handle(), button.handle(), &trigger_a11y) ==
                WY_OK &&
            (trigger_a11y.flags & WY_A11Y_EXPANDED) != 0,
        "popup trigger expanded flag synchronized");
  CheckOk(button.component().activate(), "popup trigger activation closes");
  Check(!popup.open(), "popup closed through trigger activation");
  Check(popup.component().get_i64(WY_PROP_LAST_DISMISS_REASON).value_or(0) ==
            WY_OVERLAY_DISMISS_REASON_TRIGGER_TOGGLE,
        "popup trigger toggle dismissal reason");
  popup.detach_trigger();
  const auto detached_trigger = popup.component().trigger();
  Check(detached_trigger.ok() && detached_trigger.value() == 0,
        "popup trigger detached through wrapper");

  wenyi::ui::Tooltip tooltip(card, "Tooltip text");
  check_type(tooltip, WY_TYPE_TOOLTIP, "tooltip native type");
  int tooltip_shown = 0;
  int tooltip_hidden = 0;
  CheckOk(
      tooltip.on_shown([&tooltip_shown](const wenyi::client::ComponentEvent&) { ++tooltip_shown; }),
      "tooltip shown subscription");
  CheckOk(tooltip.on_hidden(
              [&tooltip_hidden](const wenyi::client::ComponentEvent&) { ++tooltip_hidden; }),
          "tooltip hidden subscription");
  tooltip.show();
  Check(tooltip.open() && tooltip_shown == 1, "tooltip show action");
  tooltip.hide();
  Check(!tooltip.open() && tooltip_hidden == 1, "tooltip hide action");
  tooltip.show();
  tooltip.dismiss();
  Check(!tooltip.open() && tooltip_hidden >= 2, "tooltip dismiss action");

  int confirmed = 0;
  int canceled = 0;
  int modal_dismissed = 0;
  int modal_opened = 0;
  int modal_closed = 0;
  int modal_shown = 0;
  int modal_hidden = 0;
  wenyi::ui::Modal modal(card, "Confirm", "Continue?");
  check_type(modal, WY_TYPE_MODAL, "modal native type");
  modal.focus_trap(true);
  Check(modal.component().get_bool(WY_PROP_FOCUS_TRAP).value_or(false),
        "modal focus_trap property enabled");
  modal.focus_trap(false);
  Check(!modal.component().get_bool(WY_PROP_FOCUS_TRAP).value_or(true),
        "modal focus_trap property disabled");
  modal.focus_trap(true);
  Check(modal.component().get_bool(WY_PROP_FOCUS_TRAP).value_or(false),
        "modal focus_trap property restored");
  CheckOk(modal.on_confirmed([&confirmed](const wenyi::client::ComponentEvent&) { ++confirmed; }),
          "modal confirm subscription");
  CheckOk(modal.on_canceled([&canceled](const wenyi::client::ComponentEvent&) { ++canceled; }),
          "modal canceled subscription");
  CheckOk(modal.on_dismissed(
              [&modal_dismissed](const wenyi::client::ComponentEvent&) { ++modal_dismissed; }),
          "modal dismissed subscription");
  CheckOk(
      modal.on_opened([&modal_opened](const wenyi::client::ComponentEvent&) { ++modal_opened; }),
      "modal opened subscription");
  CheckOk(
      modal.on_closed([&modal_closed](const wenyi::client::ComponentEvent&) { ++modal_closed; }),
      "modal closed subscription");
  CheckOk(modal.on_shown([&modal_shown](const wenyi::client::ComponentEvent&) { ++modal_shown; }),
          "modal shown subscription");
  CheckOk(
      modal.on_hidden([&modal_hidden](const wenyi::client::ComponentEvent&) { ++modal_hidden; }),
      "modal hidden subscription");

  wy_context* native_ctx = window->context().native_handle();
  wenyi::client::Context& client_context = window->context();
  const wy_component modal_close =
      FindComponentByDebugName(native_ctx, modal.handle(), "modal.close");
  const wy_component modal_confirm =
      FindComponentByDebugName(native_ctx, modal.handle(), "modal.confirm");
  const wy_component modal_cancel =
      FindComponentByDebugName(native_ctx, modal.handle(), "modal.cancel");
  Check(modal_close != 0 && modal_confirm != 0 && modal_cancel != 0,
        "modal built-in close/confirm/cancel buttons exist");
  auto button_str = [&](wy_component handle, uint32_t property, const char* label) {
    const auto value = wenyi::client::Component::view(client_context, handle).get_str(property);
    CheckOk(value, label);
    return value.ok() ? value.value() : std::string();
  };
  if (modal_close != 0 && modal_confirm != 0 && modal_cancel != 0) {
    Check(button_str(modal_close, WY_PROP_LABEL, "modal close glyph") == "\xC3\x97",
          "modal close button keeps the multiplication-sign glyph");
    Check(button_str(modal_close, WY_PROP_A11Y_NAME, "modal close default a11y") == "Close",
          "modal close default accessible name");
    Check(button_str(modal_close, WY_PROP_TOOLTIP, "modal close default tooltip") == "Close",
          "modal close default tooltip");
    Check(button_str(modal_confirm, WY_PROP_LABEL, "modal confirm default label") == "Confirm",
          "modal confirm default label");
    Check(button_str(modal_confirm, WY_PROP_A11Y_NAME, "modal confirm default a11y") == "Confirm",
          "modal confirm default accessible name");
    Check(button_str(modal_confirm, WY_PROP_TOOLTIP, "modal confirm default tooltip") == "Confirm",
          "modal confirm default tooltip");
    Check(button_str(modal_cancel, WY_PROP_LABEL, "modal cancel default label") == "Cancel",
          "modal cancel default label");
    Check(button_str(modal_cancel, WY_PROP_A11Y_NAME, "modal cancel default a11y") == "Cancel",
          "modal cancel default accessible name");
    Check(button_str(modal_cancel, WY_PROP_TOOLTIP, "modal cancel default tooltip") == "Cancel",
          "modal cancel default tooltip");
    const auto confirm_property = modal.component().get_str(WY_PROP_CONFIRM_LABEL);
    const auto cancel_property = modal.component().get_str(WY_PROP_CANCEL_LABEL);
    Check(confirm_property.ok() && confirm_property.value() == "Confirm",
          "modal default confirm property");
    Check(cancel_property.ok() && cancel_property.value() == "Cancel",
          "modal default cancel property");
  }
  modal.confirm_label("Accept").cancel_label("Discard").close_label("Dismiss dialog");
  if (modal_close != 0 && modal_confirm != 0 && modal_cancel != 0) {
    Check(button_str(modal_confirm, WY_PROP_LABEL, "modal confirm custom label") == "Accept",
          "confirm_label updates built-in confirm button");
    Check(button_str(modal_confirm, WY_PROP_A11Y_NAME, "modal confirm custom a11y") == "Accept",
          "confirm_label updates confirm accessible name");
    Check(button_str(modal_confirm, WY_PROP_TOOLTIP, "modal confirm custom tooltip") == "Accept",
          "confirm_label updates confirm tooltip");
    Check(button_str(modal_cancel, WY_PROP_LABEL, "modal cancel custom label") == "Discard",
          "cancel_label updates built-in cancel button");
    Check(button_str(modal_cancel, WY_PROP_A11Y_NAME, "modal cancel custom a11y") == "Discard",
          "cancel_label updates cancel accessible name");
    Check(button_str(modal_cancel, WY_PROP_TOOLTIP, "modal cancel custom tooltip") == "Discard",
          "cancel_label updates cancel tooltip");
    Check(
        button_str(modal_close, WY_PROP_A11Y_NAME, "modal close custom a11y") == "Dismiss dialog" &&
            button_str(modal_close, WY_PROP_TOOLTIP, "modal close custom tooltip") ==
                "Dismiss dialog" &&
            button_str(modal_close, WY_PROP_LABEL, "modal close glyph after label") == "\xC3\x97",
        "close_label updates close accessible name/tooltip without changing the glyph");
    const auto confirm_property = modal.component().get_str(WY_PROP_CONFIRM_LABEL);
    const auto cancel_property = modal.component().get_str(WY_PROP_CANCEL_LABEL);
    Check(confirm_property.ok() && confirm_property.value() == "Accept",
          "confirm_label updates modal property");
    Check(cancel_property.ok() && cancel_property.value() == "Discard",
          "cancel_label updates modal property");
  }
  modal.open(true);
  Check(modal.open() && modal_opened >= 1 && modal_shown >= 1, "modal open property");
  CheckOk(window->commit(WY_COMMIT_FORCE), "modal built-in button layout commit");
  if (modal_close != 0 && modal_confirm != 0 && modal_cancel != 0) {
    const auto modal_rect = modal.layout();
    CheckOk(modal_rect, "modal layout with built-in buttons");
    if (modal_rect.ok()) {
      const wy_rect outer = modal_rect.value();
      auto inside = [&](const wy_rect& child) {
        return child.w > 0.0f && child.h > 0.0f && child.x >= outer.x - 0.05f &&
               child.y >= outer.y - 0.05f && child.x + child.w <= outer.x + outer.w + 0.05f &&
               child.y + child.h <= outer.y + outer.h + 0.05f;
      };
      const auto close_rect = wenyi::client::Component::view(client_context, modal_close).layout();
      const auto confirm_rect =
          wenyi::client::Component::view(client_context, modal_confirm).layout();
      const auto cancel_rect =
          wenyi::client::Component::view(client_context, modal_cancel).layout();
      CheckOk(close_rect, "modal close button layout");
      CheckOk(confirm_rect, "modal confirm button layout");
      CheckOk(cancel_rect, "modal cancel button layout");
      if (close_rect.ok()) {
        Check(inside(close_rect.value()), "modal close button inside modal content");
      }
      if (confirm_rect.ok()) {
        Check(inside(confirm_rect.value()), "modal confirm button inside modal content");
        Check(confirm_rect.value().y > outer.y + 20.0f,
              "modal confirm button sits in the footer below the title/message");
      }
      if (cancel_rect.ok()) {
        Check(inside(cancel_rect.value()), "modal cancel button inside modal content");
      }
      if (confirm_rect.ok() && cancel_rect.ok()) {
        Check(cancel_rect.value().x >= confirm_rect.value().x + confirm_rect.value().w - 0.05f,
              "modal cancel button follows confirm button in the footer row");
        Check(std::fabs(cancel_rect.value().y - confirm_rect.value().y) <= 0.05f,
              "modal footer buttons share one row");
      }
    }
    CheckOk(modal.component().invoke(WY_ACTION_FOCUS_FIRST), "modal focus first");
    Check(wenyi::client::Component::view(client_context, modal_close)
              .get_bool(WY_PROP_FOCUSED)
              .value_or(false),
          "modal built-in close button is in the focus order");
    CheckOk(modal.component().invoke(WY_ACTION_FOCUS_NEXT), "modal focus next");
    Check(wenyi::client::Component::view(client_context, modal_confirm)
              .get_bool(WY_PROP_FOCUSED)
              .value_or(false),
          "modal built-in confirm button is in the focus order");
    CheckOk(modal.component().invoke(WY_ACTION_FOCUS_NEXT), "modal focus next again");
    Check(wenyi::client::Component::view(client_context, modal_cancel)
              .get_bool(WY_PROP_FOCUSED)
              .value_or(false),
          "modal built-in cancel button is in the focus order");
  }
  modal.confirm();
  Check(confirmed == 1, "modal confirm event");
  Check(!modal.open() && modal_closed >= 1 && modal_hidden >= 1, "modal closes on confirm");
  modal.open(true);
  modal.dismiss();
  Check(!modal.open() && modal_dismissed == 1 && modal_hidden >= 2, "modal dismiss action");
  if (modal_confirm != 0 && modal_cancel != 0 && modal_close != 0) {
    modal.open(true);
    CheckOk(wenyi::client::Component::view(client_context, modal_confirm).activate(),
            "modal built-in confirm activation");
    Check(!modal.open() && confirmed == 2 && modal_closed >= 2,
          "modal built-in confirm closes and emits confirmed/closed");
    modal.open(true);
    CheckOk(wenyi::client::Component::view(client_context, modal_cancel).activate(),
            "modal built-in cancel activation");
    Check(!modal.open() && canceled >= 1 && modal_closed >= 3,
          "modal built-in cancel closes and emits canceled/closed");
    modal.open(true);
    CheckOk(wenyi::client::Component::view(client_context, modal_close).activate(),
            "modal built-in close activation");
    Check(!modal.open() && modal_dismissed >= 2 && modal_hidden >= 3,
          "modal built-in close dismisses and emits dismissed/hidden");
  }

  wenyi::ui::Notification notification(card, "Saved");
  check_type(notification, WY_TYPE_NOTIFICATION, "notification native type");
  int notification_shown = 0;
  int notification_hidden = 0;
  int notification_dismissed = 0;
  CheckOk(notification.on_shown([&notification_shown](const wenyi::client::ComponentEvent&) {
    ++notification_shown;
  }),
          "notification shown subscription");
  CheckOk(notification.on_hidden([&notification_hidden](const wenyi::client::ComponentEvent&) {
    ++notification_hidden;
  }),
          "notification hidden subscription");
  CheckOk(
      notification.on_dismissed([&notification_dismissed](const wenyi::client::ComponentEvent&) {
        ++notification_dismissed;
      }),
      "notification dismissed subscription");
  const wy_component notification_dismiss =
      FindComponentByDebugName(native_ctx, notification.handle(), "notification.dismiss");
  Check(notification_dismiss != 0, "notification built-in dismiss button exists");
  if (notification_dismiss != 0) {
    Check(button_str(notification_dismiss, WY_PROP_LABEL, "notification dismiss default label") ==
              "Dismiss",
          "notification dismiss default label");
    Check(button_str(notification_dismiss, WY_PROP_A11Y_NAME,
                     "notification dismiss default a11y") == "Dismiss",
          "notification dismiss default accessible name");
    Check(button_str(notification_dismiss, WY_PROP_TOOLTIP,
                     "notification dismiss default tooltip") == "Dismiss",
          "notification dismiss default tooltip");
    notification.dismiss_label("Close notice");
    Check(button_str(notification_dismiss, WY_PROP_LABEL, "notification dismiss custom label") ==
              "Close notice",
          "dismiss_label updates built-in dismiss button");
    Check(button_str(notification_dismiss, WY_PROP_A11Y_NAME, "notification dismiss custom a11y") ==
                  "Close notice" &&
              button_str(notification_dismiss, WY_PROP_TOOLTIP,
                         "notification dismiss custom tooltip") == "Close notice",
          "dismiss_label updates accessible name and tooltip");
    notification.dismiss_label("Dismiss");
  }
  notification.duration_ms(1000).delay_ms(100).queue_max(4).show();
  Check(notification.component().get_i64(WY_PROP_DURATION_MS).value_or(0) == 1000,
        "notification duration property stored");
  Check(notification.component().get_i64(WY_PROP_DELAY_MS).value_or(0) == 100,
        "notification delay property stored");
  Check(notification.component().get_i64(WY_PROP_QUEUE_MAX).value_or(0) == 4,
        "notification queue_max property stored");
  Check(notification.open() && notification_shown == 1, "notification show");
  Check(notification.remaining_ms() >= 0 && notification.queue_count() >= 0,
        "notification runtime getters");
  notification.hide();
  Check(!notification.open() && notification_hidden >= 1, "notification hide");
  if (notification_dismiss != 0) {
    notification.show();
    CheckOk(window->commit(WY_COMMIT_FORCE), "notification built-in button layout commit");
    const auto notification_rect = notification.layout();
    const auto dismiss_rect =
        wenyi::client::Component::view(client_context, notification_dismiss).layout();
    CheckOk(notification_rect, "notification layout with built-in dismiss button");
    CheckOk(dismiss_rect, "notification dismiss button layout");
    if (notification_rect.ok() && dismiss_rect.ok()) {
      const wy_rect outer = notification_rect.value();
      const wy_rect button = dismiss_rect.value();
      Check(button.w > 0.0f && button.h > 0.0f && button.x >= outer.x - 0.05f &&
                button.y >= outer.y - 0.05f && button.x + button.w <= outer.x + outer.w + 0.05f &&
                button.y + button.h <= outer.y + outer.h + 0.05f,
            "notification dismiss button stays inside notification content");
      Check(button.y > outer.y + 20.0f,
            "notification dismiss button sits below the message instead of covering it");
    }
    CheckOk(wenyi::client::Component::view(client_context, notification_dismiss).activate(),
            "notification built-in dismiss activation");
    Check(!notification.open() && notification_dismissed >= 1 && notification_hidden >= 2,
          "notification built-in dismiss emits dismissed/hidden");
  }

  wenyi::ui::List list(card, 100.0f, 24.0f);
  check_type(list, WY_TYPE_LIST, "list native type");
  list.append_item("Alpha").append_item("Beta").append_item("Gamma");
  Check(list.item_count() == 3, "list item append");
  list.select(1);
  Check(list.selected_index() == 1, "list select action");
  list.set_item_text(0, "Alpha updated");
  list.scroll_to(10.0);
  Check(list.refresh().valid(), "list refresh action");
  Check(list.item_text(1).ok() && list.item_text(1).value() == "Beta", "list item text query");
  auto source = std::make_shared<TestListModel>();
  list.data_source(source);
  Check(list.item_count() == 5, "list data-provider count");
  auto provider_text = list.item_text(2);
  CheckOk(provider_text, "list data-provider item text");
  if (provider_text.ok()) {
    Check(provider_text.value() == "Model 2", "list data-provider text value");
  }
  list.notify_data(0, 5);
  CheckOk(window->commit(WY_COMMIT_FORCE), "list data-provider layout commit");
  const auto visible = list.visible_range();
  CheckOk(visible, "list visible range query");
  if (visible.ok()) {
    Check(visible.value().first == 0, "list visible range starts at the first row");
    Check(visible.value().last >= 4, "list visible range covers the viewport");
    Check(visible.value().count >= 5, "list visible range count covers the viewport");
  }
  CheckOk(list.scroll_metrics(), "list scroll metrics query");
  Check(list.first_materialized() == 0, "list first row materialized after layout");
  Check(list.last_materialized() >= 4, "list viewport rows materialized after layout");
  Check(list.materialized_count() >= 5, "list materialized count covers the viewport");
  Check(list.materialized_count() <= 6, "list virtualization keeps the retained rows bounded");
  list.clear_data_source();

  CheckOk(window->commit(WY_COMMIT_FORCE), "wrapper force commit");
  if (!window->ui().ok()) {
    std::fprintf(stderr, "wrapper ui failure: %s (%s)\n", window->ui().failure_message().c_str(),
                 window->ui().failure_operation().c_str());
  }
  Check(window->ui().ok(), "wrapper ui ok");
}

void TestClientScrollInteraction() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 520;
  app_options.height = 420;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "scroll interaction application");
  if (!app.ok()) {
    return;
  }

  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "scroll interaction tests";
  window_options.native.width = 520;
  window_options.native.height = 420;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "scroll interaction window");
  if (!window.ok()) {
    return;
  }

  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).gap(0.0f);
  wenyi::ui::ScrollView scroll(page, 240.0f);
  scroll.viewport().width(300.0f).height(240.0f);
  auto& content = scroll.content();
  content.gap(2.0f);
  auto first_row = std::make_unique<wenyi::ui::Text>(content, "Scroll interaction row 0");
  first_row->height(20.0f);
  for (int index = 1; index < 24; ++index) {
    wenyi::ui::Text(content, "Scroll interaction row " + std::to_string(index)).height(20.0f);
  }

  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll interaction layout commit");
  scroll.sync();
  const float initial_synced_maximum = scroll.maximum();
  Check(scroll.maximum() > 100.0f, "scroll interaction range");
  scroll.sync();
  Check(scroll.maximum() == initial_synced_maximum, "scroll sync no-op preserves range");
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll interaction synced layout commit");
  Check(scroll.maximum() == initial_synced_maximum, "scroll sync no-op keeps committed range");
  first_row->height(80.0f);
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll interaction grow commit");
  scroll.sync();
  Check(scroll.maximum() > initial_synced_maximum + 50.0f,
        "scroll sync refreshes changed geometry");
  first_row->height(20.0f);
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll interaction restore commit");
  scroll.sync();
  Check(std::fabs(scroll.maximum() - initial_synced_maximum) < 1.0f,
        "scroll sync restores geometry range");

  const auto viewport_rect = scroll.viewport().layout();
  CheckOk(viewport_rect, "scroll viewport layout");
  if (!viewport_rect.ok()) {
    return;
  }

  scroll.scroll_to(0.0f);
  const float wheel_x = viewport_rect.value().x + viewport_rect.value().w * 0.5f;
  const float wheel_y = viewport_rect.value().y + viewport_rect.value().h * 0.5f;
  Check(wy_context_inject_wheel(window->context().native_handle(), wheel_x, wheel_y, 0.0f, 48.0f,
                                0) == WY_OK,
        "scroll wheel inject down");
  Check(std::fabs(scroll.offset() - 48.0f) < 0.01f, "positive wheel delta scrolls down one step");
  Check(wy_context_inject_wheel(window->context().native_handle(), wheel_x, wheel_y, 0.0f, -48.0f,
                                0) == WY_OK,
        "scroll wheel inject up");
  Check(std::fabs(scroll.offset()) < 0.01f, "negative wheel delta scrolls up");

  scroll.scroll_to(0.0f);
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll thumb reset commit");
  const auto thumb_rect = scroll.thumb().layout();
  CheckOk(thumb_rect, "scroll thumb layout");
  if (!thumb_rect.ok()) {
    return;
  }
  const float pointer_x = thumb_rect.value().x + thumb_rect.value().w * 0.5f;
  const float pointer_y = thumb_rect.value().y + thumb_rect.value().h * 0.5f;
  const float grab = pointer_y - thumb_rect.value().y;
  const float travel = viewport_rect.value().h - thumb_rect.value().h;
  Check(travel > 0.0f, "scroll thumb travel");

  Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_DOWN,
                                  pointer_x, pointer_y, 1) == WY_OK,
        "scroll thumb pointer down");
  const float half_top = viewport_rect.value().y + travel * 0.5f + grab;
  Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_MOVE,
                                  pointer_x, half_top, 1) == WY_OK,
        "scroll thumb pointer move half");
  Check(std::fabs(scroll.offset() - scroll.maximum() * 0.5f) < 1.0f,
        "thumb midpoint maps to half offset");

  Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_MOVE,
                                  pointer_x, viewport_rect.value().y + 1.0f, 1) == WY_OK,
        "scroll thumb pointer move above");
  Check(std::fabs(scroll.offset()) < 0.01f, "thumb dragged above the track clamps to offset zero");

  Check(wy_context_inject_pointer(
            window->context().native_handle(), WY_EVENT_POINTER_MOVE, pointer_x,
            viewport_rect.value().y + viewport_rect.value().h + 80.0f, 1) == WY_OK,
        "scroll thumb pointer move below");
  Check(std::fabs(scroll.offset() - scroll.maximum()) < 0.01f,
        "thumb dragged below the track clamps to maximum");

  Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_UP, pointer_x,
                                  viewport_rect.value().y + viewport_rect.value().h + 80.0f,
                                  1) == WY_OK,
        "scroll thumb pointer up");
  const float released = scroll.offset();
  Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_MOVE,
                                  pointer_x, viewport_rect.value().y + 20.0f, 0) == WY_OK,
        "scroll pointer move after release");
  Check(std::fabs(scroll.offset() - released) < 0.01f, "pointer release ends thumb capture");

  scroll.scroll_to(scroll.maximum() * 0.5f);
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll track layout commit");
  const auto track_click = scroll.viewport().layout();
  CheckOk(track_click, "scroll track click layout");
  if (track_click.ok()) {
    const float track_x = track_click.value().x + track_click.value().w - 2.0f;
    const float before_page = scroll.offset();
    Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_DOWN,
                                    track_x, track_click.value().y + track_click.value().h - 12.0f,
                                    1) == WY_OK,
          "scroll track pointer down");
    Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_UP, track_x,
                                    track_click.value().y + track_click.value().h - 12.0f,
                                    1) == WY_OK,
          "scroll track pointer up");
    Check(scroll.offset() > before_page, "track click below thumb pages down");

    const float before_page_up = scroll.offset();
    Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_DOWN,
                                    track_x, track_click.value().y + 2.0f, 1) == WY_OK,
          "scroll track pointer down above");
    Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_UP, track_x,
                                    track_click.value().y + 2.0f, 1) == WY_OK,
          "scroll track pointer up above");
    Check(scroll.offset() < before_page_up, "track click above thumb pages up");
  }

  wenyi::ui::ScrollBar bar(root, true, 0.0, 0.0, 1.0, 12.0f);
  bar.absolute().left(480.0f).top(20.0f).width(12.0f).height(300.0f);
  CheckOk(window->commit(WY_COMMIT_FORCE), "native scrollbar layout commit");
  const auto bar_rect = bar.layout();
  CheckOk(bar_rect, "native scrollbar layout");
  if (bar_rect.ok()) {
    const float bar_x = bar_rect.value().x + bar_rect.value().w * 0.5f;
    Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_DOWN, bar_x,
                                    bar_rect.value().y + bar_rect.value().h * 0.75f, 1) == WY_OK,
          "native scrollbar pointer down");
    Check(std::fabs(bar.value() - 0.75) < 0.02,
          "native scrollbar drag maps top to min and bottom to max");
    Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_MOVE, bar_x,
                                    bar_rect.value().y + bar_rect.value().h - 1.0f, 1) == WY_OK,
          "native scrollbar pointer move bottom");
    Check(std::fabs(bar.value() - 1.0) < 0.01, "native scrollbar drag clamps at the bottom");
    Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_MOVE, bar_x,
                                    bar_rect.value().y + 1.0f, 1) == WY_OK,
          "native scrollbar pointer move top");
    Check(std::fabs(bar.value()) < 0.01, "native scrollbar drag clamps at the top");
    Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_UP, bar_x,
                                    bar_rect.value().y + 1.0f, 1) == WY_OK,
          "native scrollbar pointer up");
  }

  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll interaction final commit");
  Check(window->ui().ok(), "scroll interaction ui ok");
}

void TestScrollViewHoverAfterWheel() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 420;
  app_options.height = 320;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "scroll hover application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "scroll hover tests";
  window_options.native.width = 420;
  window_options.native.height = 320;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "scroll hover window");
  if (!window.ok()) {
    return;
  }

  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).gap(0.0f);
  wenyi::ui::ScrollView scroll(page, 220.0f);
  scroll.viewport().width(320.0f).height(220.0f);
  auto& content = scroll.content();
  content.gap(0.0f);
  std::vector<std::unique_ptr<wenyi::ui::Button>> rows;
  for (int index = 0; index < 12; ++index) {
    auto row = std::make_unique<wenyi::ui::Button>(content, "Wheel row " + std::to_string(index));
    row->height(40.0f);
    rows.push_back(std::move(row));
  }

  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll hover layout commit");
  scroll.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll hover synced commit");
  const auto viewport_rect = scroll.viewport().layout();
  const auto first_rect = rows[0]->layout();
  Check(viewport_rect.ok() && first_rect.ok(), "scroll hover row layouts");
  if (!viewport_rect.ok() || !first_rect.ok()) {
    return;
  }

  const float pointer_x = first_rect.value().x + first_rect.value().w * 0.5f;
  const float pointer_y = first_rect.value().y + first_rect.value().h * 0.5f;
  Check(wy_context_inject_pointer(window->context().native_handle(), WY_EVENT_POINTER_MOVE,
                                  pointer_x, pointer_y, 0) == WY_OK,
        "scroll hover pointer move");
  Check(rows[0]->component().get_bool(WY_PROP_HOVERED).value_or(false),
        "first row hovered before wheel");
  Check(!rows[1]->component().get_bool(WY_PROP_HOVERED).value_or(false),
        "second row not hovered before wheel");

  Check(wy_context_inject_wheel(window->context().native_handle(), pointer_x, pointer_y, 0.0f,
                                48.0f, 0) == WY_OK,
        "scroll hover wheel inject");
  Check(scroll.offset() > 40.0f, "scroll hover wheel changed offset");
  int hovered_rows = 0;
  int hovered_index = -1;
  for (size_t index = 0; index < rows.size(); ++index) {
    if (rows[index]->component().get_bool(WY_PROP_HOVERED).value_or(false)) {
      ++hovered_rows;
      hovered_index = static_cast<int>(index);
    }
  }
  Check(!rows[0]->component().get_bool(WY_PROP_HOVERED).value_or(false),
        "scrolled-away row loses hover");
  Check(hovered_rows == 1 && hovered_index > 0,
        "hover follows the visible row under the stationary pointer");
  const wy_node hit = wy_context_hit_test(window->context().native_handle(), pointer_x, pointer_y);
  Check(hit != 0, "transform-aware hit test finds scrolled content");
  Check(window->ui().ok(), "scroll hover ui ok");
}

void TestTypedComponentEvents() {
  wenyi::client::Config config;
  config.width = 480;
  config.height = 320;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "typed event context");
  if (!context.ok()) {
    return;
  }

  const wenyi::client::Scene scene = wenyi::client::Scene::context_root(*context);
  wenyi::client::Component root = wenyi::client::Component::view(*context, scene.handle());

  wenyi::client::Component missing;
  auto missing_subscription = missing.on_pointer([](const wenyi::client::PointerEvent&) {});
  Check(!missing_subscription.ok(), "typed subscription rejects invalid component");
  Check(missing_subscription.status().is(WY_ERR_INVALID_HANDLE),
        "typed subscription invalid-handle status");

  wenyi::client::Style button_style;
  button_style.absolute().left(20.0f).top(20.0f).width(100.0f).height(40.0f);
  wy_component_desc button_desc = wy_component_desc_zero();
  button_desc.type_id = WY_TYPE_BUTTON;
  button_desc.parent = root.handle();
  button_desc.style = &button_style.wy();
  auto button = wenyi::client::Component::create(*context, button_desc);
  CheckOk(button, "typed event button");
  if (!button.ok()) {
    return;
  }

  wenyi::client::Style input_style;
  input_style.absolute().left(20.0f).top(100.0f).width(200.0f).height(32.0f);
  wy_component_desc input_desc = wy_component_desc_zero();
  input_desc.type_id = WY_TYPE_INPUT;
  input_desc.parent = root.handle();
  input_desc.style = &input_style.wy();
  auto input = wenyi::client::Component::create(*context, input_desc);
  CheckOk(input, "typed event input");
  if (!input.ok()) {
    return;
  }

  int button_targets = 0;
  int root_captures = 0;
  int root_bubbles = 0;
  float pointer_x = 0.0f;
  auto button_pointer = button->on_pointer([&](const wenyi::client::PointerEvent& event) {
    if (event.event_id != WY_COMPONENT_EVENT_POINTER_DOWN) {
      return false;
    }
    ++button_targets;
    pointer_x = event.x;
    Check(event.target == button->handle(), "pointer target is the button");
    Check(event.phase == static_cast<uint32_t>(wenyi::client::EventPhase::kTarget),
          "button pointer target phase");
    Check(event.raw_input(), "pointer event is marked raw input");
    Check(event.button == 1, "pointer button payload");
    return false;
  });
  auto root_pointer = root.on_pointer([&](const wenyi::client::PointerEvent& event) {
    if (event.event_id != WY_COMPONENT_EVENT_POINTER_DOWN) {
      return false;
    }
    if (event.phase == static_cast<uint32_t>(wenyi::client::EventPhase::kCapture)) {
      ++root_captures;
    } else if (event.phase == static_cast<uint32_t>(wenyi::client::EventPhase::kBubble)) {
      ++root_bubbles;
    }
    return false;
  });
  CheckOk(button_pointer, "typed pointer subscription");
  CheckOk(root_pointer, "typed root pointer subscription");

  Check(wy_context_commit(context->native_handle(), WY_COMMIT_FORCE) != 0,
        "typed event layout commit");
  Check(wy_context_inject_pointer(context->native_handle(), WY_EVENT_POINTER_DOWN, 30.0f, 30.0f,
                                  1) == WY_OK,
        "inject typed pointer down");
  Check(wy_context_inject_pointer(context->native_handle(), WY_EVENT_POINTER_UP, 30.0f, 30.0f, 1) ==
            WY_OK,
        "inject typed pointer up");
  Check(button_targets == 1, "button receives one target pointer event");
  Check(root_captures >= 1 && root_bubbles >= 1, "root receives capture and bubble phases");
  Check(pointer_x > 25.0f && pointer_x < 35.0f, "pointer payload position");

  int wheel_events = 0;
  float wheel_delta = 0.0f;
  auto root_wheel = root.on_wheel([&](const wenyi::client::WheelEvent& event) {
    if (event.capture_phase()) {
      return false;
    }
    ++wheel_events;
    wheel_delta = event.delta_y;
    Check(event.target != 0, "wheel target payload");
    return false;
  });
  CheckOk(root_wheel, "typed wheel subscription");
  Check(wy_context_inject_wheel(context->native_handle(), 30.0f, 30.0f, 0.0f, 12.0f, 0) == WY_OK,
        "inject typed wheel");
  Check(wheel_events >= 1 && std::fabs(wheel_delta - 12.0f) < 1e-3f, "typed wheel delta payload");

  int key_events = 0;
  int32_t key_value = 0;
  uint64_t key_modifiers = 0;
  auto root_key = root.on_key([&](const wenyi::client::KeyInputEvent& event) {
    if (event.event_id != WY_COMPONENT_EVENT_KEY_DOWN || event.capture_phase()) {
      return false;
    }
    ++key_events;
    key_value = event.key;
    key_modifiers = event.modifiers;
    Check(event.ctrl(), "typed key modifiers");
    Check(!event.repeat, "typed key repeat flag");
    return true;
  });
  CheckOk(root_key, "typed key subscription");
  CheckOk(button->set_focus(true), "focus button for key event");
  Check(wy_context_inject_key(context->native_handle(), WY_EVENT_KEY_DOWN, WY_KEY_ENTER,
                              WY_MOD_CTRL) == WY_OK,
        "inject typed key");
  Check(key_events == 1, "root receives one key action");
  Check(key_value == WY_KEY_ENTER, "typed key payload");
  Check((key_modifiers & WY_MOD_CTRL) != 0, "typed key modifier payload");

  int focus_events = 0;
  bool focused_value = false;
  auto focus_subscription = input->on_focus([&](const wenyi::client::FocusEvent& event) {
    ++focus_events;
    focused_value = event.focused;
    Check(event.event_id == WY_EVENT_FOCUS_CHANGED, "typed focus event id");
    return false;
  });
  CheckOk(focus_subscription, "typed focus subscription");
  CheckOk(input->set_focus(true), "focus input");
  Check(focus_events >= 1 && focused_value, "typed focus-in payload");
  button->set_focus(true);
  Check(focus_events >= 2 && !focused_value, "typed focus-out payload");

  int text_inputs = 0;
  std::string text_value;
  auto text_subscription = input->on_text([&](const wenyi::client::TextEvent& event) {
    if (!event.raw_input()) {
      return false;
    }
    ++text_inputs;
    text_value = event.text_string();
    Check(event.is(WY_COMPONENT_EVENT_TEXT_INPUT), "typed text event id");
    Check(event.raw_input(), "text event is marked raw input");
    return false;
  });
  CheckOk(text_subscription, "typed text subscription");
  CheckOk(input->set_focus(true), "refocus input for text dispatch");

  int ime_events = 0;
  int32_t composition_end = -1;
  int32_t candidate_count = 0;
  std::string candidate_text;
  auto ime_subscription = input->on_ime([&](const wenyi::client::ImeEvent& event) {
    if (!event.raw_input()) {
      return false;
    }
    ++ime_events;
    if (event.event_id == WY_COMPONENT_EVENT_TEXT_EDITING) {
      composition_end = event.composition_end;
    }
    if (event.event_id == WY_COMPONENT_EVENT_TEXT_CANDIDATES) {
      candidate_count = event.candidate_count;
      candidate_text = std::string(event.candidate(0));
    }
    return false;
  });
  CheckOk(ime_subscription, "typed IME subscription");
  Check(wy_context_inject_text(context->native_handle(), "abc", 3) == WY_OK, "inject typed text");
  Check(text_inputs == 1 && text_value == "abc", "typed text payload");
  Check(wy_context_inject_text_editing(context->native_handle(), "ni", 2, 0, 2, 0, 2) == WY_OK,
        "inject typed IME editing");
  Check(composition_end == 2, "typed IME composition payload");
  const char* candidates[] = {"ni", "你"};
  Check(wy_context_inject_text_candidates(context->native_handle(), candidates, 2, 1) == WY_OK,
        "inject typed IME candidates");
  Check(candidate_count == 2 && candidate_text == "ni", "typed IME candidate payload");
  Check(ime_events >= 2, "typed IME events delivered");

  int drag_events = 0;
  std::string dropped_path;
  auto drag_subscription = root.on_drag([&](const wenyi::client::DragEvent& event) {
    if (event.event_id != WY_COMPONENT_EVENT_FILE_DROP || event.capture_phase()) {
      return false;
    }
    ++drag_events;
    Check(event.path_count() == 1, "typed drag path count");
    dropped_path = std::string(event.path(0));
    return false;
  });
  CheckOk(drag_subscription, "typed drag subscription");
  const char* paths[] = {"C:/tmp/wenyi-client.txt"};
  Check(wy_context_inject_file_drop(context->native_handle(), paths, 1, nullptr, 0, 30.0f, 30.0f) ==
            WY_OK,
        "inject typed file drop");
  Check(drag_events == 1 && dropped_path == "C:/tmp/wenyi-client.txt", "typed drag path payload");

  int a11y_actions = 0;
  auto a11y_subscription = button->on_a11y_action([&](const wenyi::client::A11yEvent& event) {
    ++a11y_actions;
    Check(event.action == WY_A11Y_ACTION_ACTIVATE, "typed a11y action payload");
    return false;
  });
  CheckOk(a11y_subscription, "typed a11y subscription");
  Check(wy_context_a11y_action(context->native_handle(), button->handle(), WY_A11Y_ACTION_ACTIVATE,
                               0.0f) == WY_OK,
        "inject typed a11y action");
  Check(a11y_actions == 1, "typed a11y action delivered");

  auto gesture_subscription = root.on_gesture([](const wenyi::client::GestureEvent&) {});
  CheckOk(gesture_subscription, "typed gesture subscription");
  auto animation_subscription =
      root.on_animation_completed([](const wenyi::client::AnimationCompletedEvent&) {});
  CheckOk(animation_subscription, "typed animation-completed subscription");
  if (gesture_subscription.ok()) {
    gesture_subscription->reset();
  }
  if (animation_subscription.ok()) {
    animation_subscription->reset();
  }

  wenyi::client::Style temporary_style;
  temporary_style.width(20.0f).height(20.0f);
  wy_component_desc temporary_desc = wy_component_desc_zero();
  temporary_desc.type_id = WY_TYPE_COMPONENT;
  temporary_desc.parent = root.handle();
  temporary_desc.style = &temporary_style.wy();
  auto temporary = wenyi::client::Component::create(*context, temporary_desc);
  CheckOk(temporary, "temporary component");
  if (temporary.ok()) {
    auto temporary_subscription = temporary->on_focus([](const wenyi::client::FocusEvent&) {});
    CheckOk(temporary_subscription, "temporary typed subscription");
    temporary->destroy();
    if (temporary_subscription.ok()) {
      Check(!temporary_subscription->active(), "subscription detects destroyed component");
      temporary_subscription->reset();
    }
  }
}

void TestDefaultStyleContract() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 640;
  app_options.height = 640;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "style application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "style contract";
  window_options.native.width = 640;
  window_options.native.height = 640;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "style window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).gap(6.0f);

  auto grayscale_raw = [](const wy_color& color, const char* label) {
    Check(color.r == color.g && color.g == color.b, label);
  };
  auto state_style = [&](wenyi::ui::Element& element, uint32_t state, wy_style* out) {
    return wy_component_get_state_style(window->context().native_handle(), element.handle(), state,
                                        out) == WY_OK;
  };

  wenyi::ui::Button default_button(page, "Default");
  Check(default_button.variant() == wenyi::ui::ButtonVariant::kOutline,
        "default button is neutral/outline");
  const auto default_style = default_button.component().get_style();
  CheckOk(default_style, "default button style");
  if (default_style.ok()) {
    const wy_style& style = default_style.value().wy();
    Check(style.background.r == 0xEF && style.background.g == 0xEF && style.background.b == 0xEF,
          "default button face is #efefef");
    Check(style.border_color.r == 0x76 && style.border_color.g == 0x76 &&
              style.border_color.b == 0x76,
          "default button border is #767676");
    Check(style.border_width[0] == 1.0f && style.border_width[1] == 1.0f &&
              style.border_width[2] == 1.0f && style.border_width[3] == 1.0f,
          "default button border is 1px");
    grayscale_raw(style.background, "default button face is grayscale");
    grayscale_raw(style.border_color, "default button border is grayscale");
  }
  const auto default_label = default_button.component().get_text_style();
  CheckOk(default_label, "default button label style");
  if (default_label.ok()) {
    const wy_text_style& label_style = default_label.value().wy();
    Check(label_style.align == 1, "default button label is horizontally centered");
    Check(std::fabs(label_style.line_height -
                    (wenyi::ui::detail::text_size(wenyi::ui::ControlSize::kMedium) +
                     wenyi::ui::detail::kButtonLabelHeightPad)) < 1e-4f,
          "default button label line box is vertically centered");
  }
  wy_style hover = {};
  wy_style_init(&hover, sizeof(hover));
  Check(state_style(default_button, WY_STYLE_STATE_HOVER, &hover), "button hover style present");
  Check(hover.background.r < 0xEF, "button hover is darker than the face");
  grayscale_raw(hover.background, "button hover is grayscale");
  wy_style pressed = {};
  wy_style_init(&pressed, sizeof(pressed));
  Check(state_style(default_button, WY_STYLE_STATE_PRESSED, &pressed), "button pressed style");
  Check(pressed.background.r < hover.background.r, "button pressed is darker than hover");
  grayscale_raw(pressed.background, "button pressed is grayscale");
  wy_style focus = {};
  wy_style_init(&focus, sizeof(focus));
  Check(state_style(default_button, WY_STYLE_STATE_FOCUS, &focus), "button focus style");
  Check(focus.border_width[0] == 1.0f, "button focus ring is 1px");
  grayscale_raw(focus.border_color, "button focus ring is grayscale");

  wenyi::ui::Button solid_button(page, "Solid", wenyi::ui::ButtonVariant::kSolid);
  const auto solid_style = solid_button.component().get_style();
  CheckOk(solid_style, "solid button style");
  if (solid_style.ok()) {
    Check(solid_style.value().wy().background.r == 0x20, "explicit solid variant stays dark");
  }

  wenyi::ui::Input input(page, "Placeholder");
  const auto input_style = input.component().get_style();
  CheckOk(input_style, "input style");
  if (input_style.ok()) {
    const wy_style& style = input_style.value().wy();
    Check(style.background.r == 0xFF && style.background.g == 0xFF && style.background.b == 0xFF,
          "input surface is white");
    Check(style.border_color.r == 0x76 && style.border_width[0] == 1.0f,
          "input border is 1px #767676");
  }
  const auto input_text = input.component().get_text_style();
  CheckOk(input_text, "input text style");
  if (input_text.ok()) {
    Check(input_text.value().wy().color.r == 0 && input_text.value().wy().color.g == 0 &&
              input_text.value().wy().color.b == 0,
          "input text is black");
  }
  wy_style input_focus = {};
  wy_style_init(&input_focus, sizeof(input_focus));
  Check(state_style(input, WY_STYLE_STATE_FOCUS, &input_focus), "input focus style");
  Check(input_focus.border_width[0] == 1.0f, "input focus ring is 1px");
  grayscale_raw(input_focus.border_color, "input focus ring is grayscale");

  wenyi::ui::TextArea area(page, "Notes");
  wy_style area_focus = {};
  wy_style_init(&area_focus, sizeof(area_focus));
  Check(state_style(area, WY_STYLE_STATE_FOCUS, &area_focus), "text area focus style");
  Check(area_focus.border_width[0] == 1.0f, "text area focus ring is 1px");
  wy_style area_disabled = {};
  wy_style_init(&area_disabled, sizeof(area_disabled));
  Check(state_style(area, WY_STYLE_STATE_DISABLED, &area_disabled), "text area disabled style");

  wenyi::ui::Checkbox checkbox(page, "Checkbox", true);
  const auto checkbox_style = checkbox.component().get_style();
  CheckOk(checkbox_style, "checkbox row style");
  if (checkbox_style.ok()) {
    Check(checkbox_style.value().wy().background.a == 0, "checkbox row stays transparent");
  }

  wenyi::ui::Badge badge(page, "9");
  const auto badge_style = badge.component().get_style();
  CheckOk(badge_style, "badge style");
  if (badge_style.ok()) {
    const wy_style& style = badge_style.value().wy();
    Check(style.background.r == 0xEF && style.background.g == 0xEF && style.background.b == 0xEF,
          "badge is neutral gray");
    grayscale_raw(style.background, "badge background is grayscale");
    grayscale_raw(style.border_color, "badge border is grayscale");
  }

  wenyi::ui::ProgressBar progress(page, 0.5);
  const auto progress_style = progress.component().get_style();
  CheckOk(progress_style, "progress style");
  if (progress_style.ok()) {
    grayscale_raw(progress_style.value().wy().background, "progress track is grayscale");
    grayscale_raw(progress_style.value().wy().border_color, "progress border is grayscale");
  }

  wenyi::ui::ScrollBar bar(page, true, 0.5, 0.0, 1.0);
  const auto bar_style = bar.component().get_style();
  CheckOk(bar_style, "scrollbar style");
  if (bar_style.ok()) {
    grayscale_raw(bar_style.value().wy().background, "scrollbar track is grayscale");
  }

  wenyi::ui::Divider divider(page);
  const auto divider_style = divider.component().get_style();
  CheckOk(divider_style, "divider style");
  if (divider_style.ok()) {
    grayscale_raw(divider_style.value().wy().background, "divider is grayscale");
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "style contract commit");
  Check(window->ui().ok(), "style contract ui ok");
}

void TestCoreBlockerClientWrappers() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 640;
  app_options.height = 480;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "blocker application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 640;
  window_options.native.height = 480;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "blocker window");
  if (!window.ok()) {
    return;
  }
  Check(app->runtime().valid(), "application runtime is live");
  Check(window->runtime() == &app->runtime(), "window shares application runtime");
  Check(window->ui().runtime() == &app->runtime(), "ui context exposes runtime");
  auto root = window->root();
  auto page = wenyi::ui::Column(root);

  wenyi::ui::ProgressBar progress(page, 0.25);
  Check(!progress.indeterminate(), "progress starts determinate");
  progress.indeterminate(true);
  Check(progress.indeterminate(), "progress indeterminate setter/getter");
  progress.tick(0.25);
  progress.progress(0.6);
  Check(progress.progress() > 0.5, "progress value remains readable while indeterminate");
  progress.indeterminate(false);
  Check(!progress.indeterminate(), "progress indeterminate clears");
  CheckOk(window->commit(WY_COMMIT_FORCE), "progress indeterminate commit");

  wenyi::ui::Notification notification(page, "Saved");
  int dismissed = 0;
  CheckOk(notification.on_dismissed(
              [&dismissed](const wenyi::client::ComponentEvent&) { ++dismissed; }),
          "notification dismissed subscription");
  notification.show();
  Check(notification.open(), "notification opens");
  notification.dismiss();
  Check(!notification.open(), "notification dismiss action closes");
  Check(dismissed >= 1, "notification dismiss event delivered");

  wenyi::ui::ScrollArea area(page, 80.0f);
  Check(area.vertical(), "scroll area defaults to vertical");
  area.vertical(false);
  Check(!area.vertical(), "scroll area switches to horizontal orientation");
  area.vertical(true);
  Check(area.vertical(), "scroll area restores vertical orientation");
  area.max_offset(120.0).scroll_to(30.0);
  Check(area.offset() > 20.0, "scroll area vertical offset works");
  CheckOk(window->commit(WY_COMMIT_FORCE), "blocker final commit");
}

void TestStoreRuntimeWrappers() {
  wenyi::client::Config config;
  config.width = 480;
  config.height = 320;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "store runtime context");
  if (!context.ok()) {
    return;
  }
  auto app = wenyi::client::App::create(*context);
  CheckOk(app, "app runtime create");
  if (!app.ok()) {
    return;
  }
  Check(app->valid(), "app runtime valid");
  Check(app->context_handle() == context->native_handle(), "app runtime borrows context");
  Check(wenyi::client::App::supports(wenyi::client::AppFeature::kStore), "app supports store");
  Check(!wenyi::client::App::supports(static_cast<uint64_t>(1) << 63), "unknown feature bit");
  auto info = app->info();
  CheckOk(info, "app info");
  if (info.ok()) {
    Check(info->abi_minor == WY_VERSION_MINOR, "app info abi minor");
    Check(info->supports(wenyi::client::AppFeature::kBindings), "app info binding feature");
  }

  auto store = app->store();
  Check(store.valid(), "store view valid");
  wenyi::client::SliceDesc desc;
  desc.id = 7001;
  desc.name = "test.store";
  desc.fields = {
      {1, WY_VALUE_I64, 0, "count"},
      {2, WY_VALUE_STR, 0, "name"},
      {3, WY_VALUE_I64, WY_STORE_FIELD_READ_ONLY, "readonly"},
  };
  auto slice_result = store.create_slice(desc);
  CheckOk(slice_result, "store create slice");
  if (!slice_result.ok()) {
    return;
  }
  auto slice = std::move(slice_result).value();
  const auto slice_id = slice.id();
  Check(slice_id == 7001, "slice stable id");
  Check(slice.valid(), "slice handle valid");
  CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(3)), "store set i64");
  CheckOk(store.set(slice_id, 2, wenyi::client::Value::from_string("alpha")), "store set string");
  auto stored_i = store.get(slice_id, 1);
  CheckOk(stored_i, "store get i64");
  if (stored_i.ok()) {
    Check(stored_i->as_i64().ok() && stored_i->as_i64().value() == 3, "store i64 value");
  }
  auto stored_text = store.get(slice_id, 2);
  CheckOk(stored_text, "store get string");
  if (stored_text.ok()) {
    const auto text = stored_text->as_string();
    Check(text.ok() && text.value() == "alpha", "store string value");
  }
  Check(store.set(slice_id, 1, wenyi::client::Value::from_string("wrong"))
            .status()
            .is(WY_ERR_INVALID_ARGUMENT),
        "store schema rejects wrong kind");
  Check(store.set(slice_id, 3, wenyi::client::Value::from_i64(1)).status().is(WY_ERR_READ_ONLY),
        "store read-only field rejects write");
  Check(store.get(slice_id, 99).status().is(WY_ERR_NOT_FOUND), "store unknown field error");
  auto contains = store.contains(slice_id, 1);
  CheckOk(contains, "store contains");
  if (contains.ok()) {
    Check(contains.value(), "store contains existing field");
  }
  CheckOk(store.remove(slice_id, 2), "store remove");
  auto removed_contains = store.contains(slice_id, 2);
  Check(removed_contains.ok() && !removed_contains.value(), "store remove clears field");

  // Transactions commit and rollback.
  {
    auto tx = store.begin_transaction();
    CheckOk(tx, "transaction begin");
    if (tx.ok()) {
      auto transaction = std::move(tx).value();
      Check(transaction.active(), "transaction active");
      CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(7)), "tx set");
      CheckOk(transaction.commit(), "tx commit");
      Check(!transaction.active(), "tx inactive after commit");
    }
    auto after_commit = store.get(slice_id, 1);
    Check(after_commit.ok() && after_commit->as_i64().value() == 7, "tx commit applied");
    auto rollback_tx = store.begin_transaction();
    CheckOk(rollback_tx, "rollback tx begin");
    if (rollback_tx.ok()) {
      auto transaction = std::move(rollback_tx).value();
      CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(9)), "rollback tx set");
      CheckOk(transaction.rollback(), "tx rollback");
    }
    auto after_rollback = store.get(slice_id, 1);
    Check(after_rollback.ok() && after_rollback->as_i64().value() == 7,
          "tx rollback restored value");
    {
      auto auto_tx = store.begin_transaction();
      CheckOk(auto_tx, "auto rollback tx begin");
      if (auto_tx.ok()) {
        auto transaction = std::move(auto_tx).value();
        CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(11)), "auto rollback set");
      }
    }
    auto after_auto = store.get(slice_id, 1);
    Check(after_auto.ok() && after_auto->as_i64().value() == 7,
          "transaction destructor rolls back");
  }

  // Store subscriptions, callback exceptions and reentrant mutation.
  int changes = 0;
  int64_t last_old = 0;
  int64_t last_new = 0;
  auto change_subscription = store.subscribe(
      slice_id, 1,
      [&changes, &last_old, &last_new](uint64_t key, const wenyi::client::Value* old_value,
                                       const wenyi::client::Value* new_value) {
        Check(key == 1, "store subscription key");
        ++changes;
        if (old_value != nullptr) {
          last_old = old_value->as_i64().value_or(0);
        }
        if (new_value != nullptr) {
          last_new = new_value->as_i64().value_or(0);
        }
      });
  CheckOk(change_subscription, "store subscribe");
  if (change_subscription.ok()) {
    auto subscription = std::move(change_subscription).value();
    Check(subscription.active(), "store subscription active");
    CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(12)), "sub set");
    Check(changes == 1 && last_old == 7 && last_new == 12, "store subscription old/new");
    subscription.reset();
    Check(!subscription.active(), "store subscription reset");
    CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(13)), "sub set after reset");
    Check(changes == 1, "reset subscription stops notifications");
  }

  auto throwing_subscription = store.subscribe(
      slice_id, 1, [](uint64_t, const wenyi::client::Value*, const wenyi::client::Value*) {
        throw std::runtime_error("callback failure");
      });
  CheckOk(throwing_subscription, "throwing store subscription");
  CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(14)),
          "exception in store callback is caught");
  if (throwing_subscription.ok()) {
    throwing_subscription->reset();
  }

  wenyi::client::Status reentrant_status;
  auto reentrant_subscription = store.subscribe(
      slice_id, 1,
      [&store, slice_id, &reentrant_status](uint64_t, const wenyi::client::Value*,
                                            const wenyi::client::Value*) {
        reentrant_status = store.set(slice_id, 1, wenyi::client::Value::from_i64(99)).status();
      });
  CheckOk(reentrant_subscription, "reentrant subscription");
  CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(15)), "reentrant set");
  Check(reentrant_status.is(WY_ERR_REENTRANT), "reentrant store mutation rejected");
  if (reentrant_subscription.ok()) {
    reentrant_subscription->reset();
  }

  // Selectors, selector subscriptions and bindings.
  auto selector = store.create_selector(
      7501, "double-count", {{slice_id, 1}, {slice_id, 3}},
      [store, slice_id]() -> wenyi::client::Result<wenyi::client::Value> {
        auto first = store.get(slice_id, 1);
        if (!first.ok()) {
          return wenyi::client::Result<wenyi::client::Value>(first.status(), first.error());
        }
        const int64_t base = first->as_i64().value_or(0);
        return wenyi::client::Result<wenyi::client::Value>(
            wenyi::client::Value::from_i64(base * 2));
      });
  // The dependency on read-only field 3 has no value; recompute still reads only
  // field 1 so the selector remains valid.
  CheckOk(selector, "selector create");
  if (selector.ok()) {
    auto selected = std::move(selector).value();
    auto initial = selected.get();
    CheckOk(initial, "selector get");
    if (initial.ok()) {
      Check(initial->as_i64().value_or(0) == 30, "selector evaluated");
    }
    int selector_changes = 0;
    int64_t latest_selector = 0;
    auto selector_sub = selected.subscribe(
        [&selector_changes, &latest_selector](const wenyi::client::Value& value) {
          ++selector_changes;
          latest_selector = value.as_i64().value_or(0);
        });
    CheckOk(selector_sub, "selector subscribe");
    CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(16)), "selector dependency set");
    Check(selector_changes == 1 && latest_selector == 32, "selector subscription updated");
    if (selector_sub.ok()) {
      selector_sub->reset();
    }
    CheckOk(store.set(slice_id, 1, wenyi::client::Value::from_i64(17)), "selector after reset");
    Check(selector_changes == 1, "selector reset stops subscription");
    CheckOk(selected.destroy(), "selector destroy");
    Check(selected.get().status().is(WY_ERR_INVALID_HANDLE), "destroyed selector invalid");
  }

  // Slice -> component property binding.
  wy_component_desc component_desc = wy_component_desc_zero();
  component_desc.type_id = WY_TYPE_TEXT;
  component_desc.parent = wy_context_root(context->native_handle());
  auto text_component = wenyi::client::Component::create(*context, component_desc, false);
  CheckOk(text_component, "binding target component");
  if (!text_component.ok()) {
    return;
  }
  CheckOk(store.set(slice_id, 2, wenyi::client::Value::from_string("initial")),
          "binding source initial");
  auto binding = store.bind_slice(slice_id, 2, *context, text_component.value(), WY_PROP_TEXT);
  CheckOk(binding, "slice bind");
  if (binding.ok()) {
    auto bound = std::move(binding).value();
    auto label = text_component->get_str(WY_PROP_TEXT);
    Check(label.ok() && label.value() == "initial", "binding applies initial value");
    CheckOk(store.set(slice_id, 2, wenyi::client::Value::from_string("next")),
            "binding source update");
    label = text_component->get_str(WY_PROP_TEXT);
    Check(label.ok() && label.value() == "next", "binding applies store update");
    bound.reset();
    CheckOk(store.set(slice_id, 2, wenyi::client::Value::from_string("after")),
            "binding source after reset");
    label = text_component->get_str(WY_PROP_TEXT);
    Check(label.ok() && label.value() == "next", "reset binding stops updates");
  }

  // Selector -> component property binding.
  auto string_selector = store.create_selector(
      7502, "label-selector", {{slice_id, 2}},
      [store, slice_id]() -> wenyi::client::Result<wenyi::client::Value> {
        auto name = store.get(slice_id, 2);
        if (!name.ok()) {
          return wenyi::client::Result<wenyi::client::Value>(name.status(), name.error());
        }
        return wenyi::client::Result<wenyi::client::Value>(
            wenyi::client::Value::from_string("sel:" + name->as_string().value_or("")));
      });
  CheckOk(string_selector, "string selector create");
  if (string_selector.ok()) {
    auto selector_handle = std::move(string_selector).value();
    auto selector_binding =
        store.bind_selector(selector_handle.id(), *context, text_component.value(), WY_PROP_TEXT);
    CheckOk(selector_binding, "selector bind");
    if (selector_binding.ok()) {
      auto bound = std::move(selector_binding).value();
      auto label = text_component->get_str(WY_PROP_TEXT);
      Check(label.ok() && label.value() == "sel:after", "selector binding initial");
      CheckOk(store.set(slice_id, 2, wenyi::client::Value::from_string("x")),
              "selector binding source update");
      label = text_component->get_str(WY_PROP_TEXT);
      Check(label.ok() && label.value() == "sel:x", "selector binding update");
      bound.reset();
      CheckOk(selector_handle.destroy(), "selector binding selector destroy");
    }
  }

  // Owner-thread enforcement and errors.
  wenyi::client::Status worker_status;
  std::thread worker([&store, slice_id, &worker_status]() {
    worker_status = store.set(slice_id, 1, wenyi::client::Value::from_i64(2)).status();
  });
  worker.join();
  Check(worker_status.is(WY_ERR_WRONG_THREAD), "store mutation off owner thread rejected");
  CheckOk(app->clear_error(), "app clear error");
  Check(app->error().ok(), "app error cleared");
  Check(store.get(123456, 1).status().is(WY_ERR_INVALID_HANDLE), "stale slice rejected");
  CheckOk(slice.destroy(), "slice destroy");
  auto destroyed_get = store.get(slice_id, 1);
  Check(!destroyed_get.ok(), "destroyed slice get fails");
  if (!destroyed_get.ok() && app->error().status.is(WY_ERR_INVALID_HANDLE)) {
    Check(!app->error().operation.empty(), "app error captures runtime operation");
  }
}

void TestTasksWindowsAndMessages() {
  wenyi::client::Config config;
  config.width = 480;
  config.height = 320;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "tasks context");
  if (!context.ok()) {
    return;
  }
  auto app = wenyi::client::App::create(*context);
  CheckOk(app, "tasks app");
  if (!app.ok()) {
    return;
  }
  auto tasks = app->tasks();
  int ran = 0;
  auto posted = tasks.post([&ran] { ++ran; });
  CheckOk(posted, "task post");
  auto pumped = tasks.pump(8);
  CheckOk(pumped, "task pump");
  if (pumped.ok()) {
    Check(pumped.value() == 1 && ran == 1, "task ran once");
  }
  if (posted.ok()) {
    auto cancel_again = tasks.cancel(posted.value());
    Check(cancel_again.status().is(WY_ERR_INVALID_HANDLE), "ran task cancel invalid handle");
  }
  auto canceled_task = tasks.post([&ran] { ++ran; });
  CheckOk(canceled_task, "cancel task post");
  if (canceled_task.ok()) {
    CheckOk(tasks.cancel(canceled_task.value()), "task cancel");
  }
  auto pumped_after_cancel = tasks.pump(8);
  CheckOk(pumped_after_cancel, "pump after cancel");
  if (pumped_after_cancel.ok()) {
    Check(pumped_after_cancel.value() == 0 && ran == 1, "canceled task does not run");
  }
  Check(tasks.post(nullptr).status().is(WY_ERR_INVALID_ARGUMENT), "empty task rejected");

  // Deterministic clock and delayed task.
  uint64_t fake_now = 1000;
  CheckOk(tasks.set_clock([&fake_now]() { return fake_now; }), "inject deterministic clock");
  Check(tasks.now_ns() == 1000, "injected clock read");
  int delayed_ran = 0;
  auto delayed = tasks.post_after(0, 100, [&delayed_ran] { ++delayed_ran; });
  CheckOk(delayed, "delayed task post");
  auto early = tasks.pump(8);
  CheckOk(early, "early pump");
  if (early.ok()) {
    Check(early.value() == 0 && delayed_ran == 0, "future timer skipped");
  }
  fake_now = 1100;
  auto due = tasks.pump(8);
  CheckOk(due, "due pump");
  if (due.ok()) {
    Check(due.value() == 1 && delayed_ran == 1, "timer runs at deadline");
  }
  CheckOk(tasks.clear_clock(), "restore default clock");
  Check(tasks.now_ns() > 1000, "monotonic default clock");

  // Window registry, parent/modal relations and window-scoped slices.
  auto windows = app->windows();
  wenyi::client::AppWindowDesc parent_desc;
  parent_desc.id = 801;
  parent_desc.name = "parent";
  auto parent = windows.register_window(parent_desc);
  CheckOk(parent, "register parent window");
  if (!parent.ok()) {
    return;
  }
  wenyi::client::AppWindowDesc child_desc;
  child_desc.id = 802;
  child_desc.parent = parent->id();
  child_desc.modal = true;
  child_desc.name = "child";
  auto child = windows.register_window(child_desc);
  CheckOk(child, "register child window");
  if (!child.ok()) {
    return;
  }
  auto count = windows.count();
  Check(count.ok() && count.value() == 2, "window count");
  auto at_zero = windows.at(0);
  Check(at_zero.ok() && at_zero->id() == 801, "window at index");
  auto found_parent = windows.find(801);
  Check(found_parent.ok(), "window find");
  auto parent_info = parent->info();
  CheckOk(parent_info, "parent window info");
  if (parent_info.ok()) {
    Check(parent_info->window == 801 && parent_info->parent == 0, "parent metadata");
  }
  auto child_info = child->info();
  CheckOk(child_info, "child window info");
  if (child_info.ok()) {
    Check(child_info->parent == 801 && child_info->modal, "child parent/modal metadata");
  }
  Check(parent->unregister().status().is(WY_ERR_BUSY), "parent close busy with child");
  CheckOk(child->request_focus(), "window request focus");
  CheckOk(child->request_close(), "window request close");
  auto closing = child->info();
  CheckOk(closing, "closing window info");
  if (closing.ok()) {
    Check(closing->state == wenyi::client::AppWindowState::kCloseRequested &&
              closing->close_requests == 1,
          "close metadata updated");
  }
  CheckOk(child->cancel_close(), "window cancel close");
  auto reopened = child->info();
  Check(reopened.ok() && reopened->state == wenyi::client::AppWindowState::kOpen,
        "cancel close restores open state");
  Check(child->sync_native().status().is(WY_ERR_INVALID_STATE),
        "sync native without association rejected");
  wenyi::client::SliceDesc window_slice_desc;
  window_slice_desc.id = 8801;
  window_slice_desc.scope = wenyi::client::StoreScope::kWindow;
  window_slice_desc.owner = parent->id();
  window_slice_desc.name = "window.scope";
  window_slice_desc.fields = {{1, WY_VALUE_I64, 0, "value"}};
  auto window_slice = app->store().create_slice(window_slice_desc);
  CheckOk(window_slice, "window scoped slice create");
  if (window_slice.ok()) {
    auto slice = std::move(window_slice).value();
    CheckOk(app->store().set(slice.id(), 1, wenyi::client::Value::from_i64(5)),
            "window scoped set");
    CheckOk(child->set_parent(0, false), "detach child parent relation");
    CheckOk(child->unregister(), "unregister child");
    CheckOk(parent->unregister(), "unregister parent");
    Check(app->store().get(slice.id(), 1).status().is(WY_ERR_INVALID_HANDLE),
          "window unregister destroys window-scoped slice");
  }

  // Task for window and cancellation on unregister.
  wenyi::client::AppWindowDesc task_window_desc;
  task_window_desc.id = 810;
  auto task_window = windows.register_window(task_window_desc);
  CheckOk(task_window, "task window register");
  if (task_window.ok()) {
    int window_task_ran = 0;
    auto window_task =
        tasks.post_for_window(task_window->id(), [&window_task_ran] { ++window_task_ran; });
    CheckOk(window_task, "window task post");
    CheckOk(task_window->unregister(), "task window unregister");
    auto after_unregister = tasks.pump(8);
    CheckOk(after_unregister, "pump after window unregister");
    if (after_unregister.ok()) {
      Check(window_task_ran == 0, "window task canceled by unregister");
    }
  }

  // Message bus, subscriptions, broadcast, requests and reply.
  wenyi::client::AppWindowDesc target_desc;
  target_desc.id = 820;
  auto target_window = windows.register_window(target_desc);
  CheckOk(target_window, "message target register");
  wenyi::client::AppWindowDesc sender_desc;
  sender_desc.id = 821;
  auto sender_window = windows.register_window(sender_desc);
  CheckOk(sender_window, "message sender register");
  if (!target_window.ok() || !sender_window.ok()) {
    return;
  }
  auto bus = app->messages();
  int messages = 0;
  int64_t last_payload = 0;
  auto subscription = bus.subscribe(
      820, 500,
      [&messages, &last_payload](
          wenyi::client::AppWindowId sender, wenyi::client::AppWindowId target,
          wenyi::client::MessageId message, const wenyi::client::Value* payload) {
        Check(sender == 821 && target == 820 && message == 500, "message routing metadata");
        ++messages;
        if (payload != nullptr) {
          last_payload = payload->as_i64().value_or(0);
        }
      });
  CheckOk(subscription, "message subscribe");
  auto payload = wenyi::client::Value::from_i64(42);
  CheckOk(bus.send(821, 820, 500, &payload), "message send queues");
  Check(messages == 0, "message send is not synchronous");
  auto delivered = bus.pump(8);
  CheckOk(delivered, "message pump");
  if (delivered.ok()) {
    Check(delivered.value() == 1 && messages == 1 && last_payload == 42,
          "message delivered once with payload");
  }
  if (subscription.ok()) {
    subscription->reset();
  }
  CheckOk(bus.send(821, 820, 500, nullptr), "message send after unsubscribe");
  auto after_unsub = bus.pump(8);
  Check(after_unsub.ok() && after_unsub.value() == 1 && messages == 1,
        "unsubscribed message ignored");
  if (after_unsub.ok()) {
    Check(after_unsub.value() == 1, "queued message consumed without callback");
  }

  int broadcasts = 0;
  int64_t broadcast_payload = 0;
  auto broadcast_sub =
      bus.subscribe(0, WY_APP_MESSAGE_ANY,
                    [&broadcasts, &broadcast_payload](
                        wenyi::client::AppWindowId sender, wenyi::client::AppWindowId target,
                        wenyi::client::MessageId message, const wenyi::client::Value* value) {
                      Check(sender == 821 && target == 0 && message == 501, "broadcast metadata");
                      ++broadcasts;
                      if (value != nullptr) {
                        broadcast_payload = value->as_i64().value_or(0);
                      }
                    });
  CheckOk(broadcast_sub, "broadcast subscribe");
  auto broadcast_value = wenyi::client::Value::from_i64(77);
  CheckOk(bus.broadcast(821, 501, &broadcast_value), "broadcast queues");
  auto broadcast_pumped = bus.pump(8);
  CheckOk(broadcast_pumped, "broadcast pump");
  Check(broadcasts == 1 && broadcast_payload == 77, "broadcast delivered once");
  Check(messages == 1, "target subscription does not see broadcast");

  int request_handlers = 0;
  auto request_sub = bus.subscribe_requests(
      820, 600,
      [&bus, &request_handlers, &payload](
          wenyi::client::AppWindowId sender, wenyi::client::AppWindowId target,
          wenyi::client::MessageId message, wenyi::client::RequestId request,
          const wenyi::client::Value* value) {
        Check(sender == 821 && target == 820 && message == 600, "request routing metadata");
        ++request_handlers;
        Check(value != nullptr && value->as_i64().value_or(0) == 42, "request payload");
        auto result = wenyi::client::Value::from_i64(99);
        CheckOk(bus.reply(request, wenyi::client::Status(WY_OK), &result), "request reply");
      });
  CheckOk(request_sub, "request subscribe");
  int replies = 0;
  wenyi::client::Status reply_status(WY_ERR_INVALID_STATE);
  int64_t reply_value = 0;
  auto request = bus.request(821, 820, 600, &payload,
                             [&replies, &reply_status, &reply_value](
                                 wenyi::client::RequestId request_id, wenyi::client::Status status,
                                 const wenyi::client::Value* value) {
                               Check(request_id != 0, "reply correlation id");
                               ++replies;
                               reply_status = status;
                               if (value != nullptr) {
                                 reply_value = value->as_i64().value_or(0);
                               }
                             });
  CheckOk(request, "message request");
  auto pump_request = bus.pump(8);
  CheckOk(pump_request, "request pump delivery");
  auto pump_reply = bus.pump(8);
  CheckOk(pump_reply, "reply pump delivery");
  Check(request_handlers == 1, "request handler ran once");
  Check(replies == 1 && reply_status.ok() && reply_value == 99, "request reply delivered");

  int missing_replies = 0;
  wenyi::client::Status missing_status;
  auto missing_request = bus.request(
      821, 820, 602, nullptr,
      [&missing_replies, &missing_status](wenyi::client::RequestId, wenyi::client::Status status,
                                          const wenyi::client::Value*) {
        ++missing_replies;
        missing_status = status;
      });
  CheckOk(missing_request, "missing handler request");
  CheckOk(bus.pump(8), "missing handler pump");
  Check(missing_replies == 1 && missing_status.is(WY_ERR_NOT_FOUND),
        "request without handler completes NOT_FOUND");

  int canceled_replies = 0;
  auto canceled_request =
      bus.request(821, 820, 601, nullptr,
                  [&canceled_replies](wenyi::client::RequestId, wenyi::client::Status,
                                      const wenyi::client::Value*) { ++canceled_replies; });
  CheckOk(canceled_request, "cancellable request");
  if (canceled_request.ok()) {
    CheckOk(bus.cancel_request(canceled_request.value()), "cancel request");
  }
  CheckOk(bus.pump(8), "cancel request pump");
  Check(canceled_replies == 0, "canceled request does not invoke reply");

  auto throwing_message = bus.subscribe(
      820, 700,
      [](wenyi::client::AppWindowId, wenyi::client::AppWindowId, wenyi::client::MessageId,
         const wenyi::client::Value*) { throw std::runtime_error("message callback failure"); });
  CheckOk(throwing_message, "throwing message subscribe");
  CheckOk(bus.send(821, 820, 700, nullptr), "throwing message send");
  auto throwing_pump = bus.pump(8);
  CheckOk(throwing_pump, "exception in message callback is caught");
  if (throwing_pump.ok()) {
    Check(throwing_pump.value() == 1, "throwing message counted as delivered");
  }

  if (request_sub.ok()) {
    request_sub->reset();
  }
  if (broadcast_sub.ok()) {
    broadcast_sub->reset();
  }
  if (throwing_message.ok()) {
    throwing_message->reset();
  }
  CheckOk(sender_window->unregister(), "unregister sender");
  CheckOk(target_window->unregister(), "unregister target");
  auto final_count = windows.count();
  Check(final_count.ok() && final_count.value() == 0, "all windows unregistered");

  // Wrong-thread task pump rejection.
  wenyi::client::Status pump_thread_status;
  std::thread pump_thread(
      [&tasks, &pump_thread_status]() { pump_thread_status = tasks.pump(1).status(); });
  pump_thread.join();
  Check(pump_thread_status.is(WY_ERR_WRONG_THREAD), "task pump off owner thread rejected");
}

void TestComponentModelWrappers() {
  int main_builds = 0;
  bool fail_build = false;
  int fallback_builds = 0;
  int effect_runs = 0;
  int effect_cleanups = 0;
  int error_calls = 0;
  wenyi::client::Status last_error_status;
  std::string last_error_message;
  int consumer_builds = 0;
  bool consumer_fail = false;
  int child_builds = 0;

  wenyi::client::Config config;
  config.width = 640;
  config.height = 480;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "component runtime context");
  if (!context.ok()) {
    return;
  }
  auto app = wenyi::client::App::create(*context);
  CheckOk(app, "component runtime app");
  if (!app.ok()) {
    return;
  }
  auto components = app->components();

  auto make_button = [](const wenyi::client::ComponentBuildContext& build_context)
      -> wenyi::client::Result<wy_component> {
    if (build_context.scene_context == nullptr) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(WY_ERR_INVALID_STATE));
    }
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_BUTTON;
    desc.parent = build_context.parent;
    wy_component root = 0;
    const wy_status status = wy_component_create(build_context.scene_context, &desc, &root);
    if (status != WY_OK) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(status));
    }
    return wenyi::client::Result<wy_component>(root);
  };

  wenyi::client::ComponentDefDesc main_desc;
  main_desc.id = 9001;
  main_desc.name = "test.main";
  main_desc.props = {{1, WY_VALUE_I64, 0, "count"}};
  main_desc.state = {{10, WY_VALUE_I64, 0, "local"}};
  main_desc.slots = {{100, "body", false}};
  main_desc.update_policy = wenyi::client::ComponentUpdatePolicy::kManual;
  main_desc.build = [&main_builds, &fail_build,
                     &make_button](const wenyi::client::ComponentBuildContext& build_context)
      -> wenyi::client::Result<wy_component> {
    ++main_builds;
    if (fail_build) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(WY_ERR_INVALID_STATE));
    }
    return make_button(build_context);
  };
  auto definition = components.register_definition(main_desc);
  CheckOk(definition, "register component definition");
  if (!definition.ok()) {
    return;
  }
  auto main_definition = std::move(definition).value();
  Check(main_definition.id() == 9001 && main_definition.valid(), "definition handle");
  Check(components.register_definition(main_desc).status().is(WY_ERR_ALREADY_EXISTS),
        "duplicate definition rejected");

  wenyi::client::ComponentInstanceDesc instance_desc;
  instance_desc.definition = main_definition.id();
  instance_desc.key = 7;
  instance_desc.props = {{1, wenyi::client::Value::from_i64(3)}};
  auto created = components.create_instance(instance_desc);
  CheckOk(created, "create component instance");
  if (!created.ok()) {
    return;
  }
  auto instance = std::move(created).value();
  Check(instance.valid() && main_builds == 1, "instance built once");
  Check(main_definition.unregister().status().is(WY_ERR_BUSY),
        "definition unregister busy with instance");
  auto prop = instance.get_prop(1);
  CheckOk(prop, "get prop");
  if (prop.ok()) {
    Check(prop->as_i64().value_or(0) == 3, "prop value");
  }
  auto props = instance.get_props();
  CheckOk(props, "get props");
  if (props.ok()) {
    Check(props->size() == 1 && (*props)[0].key == 1, "props snapshot");
  }
  CheckOk(instance.set_props({{1, wenyi::client::Value::from_i64(5)}}), "set props");
  auto updated_prop = instance.get_prop(1);
  Check(updated_prop.ok() && updated_prop->as_i64().value_or(0) == 5, "prop updated");
  Check(instance.set_props({{99, wenyi::client::Value::from_i64(1)}}).status().is(WY_ERR_NOT_FOUND),
        "unknown prop rejected");
  Check(instance.get_state(10).status().is(WY_ERR_NOT_FOUND), "state initially unset");
  CheckOk(instance.set_state(10, wenyi::client::Value::from_i64(42)), "set state");
  auto state_value = instance.get_state(10);
  Check(state_value.ok() && state_value->as_i64().value_or(0) == 42, "state value");
  CheckOk(instance.request_rebuild(), "request rebuild");
  Check(main_builds == 2, "rebuild invokes builder");
  auto root_handle = instance.root();
  CheckOk(root_handle, "instance root");
  if (root_handle.ok()) {
    Check(wy_component_is_valid(context->native_handle(), root_handle.value()) != 0,
          "instance root is native component");
  }
  auto found = components.find_instance(0, 7);
  CheckOk(found, "find root keyed instance");
  if (found.ok()) {
    Check(found->id() == instance.id(), "find returns same instance");
  }
  auto child_missing = instance.find_child(123);
  Check(child_missing.status().is(WY_ERR_NOT_FOUND), "find child missing");

  // Slot attach/get/detach.
  wy_component_desc slot_component_desc = wy_component_desc_zero();
  slot_component_desc.type_id = WY_TYPE_TEXT;
  slot_component_desc.parent = wy_context_root(context->native_handle());
  auto slot_component = wenyi::client::Component::create(*context, slot_component_desc);
  CheckOk(slot_component, "slot native component");
  if (slot_component.ok()) {
    auto owner = std::move(slot_component).value();
    CheckOk(instance.slot_attach(100, owner.handle()), "slot attach");
    auto attached = instance.slot_get(100);
    Check(attached.ok() && attached.value() == owner.handle(), "slot get attached");
    CheckOk(instance.slot_detach(100), "slot detach");
    Check(instance.slot_get(100).status().is(WY_ERR_NOT_FOUND), "slot get after detach");
  }

  // Effects: run, dependency update cleanup/run, remove cleanup.
  auto effect =
      instance.add_effect({10}, [&effect_runs, &effect_cleanups](wenyi::client::ComponentInstanceId,
                                                                 wenyi::client::EffectPhase phase,
                                                                 wenyi::client::EffectId) {
        if (phase == wenyi::client::EffectPhase::kCleanup) {
          ++effect_cleanups;
        } else {
          ++effect_runs;
        }
        return wenyi::client::Status(WY_OK);
      });
  CheckOk(effect, "effect add");
  Check(effect_runs == 1, "effect runs on add");
  CheckOk(instance.set_state(10, wenyi::client::Value::from_i64(43)), "effect dependency set");
  Check(effect_runs == 2 && effect_cleanups == 1, "effect reruns after cleanup");
  if (effect.ok()) {
    CheckOk(instance.remove_effect(effect.value()), "effect remove");
    Check(effect_cleanups == 2, "effect cleanup on remove");
  }

  // Error handler and boundary fallback/retry.
  CheckOk(instance.set_error_handler([&error_calls, &last_error_status, &last_error_message](
                                         wenyi::client::ComponentInstanceId,
                                         wenyi::client::Status status, std::string_view message) {
    ++error_calls;
    last_error_status = status;
    last_error_message = std::string(message);
  }),
          "set component error handler");
  fail_build = true;
  auto rebuild_failed = instance.request_rebuild();
  Check(rebuild_failed.status().is(WY_ERR_INVALID_STATE), "failing rebuild reports error");
  Check(error_calls >= 1 && last_error_status.is(WY_ERR_INVALID_STATE),
        "component error handler called");
  Check(instance.error().status.is(WY_ERR_INVALID_STATE), "component error snapshot");
  fail_build = false;
  CheckOk(instance.request_rebuild(), "rebuild recovers after failure");

  // Throwing error handler must not cross the C boundary.
  CheckOk(instance.set_error_handler(
              [](wenyi::client::ComponentInstanceId, wenyi::client::Status, std::string_view) {
                throw std::runtime_error("handler failure");
              }),
          "set throwing error handler");
  fail_build = true;
  Check(instance.request_rebuild().status().is(WY_ERR_INVALID_STATE),
        "throwing handler failure is caught");
  fail_build = false;
  CheckOk(instance.request_rebuild(), "rebuild after throwing handler");

  wenyi::client::ComponentErrorBoundaryDesc boundary_desc;
  boundary_desc.max_retries = 1;
  boundary_desc.fallback = [&fallback_builds, &make_button](
                               const wenyi::client::ComponentBuildContext& build_context,
                               wenyi::client::Status,
                               std::string_view) -> wenyi::client::Result<wy_component> {
    ++fallback_builds;
    return make_button(build_context);
  };
  CheckOk(instance.set_error_boundary(boundary_desc), "set error boundary");
  fail_build = true;
  CheckOk(instance.request_rebuild(), "error boundary catches rebuild failure");
  Check(fallback_builds == 1, "boundary fallback built");
  auto boundary_info = instance.boundary_info();
  CheckOk(boundary_info, "boundary info");
  if (boundary_info.ok()) {
    Check(boundary_info->configured && boundary_info->fallback_active &&
              boundary_info->error_status.is(WY_ERR_INVALID_STATE),
          "boundary snapshot reports fallback");
  }
  fail_build = false;
  CheckOk(instance.retry(), "boundary retry recovers");
  auto recovered_info = instance.boundary_info();
  Check(recovered_info.ok() && !recovered_info->fallback_active && recovered_info->retry_count == 1,
        "boundary retry clears fallback");

  // Component context provider/consumer and required-context failure.
  wenyi::client::ComponentDefDesc provider_desc;
  provider_desc.id = 9002;
  provider_desc.name = "test.provider";
  provider_desc.build = [&make_button](const wenyi::client::ComponentBuildContext& c)
      -> wenyi::client::Result<wy_component> { return make_button(c); };
  auto provider_def = components.register_definition(provider_desc);
  CheckOk(provider_def, "provider definition");
  wenyi::client::ComponentDefDesc consumer_desc;
  consumer_desc.id = 9003;
  consumer_desc.name = "test.consumer";
  consumer_desc.update_policy = wenyi::client::ComponentUpdatePolicy::kRebuild;
  consumer_desc.build =
      [&consumer_builds, &consumer_fail, &make_button](
          const wenyi::client::ComponentBuildContext& c) -> wenyi::client::Result<wy_component> {
    ++consumer_builds;
    if (consumer_fail) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(WY_ERR_INVALID_STATE));
    }
    return make_button(c);
  };
  auto consumer_def = components.register_definition(consumer_desc);
  CheckOk(consumer_def, "consumer definition");
  if (provider_def.ok() && consumer_def.ok()) {
    auto provider_definition = std::move(provider_def).value();
    auto consumer_definition = std::move(consumer_def).value();
    CheckOk(consumer_definition.require_context({{500, WY_VALUE_I64, 0, "context.value"}}),
            "require context schema");
    wenyi::client::ComponentInstanceDesc provider_instance_desc;
    provider_instance_desc.definition = provider_definition.id();
    provider_instance_desc.key = 21;
    auto provider = components.create_instance(provider_instance_desc);
    CheckOk(provider, "provider instance");
    wenyi::client::ComponentInstanceDesc consumer_instance_desc;
    consumer_instance_desc.definition = consumer_definition.id();
    consumer_instance_desc.parent_instance = provider.ok() ? provider->id() : 0;
    consumer_instance_desc.key = 22;
    auto missing_consumer = components.create_instance(consumer_instance_desc);
    Check(missing_consumer.status().is(WY_ERR_NOT_FOUND),
          "missing required context rejects create");
    if (provider.ok()) {
      CheckOk(provider->set_context(500, wenyi::client::Value::from_i64(7)),
              "set provider context");
      auto consumer = components.create_instance(consumer_instance_desc);
      CheckOk(consumer, "consumer instance");
      if (consumer.ok()) {
        Check(consumer_builds == 1, "consumer built once");
        auto context_value = consumer->get_context(500);
        Check(context_value.ok() && context_value->as_i64().value_or(0) == 7,
              "inherited context value");
        CheckOk(provider->set_context(500, wenyi::client::Value::from_i64(8)),
                "update provider context");
        Check(consumer_builds == 2, "rebuild consumer on context change");
        auto updated_context = consumer->get_context(500);
        Check(updated_context.ok() && updated_context->as_i64().value_or(0) == 8,
              "consumer sees updated context");
        consumer_fail = true;
        Check(consumer->request_rebuild().status().is(WY_ERR_INVALID_STATE),
              "consumer rebuild failure");
        consumer_fail = false;
        CheckOk(consumer->destroy(), "destroy consumer");
      }
      CheckOk(provider->destroy(), "destroy provider");
    }
    CheckOk(consumer_definition.unregister(), "unregister consumer definition");
    CheckOk(provider_definition.unregister(), "unregister provider definition");
  }

  // Keyed child reconciliation preserves retained identity and state.
  wenyi::client::ComponentDefDesc parent_keyed_desc;
  parent_keyed_desc.id = 9010;
  parent_keyed_desc.name = "test.keyed.parent";
  parent_keyed_desc.build = [&make_button](const wenyi::client::ComponentBuildContext& c)
      -> wenyi::client::Result<wy_component> { return make_button(c); };
  auto parent_keyed_def = components.register_definition(parent_keyed_desc);
  CheckOk(parent_keyed_def, "keyed parent definition");
  wenyi::client::ComponentDefDesc child_keyed_desc;
  child_keyed_desc.id = 9011;
  child_keyed_desc.name = "test.keyed.child";
  child_keyed_desc.state = {{10, WY_VALUE_I64, 0, "local"}};
  child_keyed_desc.build =
      [&child_builds, &make_button](
          const wenyi::client::ComponentBuildContext& c) -> wenyi::client::Result<wy_component> {
    ++child_builds;
    return make_button(c);
  };
  auto child_keyed_def = components.register_definition(child_keyed_desc);
  CheckOk(child_keyed_def, "keyed child definition");
  if (parent_keyed_def.ok() && child_keyed_def.ok()) {
    auto parent_definition = std::move(parent_keyed_def).value();
    auto child_definition = std::move(child_keyed_def).value();
    wenyi::client::ComponentInstanceDesc parent_instance_desc;
    parent_instance_desc.definition = parent_definition.id();
    parent_instance_desc.key = 30;
    auto parent_instance = components.create_instance(parent_instance_desc);
    CheckOk(parent_instance, "keyed parent instance");
    if (parent_instance.ok()) {
      CheckOk(parent_instance->reconcile_children(
                  {{child_definition.id(), 1, {}}, {child_definition.id(), 2, {}}}),
              "reconcile two keyed children");
      auto first = parent_instance->find_child(1);
      auto second = parent_instance->find_child(2);
      CheckOk(first, "find keyed child 1");
      CheckOk(second, "find keyed child 2");
      if (first.ok() && second.ok()) {
        CheckOk(second->set_state(10, wenyi::client::Value::from_i64(77)), "set child state");
        CheckOk(parent_instance->reconcile_children(
                    {{child_definition.id(), 3, {}}, {child_definition.id(), 2, {}}}),
                "reconcile retain/remove/add");
        Check(parent_instance->find_child(1).status().is(WY_ERR_NOT_FOUND),
              "removed keyed child gone");
        auto retained = parent_instance->find_child(2);
        Check(retained.ok() && retained->id() == second->id(), "retained child keeps identity");
        if (retained.ok()) {
          auto retained_state = retained->get_state(10);
          Check(retained_state.ok() && retained_state->as_i64().value_or(0) == 77,
                "retained child keeps state");
        }
        Check(parent_instance->find_child(3).ok(), "new keyed child created");
      }
      CheckOk(parent_instance->reconcile_children({}), "empty reconcile removes children");
      Check(parent_instance->find_child(2).status().is(WY_ERR_NOT_FOUND),
            "empty reconcile removed keyed child");
      CheckOk(parent_instance->destroy(), "destroy keyed parent");
    }
    CheckOk(child_definition.unregister(), "unregister keyed child definition");
    CheckOk(parent_definition.unregister(), "unregister keyed parent definition");
  }

  // Throwing component builder is converted to a status.
  wenyi::client::ComponentDefDesc throwing_desc;
  throwing_desc.id = 9020;
  throwing_desc.name = "test.throwing";
  throwing_desc.build =
      [](const wenyi::client::ComponentBuildContext&) -> wenyi::client::Result<wy_component> {
    throw std::runtime_error("build failure");
  };
  auto throwing_def = components.register_definition(throwing_desc);
  CheckOk(throwing_def, "throwing definition");
  if (throwing_def.ok()) {
    wenyi::client::ComponentInstanceDesc throwing_instance_desc;
    throwing_instance_desc.definition = throwing_def->id();
    Check(components.create_instance(throwing_instance_desc).status().is(WY_ERR_INVALID_STATE),
          "throwing builder returns status");
    CheckOk(throwing_def->unregister(), "unregister throwing definition");
  }

  CheckOk(instance.destroy(), "destroy main component instance");
  CheckOk(main_definition.unregister(), "unregister main definition");
}

void TestPagesRouterWrappers() {
  int a_builds = 0;
  int a_enters = 0;
  int a_leaves = 0;
  int a_disposes = 0;
  bool a_deny_leave = false;
  int b_builds = 0;
  int modal_builds = 0;
  int loader_starts = 0;
  int loader_cancels = 0;
  int loader_completes = 0;
  wenyi::client::PageLoadId last_load = 0;
  wenyi::client::Status loader_result_status;
  bool fail_page_build = false;
  int page_fallbacks = 0;
  double initial_scroll_offset = 40.0;
  int throwing_route_builds = 0;

  wenyi::client::Config config;
  config.width = 640;
  config.height = 480;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "pages context");
  if (!context.ok()) {
    return;
  }
  auto app = wenyi::client::App::create(*context);
  CheckOk(app, "pages app");
  if (!app.ok()) {
    return;
  }
  auto make_button =
      [](const wenyi::client::PageContext& page_context) -> wenyi::client::Result<wy_component> {
    if (page_context.scene_context == nullptr) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(WY_ERR_INVALID_STATE));
    }
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_BUTTON;
    desc.parent = page_context.parent;
    wy_component root = 0;
    const wy_status status = wy_component_create(page_context.scene_context, &desc, &root);
    if (status != WY_OK) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(status));
    }
    return wenyi::client::Result<wy_component>(root);
  };

  auto router = app->router();
  wenyi::client::RouteDesc route_a;
  route_a.id = 1101;
  route_a.path = "/a";
  route_a.name = "page.a";
  route_a.build = [&a_builds, &make_button](
                      const wenyi::client::PageContext& pc) -> wenyi::client::Result<wy_component> {
    ++a_builds;
    return make_button(pc);
  };
  route_a.enter = [&a_enters](const wenyi::client::PageContext&) -> wenyi::client::Result<void> {
    ++a_enters;
    return wenyi::client::success();
  };
  route_a.leave = [&a_leaves](const wenyi::client::PageContext&) -> wenyi::client::Result<void> {
    ++a_leaves;
    return wenyi::client::success();
  };
  route_a.can_leave =
      [&a_deny_leave](const wenyi::client::PageContext&) -> wenyi::client::Result<void> {
    if (a_deny_leave) {
      return wenyi::client::failure(wenyi::client::Status(WY_ERR_DENIED));
    }
    return wenyi::client::success();
  };
  route_a.dispose =
      [&a_disposes](const wenyi::client::PageContext&) -> wenyi::client::Result<void> {
    ++a_disposes;
    return wenyi::client::success();
  };
  auto route_a_handle = router.register_route(route_a);
  CheckOk(route_a_handle, "register route a");
  if (!route_a_handle.ok()) {
    return;
  }
  auto route_a_result = std::move(route_a_handle).value();

  wenyi::client::RouteDesc route_b;
  route_b.id = 1102;
  route_b.path = "/b";
  route_b.name = "page.b";
  route_b.build = [&b_builds, &make_button](
                      const wenyi::client::PageContext& pc) -> wenyi::client::Result<wy_component> {
    ++b_builds;
    return make_button(pc);
  };
  auto route_b_handle = router.register_route(route_b);
  CheckOk(route_b_handle, "register route b");
  if (!route_b_handle.ok()) {
    return;
  }
  auto route_b_result = std::move(route_b_handle).value();

  int modal_enters = 0;
  wenyi::client::RouteDesc route_modal;
  route_modal.id = 1103;
  route_modal.path = "/modal";
  route_modal.name = "page.modal";
  route_modal.presentation = wenyi::client::RoutePresentation::kModal;
  route_modal.build =
      [&modal_builds,
       &make_button](const wenyi::client::PageContext& pc) -> wenyi::client::Result<wy_component> {
    ++modal_builds;
    return make_button(pc);
  };
  route_modal.enter =
      [&modal_enters](const wenyi::client::PageContext&) -> wenyi::client::Result<void> {
    ++modal_enters;
    return wenyi::client::success();
  };
  auto route_modal_handle = router.register_route(route_modal);
  CheckOk(route_modal_handle, "register modal route");
  if (!route_modal_handle.ok()) {
    return;
  }
  auto route_modal_result = std::move(route_modal_handle).value();

  // Path route with typed param and page-scoped store/task.
  wenyi::client::RouteDesc route_user;
  route_user.id = 1104;
  route_user.path = "/user/:id";
  route_user.name = "page.user";
  route_user.params = {{1, WY_VALUE_I64, WY_STORE_FIELD_REQUIRED, "id"}};
  route_user.build =
      [&make_button](const wenyi::client::PageContext& pc) -> wenyi::client::Result<wy_component> {
    auto param = pc.param(1);
    if (!param.ok() || param->as_i64().value_or(0) != 42) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(WY_ERR_INVALID_ARGUMENT));
    }
    return make_button(pc);
  };
  auto route_user_handle = router.register_route(route_user);
  CheckOk(route_user_handle, "register path route");
  if (!route_user_handle.ok()) {
    return;
  }
  auto route_user_result = std::move(route_user_handle).value();

  CheckOk(router.navigate(route_a_result.id()), "navigate route a");
  Check(a_builds == 1 && a_enters == 1, "route a build/enter");
  auto current = router.current();
  CheckOk(current, "router current");
  if (!current.ok()) {
    return;
  }
  auto page_a = std::move(current).value();
  Check(page_a.valid(), "current page valid");
  auto page_route = page_a.route();
  Check(page_route.ok() && page_route.value() == 1101, "page route id");
  auto page_root = page_a.root();
  Check(page_root.ok() && page_root.value() != 0, "page root handle");
  CheckOk(router.stack_size(), "stack size");
  auto stack_at = router.stack_at(0);
  Check(stack_at.ok() && stack_at->id() == page_a.id(), "stack at index");
  auto empty_nav = router.navigate_path("/missing");
  Check(empty_nav.status().is(WY_ERR_NOT_FOUND), "unknown path rejected");
  auto bad_path = router.navigate_path("/user/bad-id");
  Check(bad_path.status().is(WY_ERR_INVALID_ARGUMENT), "invalid typed param rejected");
  CheckOk(router.navigate_path("/user/42"), "navigate typed path");
  auto user_page = router.current();
  CheckOk(user_page, "current user page");
  if (user_page.ok()) {
    auto user_param = user_page->param(1);
    Check(user_param.ok() && user_param->as_i64().value_or(0) == 42, "page param");
    CheckOk(user_page->capture_view_state(), "capture view state on simple page");
    auto view_state = user_page->view_state();
    Check(view_state.ok(), "view state query");
  }
  CheckOk(router.back(), "back to route a");
  a_deny_leave = true;
  Check(router.navigate(route_b_result.id()).status().is(WY_ERR_DENIED),
        "can_leave denial blocks navigation");
  a_deny_leave = false;
  CheckOk(router.navigate(route_b_result.id()), "navigate route b");
  Check(b_builds == 1 && a_leaves >= 1, "route b build and a leave");
  CheckOk(router.back(), "back after denial cleared");
  CheckOk(router.forward(), "forward to route b");
  CheckOk(router.replace(route_a_result.id()), "replace with route a");
  CheckOk(router.push_modal(route_modal_result.id()), "push modal");
  Check(modal_builds == 1 && modal_enters == 1, "modal built and entered");
  CheckOk(router.pop_modal(), "pop modal");
  CheckOk(router.navigate(route_a_result.id()), "navigate a for restore test");
  wenyi::client::RouteEntry entry_a;
  entry_a.route = route_a_result.id();
  wenyi::client::RouteEntry entry_b;
  entry_b.route = route_b_result.id();
  CheckOk(router.restore({entry_a, entry_b}, 1), "restore stack");
  auto restored = router.current();
  Check(restored.ok() && restored->route().ok() && restored->route().value() == route_b_result.id(),
        "restore active route b");
  auto restored_size = router.stack_size();
  Check(restored_size.ok() && restored_size.value() == 2, "restore stack size");
  CheckOk(router.back(), "back after restore builds inactive entry");
  auto restored_a = router.current();
  Check(restored_a.ok() && restored_a->route().ok() &&
            restored_a->route().value() == route_a_result.id(),
        "restored inactive route built on demand");

  // Page-owned store and task scopes.
  std::optional<wenyi::ui::State<int>> page_state;
  auto scoped_page = router.current();
  CheckOk(scoped_page, "scoped page current");
  if (scoped_page.ok()) {
    auto scoped_state =
        wenyi::ui::State<int>::create(app.value(), 0x9101, 5, 1, wenyi::client::StoreScope::kPage,
                                      scoped_page->id(), "page.state");
    CheckOk(scoped_state, "page scoped state create");
    if (scoped_state.ok()) {
      page_state.emplace(std::move(scoped_state).value());
      Check(page_state->runtime_backed(), "page state runtime backed");
      Check(page_state->get() == 5, "page state initial value");
      page_state->set(9);
      Check(page_state->get() == 9, "page state update");
      auto tasks = app->tasks();
      int page_task_ran = 0;
      auto page_task =
          tasks.post_for_page(scoped_page->id(), 0, [&page_task_ran] { ++page_task_ran; });
      CheckOk(page_task, "page task post");
      CheckOk(tasks.pump(4), "page task pump");
      Check(page_task_ran == 1, "page task ran");
    }
  }
  CheckOk(router.replace(route_b_result.id()), "replace disposes page scope");
  if (page_state.has_value()) {
    Check(page_state->try_set(10).status().is(WY_ERR_INVALID_HANDLE),
          "page scoped state slice destroyed with page disposal");
  }
  page_state.reset();

  // Async page loader lifecycle on a fresh route so registration precedes use.
  wenyi::client::PageLoaderDesc loader_desc;
  loader_desc.start = [&loader_starts, &last_load](
                          const wenyi::client::PageContext&,
                          wenyi::client::PageLoadId load) -> wenyi::client::Result<void> {
    ++loader_starts;
    last_load = load;
    return wenyi::client::success();
  };
  loader_desc.cancel = [&loader_cancels](const wenyi::client::PageContext&,
                                         wenyi::client::PageLoadId) { ++loader_cancels; };
  loader_desc.complete = [&loader_completes, &loader_result_status](
                             const wenyi::client::PageContext&, wenyi::client::PageLoadId,
                             wenyi::client::Status status, const wenyi::client::Value*) {
    ++loader_completes;
    loader_result_status = status;
  };
  wenyi::client::RouteDesc route_load;
  route_load.id = 1108;
  route_load.path = "/load";
  route_load.name = "page.load";
  route_load.build =
      [&make_button](const wenyi::client::PageContext& pc) -> wenyi::client::Result<wy_component> {
    return make_button(pc);
  };
  auto route_load_handle = router.register_route(route_load);
  CheckOk(route_load_handle, "register loader route");
  if (route_load_handle.ok()) {
    auto route_load_result = std::move(route_load_handle).value();
    CheckOk(route_load_result.set_loader(loader_desc), "route set loader");
    CheckOk(router.navigate(route_load_result.id()), "navigate route with loader");
    Check(loader_starts >= 1, "loader started");
    auto loading_page = router.current();
    CheckOk(loading_page, "loading page current");
    if (loading_page.ok()) {
      auto load_state = loading_page->load_state();
      Check(load_state.ok() && load_state->state == wenyi::client::PageLoadState::kLoading,
            "loader state loading");
      auto value = wenyi::client::Value::from_i64(7);
      CheckOk(loading_page->load_complete(last_load, wenyi::client::Status(WY_OK), &value),
              "loader complete");
      Check(loader_completes == 1 && loader_result_status.ok(), "loader result callback");
      auto ready_state = loading_page->load_state();
      Check(ready_state.ok() && ready_state->state == wenyi::client::PageLoadState::kReady &&
                ready_state->has_value && ready_state->value.as_i64().value_or(0) == 7,
            "loader state ready with value");
      auto retry = loading_page->load_retry();
      CheckOk(retry, "loader retry");
      if (retry.ok()) {
        CheckOk(
            loading_page->load_complete(retry.value(), wenyi::client::Status(WY_ERR_IO), nullptr),
            "loader complete error");
        auto error_state = loading_page->load_state();
        Check(error_state.ok() && error_state->state == wenyi::client::PageLoadState::kError &&
                  error_state->status.is(WY_ERR_IO) && error_state->attempts == 2,
              "loader error state and attempts");
        CheckOk(loading_page->load_retry(), "second loader retry");
        CheckOk(router.replace(route_a_result.id()), "leave to cancel loader");
        Check(loader_cancels >= 1, "loader canceled on replace");
        auto stale = loading_page->load_complete(last_load, wenyi::client::Status(WY_OK), nullptr);
        Check(stale.status().is(WY_ERR_INVALID_HANDLE), "stale load completion rejected");
      }
    }
  }

  // Page error boundary fallback and explicit retry.
  wenyi::client::RouteDesc route_error;
  route_error.id = 1105;
  route_error.path = "/error-page";
  route_error.name = "page.error";
  route_error.build =
      [&fail_page_build,
       &make_button](const wenyi::client::PageContext& pc) -> wenyi::client::Result<wy_component> {
    if (fail_page_build) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(WY_ERR_INVALID_STATE));
    }
    return make_button(pc);
  };
  auto route_error_handle = router.register_route(route_error);
  CheckOk(route_error_handle, "register error route");
  if (route_error_handle.ok()) {
    auto route_error_result = std::move(route_error_handle).value();
    wenyi::client::PageErrorBoundaryDesc page_boundary;
    page_boundary.max_retries = 1;
    page_boundary.fallback = [&page_fallbacks, &make_button](
                                 const wenyi::client::PageContext& pc, wenyi::client::Status,
                                 std::string_view) -> wenyi::client::Result<wy_component> {
      ++page_fallbacks;
      return make_button(pc);
    };
    CheckOk(route_error_result.set_error_boundary(page_boundary), "set route error boundary");
    fail_page_build = true;
    CheckOk(router.navigate(route_error_result.id()), "fallback page navigate");
    auto fallback_page = router.current();
    CheckOk(fallback_page, "fallback current page");
    if (fallback_page.ok()) {
      auto info = fallback_page->boundary_info();
      Check(info.ok() && info->configured && info->fallback_active &&
                info->error_status.is(WY_ERR_INVALID_STATE) && page_fallbacks == 1,
            "page fallback active");
    }
    fail_page_build = false;
    if (fallback_page.ok()) {
      CheckOk(fallback_page->retry(), "page explicit retry");
      auto info = fallback_page->boundary_info();
      Check(info.ok() && !info->fallback_active && info->retry_count == 1,
            "page retry clears fallback");
      Check(fallback_page->retry().status().is(WY_ERR_LIMIT), "page retry respects max_retries");
    }
    fail_page_build = true;
    auto retry_limited = router.navigate(route_a_result.id());
    CheckOk(retry_limited, "navigate away from error page");
    fail_page_build = false;
  }

  // View state capture/restore on scrollable page content.
  wenyi::client::RouteDesc route_scroll;
  route_scroll.id = 1106;
  route_scroll.path = "/scroll-page";
  route_scroll.name = "page.scroll";
  route_scroll.build =
      [&initial_scroll_offset](
          const wenyi::client::PageContext& pc) -> wenyi::client::Result<wy_component> {
    if (pc.scene_context == nullptr) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(WY_ERR_INVALID_STATE));
    }
    wy_style area_style = {};
    wy_style_init(&area_style, sizeof(area_style));
    area_style.width.kind = WY_LENGTH_PX;
    area_style.width.value = 180.0f;
    area_style.height.kind = WY_LENGTH_PX;
    area_style.height.value = 90.0f;
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = WY_TYPE_SCROLL_AREA;
    desc.parent = pc.parent;
    desc.style = &area_style;
    wy_component area = 0;
    if (wy_component_create(pc.scene_context, &desc, &area) != WY_OK) {
      return wenyi::client::Result<wy_component>(wenyi::client::Status(WY_ERR_INVALID_STATE));
    }
    wy_component_set_str(pc.scene_context, area, WY_PROP_DEBUG_NAME, "main-scroll", 11);
    wy_component_set_f64(pc.scene_context, area, WY_PROP_MAX_OFFSET, 500.0);
    wy_component_set_f64(pc.scene_context, area, WY_PROP_OFFSET, initial_scroll_offset);
    return wenyi::client::Result<wy_component>(area);
  };
  auto route_scroll_handle = router.register_route(route_scroll);
  CheckOk(route_scroll_handle, "register scroll route");
  if (route_scroll_handle.ok()) {
    auto route_scroll_result = std::move(route_scroll_handle).value();
    CheckOk(router.navigate(route_scroll_result.id()), "navigate scroll page");
    auto scroll_page = router.current();
    CheckOk(scroll_page, "scroll page current");
    if (scroll_page.ok()) {
      CheckOk(scroll_page->capture_view_state(), "capture scroll view state");
      auto view = scroll_page->view_state();
      Check(view.ok() && view->captured && view->scroll_count >= 1,
            "view state captured scroll entry");
      if (view.ok() && view->scroll_count >= 1) {
        auto scroll = scroll_page->scroll_state(0);
        Check(scroll.ok() && std::fabs(scroll->offset - 40.0) < 0.01, "captured scroll offset");
      }
      auto root = scroll_page->root();
      if (root.ok()) {
        wy_component_set_f64(context->native_handle(), root.value(), WY_PROP_OFFSET, 0.0);
      }
      CheckOk(scroll_page->restore_view_state(), "restore scroll view state");
      wy_value restored_raw = wy_value_zero();
      const wy_status restored_status = wy_component_get(
          context->native_handle(), root.ok() ? root.value() : 0, WY_PROP_OFFSET, &restored_raw);
      Check(restored_status == WY_OK && restored_raw.kind == static_cast<uint32_t>(WY_VALUE_F64) &&
                std::fabs(restored_raw.f64 - 40.0) < 0.01,
            "scroll offset restored");
    }
  }

  // Throwing route builder is converted into a status.
  wenyi::client::RouteDesc route_throw;
  route_throw.id = 1107;
  route_throw.path = "/throw";
  route_throw.name = "page.throw";
  route_throw.build =
      [&throwing_route_builds](
          const wenyi::client::PageContext&) -> wenyi::client::Result<wy_component> {
    ++throwing_route_builds;
    throw std::runtime_error("page build failure");
  };
  auto route_throw_handle = router.register_route(route_throw);
  CheckOk(route_throw_handle, "register throw route");
  if (route_throw_handle.ok()) {
    auto route_throw_result = std::move(route_throw_handle).value();
    auto nav = router.navigate(route_throw_result.id());
    Check(nav.status().is(WY_ERR_INVALID_STATE), "throwing page builder returns status");
    Check(throwing_route_builds == 1, "throwing page builder called once");
  }

  // Window router independent stack and window teardown.
  auto windows = app->windows();
  wenyi::client::AppWindowDesc window_desc;
  window_desc.id = 1201;
  window_desc.name = "router-window";
  auto runtime_window = windows.register_window(window_desc);
  CheckOk(runtime_window, "register router window");
  if (runtime_window.ok()) {
    auto window_router = runtime_window->router();
    CheckOk(window_router.navigate(route_a_result.id()), "window router navigate");
    auto window_page = window_router.current();
    Check(window_page.ok() && window_page->route().ok() &&
              window_page->route().value() == route_a_result.id(),
          "window router current");
    if (window_page.ok()) {
      auto page_window = window_page->window();
      Check(page_window.ok() && page_window.value() == 1201, "page reports owning window");
    }
    CheckOk(window_router.navigate(route_b_result.id()), "window router second page");
    CheckOk(window_router.back(), "window router back");
    auto back_page = window_router.current();
    Check(back_page.ok() && back_page->route().ok() &&
              back_page->route().value() == route_a_result.id(),
          "window router history is independent");
    CheckOk(window_router.push_modal(route_modal_result.id()), "window router modal");
    CheckOk(window_router.pop_modal(), "window router pop modal");
    CheckOk(runtime_window->unregister(), "unregister router window disposes pages");
  }

  // Routed routes with page history stay busy; an unused route unregisters.
  Check(route_a_result.unregister().status().is(WY_ERR_BUSY), "used route unregister stays busy");
  wenyi::client::RouteDesc unused_route;
  unused_route.id = 1199;
  unused_route.path = "/unused";
  unused_route.name = "page.unused";
  unused_route.build =
      [&make_button](const wenyi::client::PageContext& pc) -> wenyi::client::Result<wy_component> {
    return make_button(pc);
  };
  auto unused = router.register_route(unused_route);
  CheckOk(unused, "register unused route");
  if (unused.ok()) {
    auto unused_handle = std::move(unused).value();
    CheckOk(unused_handle.unregister(), "unused route unregisters");
    Check(unused_handle.unregister().status().is(WY_ERR_INVALID_HANDLE),
          "unregister twice invalid handle");
  }
}

void TestReactiveRuntimeBacking() {
  struct CustomStateValue {
    int value = 0;
  };

  // Standalone State<T> is backed by a state-only AppStore.
  wenyi::ui::State<int> count{0};
  Check(count.runtime_backed(), "standalone state is runtime backed");
  Check(count.runtime_app() != nullptr, "standalone state owns runtime app");
  Check(count.native_store().valid(), "standalone state exposes store");
  Check(count.store_slice() != 0 && count.store_key() == 1, "standalone state slice/key");
  count.set(4);
  Check(count.get() == 4, "standalone state updates");
  auto backing = count.native_store().get(count.store_slice(), count.store_key());
  Check(backing.ok() && backing->as_i64().value_or(-1) == 4, "state value lives in store");
  CheckOk(count.native_store().set(count.store_slice(), count.store_key(),
                                   wenyi::client::Value::from_i64(6)),
          "external store mutation");
  Check(count.get() == 6, "state get reflects store mutation");
  int observed = 0;
  {
    wenyi::ui::Subscription subscription =
        count.subscribe([&observed](int value) { observed = value; });
    count.set(8);
    Check(observed == 8, "state subscription runs through store");
    subscription.reset();
    count.set(9);
    Check(observed == 8, "detached state subscription stops");
  }
  wenyi::ui::State<int> shared = count;
  shared.set(10);
  Check(count.get() == 10 && shared.get() == 10, "state copies share runtime backing");

  // Compatibility bridge for arbitrary C++ types not representable by wy_value.
  wenyi::ui::State<CustomStateValue> custom{CustomStateValue{3}};
  Check(!custom.runtime_backed(), "custom state type uses compatibility bridge");
  int custom_seen = 0;
  auto custom_sub = custom.subscribe(
      [&custom_seen](const CustomStateValue& value) { custom_seen = value.value; });
  custom.set(CustomStateValue{11});
  Check(custom.get().value == 11 && custom_seen == 11, "custom state compatibility listeners work");
  custom_sub.reset();

  // StateCodec<T> makes custom C++ values runtime-backed through WY_VALUE_OPAQUE.
  {
    constexpr uint64_t point_type_id = wenyi::ui::StateCodec<test_state_codec::Point>::type_id;
    wenyi::ui::State<test_state_codec::Point> point{test_state_codec::Point{1, 2}};
    Check(point.runtime_backed(), "codec state is runtime backed");
    auto point_value = point.native_store().get(point.store_slice(), point.store_key());
    Check(point_value.ok() && point_value->kind() == WY_VALUE_OPAQUE,
          "codec state stores an opaque value");
    if (point_value.ok()) {
      Check(point_value->raw().handle == point_type_id, "codec state stores type id");
      Check(point_value->raw().u64 == 8, "codec state stores canonical bytes");
      std::string bytes;
      if (point_value->raw().ptr != nullptr && point_value->raw().u64 == 8) {
        bytes.assign(static_cast<const char*>(point_value->raw().ptr), 8);
      }
      test_state_codec::Point decoded;
      Check(test_state_codec::DecodePoint(bytes, &decoded) && decoded.x == 1 && decoded.y == 2,
            "codec state bytes decode to initial value");
    }
    point.set(test_state_codec::Point{3, 4});
    Check(point.get().x == 3 && point.get().y == 4, "codec state set/get");
    auto point_read = point.read();
    Check(point_read.ok() && point_read.value().x == 3 && point_read.value().y == 4,
          "codec state read");
    int point_seen = 0;
    {
      wenyi::ui::Subscription point_subscription =
          point.subscribe([&point_seen](const test_state_codec::Point& value) {
            point_seen = value.x * 10 + value.y;
          });
      point.set(test_state_codec::Point{5, 6});
      Check(point_seen == 56, "codec state subscription receives decoded value");
      point_subscription.reset();
      point.set(test_state_codec::Point{7, 8});
      Check(point_seen == 56, "codec state subscription detaches");
    }
    auto rejected = point.try_set(test_state_codec::Point{-1, 0});
    Check(!rejected.ok() && rejected.status().is(WY_ERR_INVALID_ARGUMENT),
          "codec encode failure reports invalid argument");
    Check(point.get().x == 7 && point.get().y == 8, "codec encode failure leaves state unchanged");

    auto wrong_type = point.native_store().set(
        point.store_slice(), point.store_key(),
        wenyi::client::Value::from_opaque(point_type_id + 1, std::string_view("\x01\x02", 2)));
    Check(wrong_type.ok(), "store accepts another opaque type id");
    Check(!point.read().ok(), "codec decode rejects mismatched opaque type id");
    point.set(test_state_codec::Point{9, 10});
    Check(point.get().x == 9 && point.get().y == 10,
          "codec state recovers after invalid store data");
    Check(point.store_slice() != 0 && point.store_key() == 1, "codec state runtime identity");
  }

  // Application runtime integration and core property bindings.
  wenyi::ui::ApplicationOptions options;
  options.width = 640;
  options.height = 480;
  options.headless = true;
  auto application = wenyi::ui::Application::create(options);
  CheckOk(application, "reactive application");
  if (!application.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 640;
  window_options.native.height = 480;
  window_options.native.hidden = true;
  auto window = application->create_window(window_options);
  CheckOk(window, "reactive window");
  if (!window.ok()) {
    return;
  }

  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  wenyi::ui::State<std::string> name{"first"};
  wenyi::ui::Text bound_text(page, "");
  wenyi::ui::Subscription text_binding = wenyi::ui::bind_text(bound_text, name);
  const auto initial_text_property = bound_text.component().get_str(WY_PROP_TEXT);
  Check(initial_text_property.ok() && initial_text_property.value() == "first",
        "bound text property readable");
  name.set("second");
  Check(bound_text.text() == "second", "bind_text updates retained text");
  const auto text_property = bound_text.component().get_str(WY_PROP_TEXT);
  Check(text_property.ok() && text_property.value() == "second",
        "bind_text applies through core binding");
  text_binding.reset();
  name.set("third");
  Check(bound_text.text() == "second", "reset bind_text detaches");

  // String State caching, external store visibility, read() and subscription
  // delivery exercise the borrowed UTF-8 set path and in-place updates.
  Check(name.get() == "third", "string state get tracks latest value");
  CheckOk(name.native_store().set(name.store_slice(), name.store_key(),
                                  wenyi::client::Value::from_string("external")),
          "string state external store set");
  Check(name.get() == "external", "string state get reflects external mutation");
  const auto read_name = name.read();
  Check(read_name.ok() && read_name.value() == "external", "string state read result");
  int string_events = 0;
  std::string last_event;
  {
    wenyi::ui::Subscription string_subscription =
        name.subscribe([&string_events, &last_event](const std::string& value) {
          ++string_events;
          last_event = value;
        });
    name.set("subscribed");
    Check(name.get() == "subscribed" && string_events == 1 && last_event == "subscribed",
          "string state subscription observes set");
    string_subscription.reset();
    name.set("ignored");
    Check(string_events == 1, "string state subscription detach stops notifications");
  }

  wenyi::ui::State<bool> checked_state{false};
  wenyi::ui::Checkbox bound_checkbox(page, "Bound checkbox");
  wenyi::ui::Subscription checkbox_binding = wenyi::ui::bind_checked(bound_checkbox, checked_state);
  checked_state.set(true);
  Check(bound_checkbox.checked(), "bind_checked updates checkbox");
  checkbox_binding.reset();

  wenyi::ui::State<std::string> input_state{"hello"};
  wenyi::ui::Input bound_input(page, "Input");
  wenyi::ui::Subscription input_binding = wenyi::ui::bind_value(bound_input, input_state);
  input_state.set("world");
  auto input_value = bound_input.value();
  Check(input_value.ok() && input_value.value() == "world", "bind_value updates input");
  input_binding.reset();

  wenyi::ui::State<double> progress_state{0.2};
  wenyi::ui::ProgressBar bound_progress(page, 0.0);
  wenyi::ui::Subscription progress_binding =
      wenyi::ui::bind_progress(bound_progress, progress_state);
  progress_state.set(0.75);
  Check(bound_progress.progress() > 0.7, "bind_progress updates progress");
  progress_binding.reset();

  wenyi::ui::State<int64_t> badge_state{1};
  wenyi::ui::Badge bound_badge(page, "0");
  wenyi::ui::Subscription badge_binding = wenyi::ui::bind_count(bound_badge, badge_state);
  badge_state.set(7);
  Check(bound_badge.count() == 7, "bind_count updates badge");
  badge_binding.reset();

  wenyi::ui::State<double> range_state{0.25};
  wenyi::ui::Range bound_range(page, 0.0, 0.0, 1.0, 0.05);
  wenyi::ui::Subscription range_binding = wenyi::ui::bind_value(bound_range, range_state);
  range_state.set(0.65);
  Check(bound_range.value() > 0.6, "bind_value updates range");
  range_binding.reset();

  // Application runtime slice through Application/WiContext.
  auto wired = wenyi::ui::State<int>::create(window->ui(), 0x9201, 12);
  CheckOk(wired, "ui-wired state create");
  if (wired.ok()) {
    auto wired_state = std::move(wired).value();
    Check(wired_state.runtime_app() == &application->runtime(), "state uses application runtime");
    Check(wired_state.get() == 12, "wired state initial");
    wired_state.set(15);
    Check(wired_state.get() == 15, "wired state set");
    auto stored =
        application->runtime().store().get(wired_state.store_slice(), wired_state.store_key());
    Check(stored.ok() && stored->as_i64().value_or(0) == 15,
          "wired state stored in application AppStore");
  }

  // Codec-backed state participates in application transactions and attach.
  auto wired_point = wenyi::ui::State<test_state_codec::Point>::create(
      application->runtime(), 0x9401, test_state_codec::Point{11, 12});
  CheckOk(wired_point, "codec state create on application runtime");
  if (wired_point.ok()) {
    auto point_state = std::move(wired_point).value();
    Check(point_state.runtime_backed(), "wired codec state runtime backed");
    auto transaction_result = application->runtime().store().begin_transaction();
    CheckOk(transaction_result, "codec transaction begin");
    if (transaction_result.ok()) {
      auto transaction = std::move(transaction_result).value();
      CheckOk(point_state.try_set(test_state_codec::Point{21, 22}), "codec transaction set");
      Check(point_state.get().x == 21 && point_state.get().y == 22,
            "codec state sees transaction value");
      CheckOk(transaction.rollback(), "codec transaction rollback");
      Check(point_state.get().x == 11 && point_state.get().y == 12,
            "codec state restored by transaction rollback");
    }
    auto attached = wenyi::ui::State<test_state_codec::Point>::attach(
        application->runtime(), point_state.store_slice(), point_state.store_key(),
        test_state_codec::Point{0, 0});
    CheckOk(attached, "codec state attach existing slice");
    if (attached.ok()) {
      auto attached_state = std::move(attached).value();
      Check(attached_state.get().x == 11 && attached_state.get().y == 12,
            "attached codec state reads existing value");
      attached_state.set(test_state_codec::Point{31, 32});
      Check(point_state.get().x == 31 && point_state.get().y == 32,
            "attached codec state updates shared slice");
    }
  }

  // Window-scoped state is destroyed with window unregister.
  auto runtime_windows = application->runtime().windows();
  wenyi::client::AppWindowDesc runtime_window_desc;
  runtime_window_desc.id = 1301;
  auto runtime_window = runtime_windows.register_window(runtime_window_desc);
  CheckOk(runtime_window, "state scope window register");
  if (runtime_window.ok()) {
    auto window_state =
        wenyi::ui::State<int>::create(application->runtime(), 0x9301, 21, 1,
                                      wenyi::client::StoreScope::kWindow, runtime_window->id());
    CheckOk(window_state, "window scoped state create");
    if (window_state.ok()) {
      auto state = std::move(window_state).value();
      Check(state.get() == 21, "window state initial");
      CheckOk(runtime_window->unregister(), "unregister state scope window");
      Check(state.try_set(22).status().is(WY_ERR_INVALID_HANDLE),
            "window scoped state slice destroyed with window");
    }
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "reactive final commit");
  Check(window->ui().ok(), "reactive ui ok");
}

void TestDiagnosticsWrapper() {
  wenyi::ui::ApplicationOptions options;
  options.width = 640;
  options.height = 400;
  options.headless = true;
  auto application = wenyi::ui::Application::create(options);
  CheckOk(application, "diagnostics application");
  if (!application.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 640;
  window_options.native.height = 400;
  window_options.native.hidden = true;
  auto window = application->create_window(window_options);
  CheckOk(window, "diagnostics window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  wenyi::ui::Button button(page, "Diagnostics");
  CheckOk(window->commit(WY_COMMIT_FORCE), "diagnostics commit");

  Check(wenyi::client::Diagnostics::schema_version() == WY_DIAGNOSTICS_SCHEMA_VERSION,
        "diagnostics schema version");
  auto info = wenyi::client::Diagnostics::info_json();
  CheckOk(info, "diagnostics info json");
  Check(info.ok() && !info.value().empty(), "diagnostics info non-empty");
  auto tree = wenyi::client::Diagnostics::dump_tree(window->context());
  CheckOk(tree, "diagnostics dump tree");
  Check(tree.ok() && !tree.value().empty(), "diagnostics tree non-empty");
  wy_tree_dump_desc dump_desc = {};
  wy_tree_dump_desc_init(&dump_desc);
  dump_desc.flags = WY_TREE_DUMP_PRETTY | WY_TREE_DUMP_SUMMARY;
  auto tree_ex = wenyi::client::Diagnostics::dump_tree_ex(window->context(), dump_desc);
  CheckOk(tree_ex, "diagnostics dump tree ex");
  Check(tree_ex.ok() && tree_ex.value().find("\"mode\": \"summary\"") != std::string::npos &&
            tree_ex.value().find('\n') != std::string::npos,
        "diagnostics tree ex summary pretty");
  auto window_tree_ex = window->dump_tree_ex(dump_desc);
  CheckOk(window_tree_ex, "window dump tree ex");
  Check(window_tree_ex.ok() &&
            window_tree_ex.value().find("\"mode\": \"summary\"") != std::string::npos,
        "window dump tree ex summary");
  auto scene_snapshot =
      wenyi::client::Diagnostics::context_snapshot_json(window->context(), WY_DIAG_CORE_SCENE);
  CheckOk(scene_snapshot, "diagnostics core snapshot");
  Check(scene_snapshot.ok() && scene_snapshot.value().find("\"schema\"") != std::string::npos,
        "diagnostics core snapshot JSON");
  auto app_snapshot =
      wenyi::client::Diagnostics::app_snapshot_json(application->runtime(), WY_DIAG_RUNTIME_STORES);
  CheckOk(app_snapshot, "diagnostics app snapshot");
  auto strict_snapshot = wenyi::client::Diagnostics::app_snapshot_json_ex(
      application->runtime(), WY_DIAG_RUNTIME_STORES, WY_DIAG_SNAPSHOT_STRICT_REDACTION);
  CheckOk(strict_snapshot, "diagnostics strict snapshot");
  CheckOk(
      wenyi::client::Diagnostics::set_redaction_mode(window->context(), WY_DIAG_REDACTION_STRICT),
      "diagnostics set redaction");
  auto mode = wenyi::client::Diagnostics::get_redaction_mode(window->context());
  Check(mode.ok() && mode.value() == WY_DIAG_REDACTION_STRICT, "diagnostics redaction read");
  CheckOk(
      wenyi::client::Diagnostics::set_redaction_mode(window->context(), WY_DIAG_REDACTION_DEFAULT),
      "diagnostics restore redaction");

  auto image = wenyi::client::Diagnostics::capture(window->context());
  CheckOk(image, "diagnostics capture");
  if (image.ok()) {
    Check(image->valid(), "captured image valid");
    Check(image->width() == 640 && image->height() == 400, "captured image dimensions");
    Check(image->stride() >= image->width() * 4u, "captured image stride");
    Check(image->data() != nullptr, "captured image data");
    auto diff = wenyi::client::Diagnostics::image_diff_json(image.value(), image.value(), 0);
    CheckOk(diff, "diagnostics image diff");
    Check(diff.ok() && !diff.value().empty(), "diagnostics image diff JSON");
  }
  auto stack = wenyi::client::Diagnostics::stack_json(4);
  CheckOk(stack, "diagnostics stack json");
  auto error_context =
      wenyi::client::Diagnostics::error_context_json(window->context(), &application->runtime());
  CheckOk(error_context, "diagnostics error context json");
  auto wait =
      wenyi::client::Diagnostics::context_wait_for(window->context(), WY_DIAG_WAIT_SETTLED, 100);
  CheckOk(wait, "diagnostics context wait");
  auto app_wait = wenyi::client::Diagnostics::app_wait_for(application->runtime(),
                                                           WY_DIAG_WAIT_SETTLED, {}, 100);
  CheckOk(app_wait, "diagnostics app wait");
  auto command = wenyi::client::Diagnostics::app_debug_command_json(
      application->runtime(),
      "{\"schema\":\"wenyi.debug.command\",\"schema_version\":1,\"id\":1,"
      "\"command\":\"snapshot\",\"kind\":\"runtime\",\"category\":\"stores\"}");
  CheckOk(command, "diagnostics debug command");
  Check(command.ok() && command.value().find("\"ok\":true") != std::string::npos,
        "diagnostics debug command response");
}

void TestButtonPointerFeedback() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 640;
  app_options.height = 480;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "button feedback application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 640;
  window_options.native.height = 480;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "button feedback window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).gap(6.0f);
  wenyi::ui::Button button(page, "Click me");
  button.width(140.0f).height(38.0f);
  int activations = 0;
  CheckOk(
      button.on_activate([&activations](const wenyi::client::ComponentEvent&) { ++activations; }),
      "button feedback activation subscription");
  CheckOk(window->commit(WY_COMMIT_FORCE), "button feedback initial commit");
  Check(button.component().get_bool(WY_PROP_FOCUSABLE).value_or(false),
        "client button remains focusable after a11y label setup");

  const auto layout = button.layout();
  CheckOk(layout, "button feedback layout");
  if (!layout.ok()) {
    return;
  }
  const float cx = layout.value().x + layout.value().w * 0.5f;
  const float cy = layout.value().y + layout.value().h * 0.5f;
  auto computed = [&]() {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    const wy_status status = wy_component_query(
        window->context().native_handle(), button.handle(), WY_QUERY_COMPUTED_STYLE, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          if (item->data != nullptr && item->data_size >= sizeof(wy_style)) {
            *static_cast<wy_style*>(user) = *static_cast<const wy_style*>(item->data);
          }
          return WY_QUERY_STOP;
        },
        &style);
    Check(status == WY_OK, "button feedback computed style");
    return style;
  };
  auto pointer = [&](int32_t type, float x, float y, uint32_t pointer_button = 0) {
    Check(wy_context_inject_pointer(window->context().native_handle(), type, x, y,
                                    pointer_button) == WY_OK,
          "button feedback pointer injection");
  };

  pointer(WY_EVENT_POINTER_MOVE, cx, cy);
  wy_style style = computed();
  Check(style.background.r == 0xE4 && style.border_color.r == 0x76,
        "button hover uses hover style");

  pointer(WY_EVENT_POINTER_DOWN, cx, cy, 1);
  style = computed();
  Check(style.background.r == 0xD4 && style.border_color.r == 0x76,
        "button press shows pressed style instead of focus ring");
  Check(button.component().get_bool(WY_PROP_FOCUSED).value_or(false),
        "button click sets logical focus");
  pointer(WY_EVENT_POINTER_UP, cx, cy, 1);
  style = computed();
  Check(style.background.r == 0xE4 && style.border_color.r == 0x76,
        "button release returns to hover style");
  Check(activations == 1, "first button click activates");

  pointer(WY_EVENT_POINTER_DOWN, cx, cy, 1);
  style = computed();
  Check(style.background.r == 0xD4 && style.border_color.r == 0x76,
        "repeated button press shows pressed style");
  pointer(WY_EVENT_POINTER_UP, cx, cy, 1);
  Check(activations == 2, "repeated button click activates");

  pointer(WY_EVENT_POINTER_MOVE, 620.0f, 440.0f);
  style = computed();
  Check(style.background.r == 0xEF && style.border_color.r == 0x76,
        "pointer click does not leave a persistent focus border");
  Check(button.component().get_bool(WY_PROP_FOCUSED).value_or(false),
        "button keeps logical focus after pointer leave");

  button.focus(true);
  style = computed();
  Check(style.border_color.r == 0x00, "programmatic focus shows focus ring");
  pointer(WY_EVENT_POINTER_MOVE, cx, cy);
  pointer(WY_EVENT_POINTER_DOWN, cx, cy, 1);
  style = computed();
  Check(style.background.r == 0xD4 && style.border_color.r == 0x76,
        "clicking a focused button hides the focus ring while pressed");
  pointer(WY_EVENT_POINTER_UP, cx, cy, 1);
  Check(activations == 3, "focused button click activates");
  pointer(WY_EVENT_POINTER_MOVE, 620.0f, 440.0f);
  style = computed();
  Check(style.background.r == 0xEF && style.border_color.r == 0x76,
        "clicking a focused button clears the focus ring on leave");

  button.blur();
  Check(!button.component().get_bool(WY_PROP_FOCUSED).value_or(true), "button blur clears focus");
}

void TestVariantSizeStateContract() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 800;
  app_options.height = 600;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "variant application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 800;
  window_options.native.height = 600;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "variant window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  auto page = wenyi::ui::Column(root);

  auto state_style = [&](wenyi::ui::Element& element, uint32_t state, wy_style* out) {
    return wy_component_get_state_style(window->context().native_handle(), element.handle(), state,
                                        out) == WY_OK;
  };
  const wenyi::ui::ButtonVariant variants[] = {
      wenyi::ui::ButtonVariant::kSolid,
      wenyi::ui::ButtonVariant::kSoft,
      wenyi::ui::ButtonVariant::kOutline,
      wenyi::ui::ButtonVariant::kGhost,
  };
  wenyi::client::Color previous = wenyi::client::transparent();
  for (wenyi::ui::ButtonVariant variant : variants) {
    wenyi::ui::Button button(page, "Variant", variant);
    const auto style = button.component().get_style();
    CheckOk(style, "button variant style");
    if (style.ok()) {
      const wenyi::client::Color face =
          wenyi::client::Color::from_wy(style.value().wy().background);
      Check(face.a != 0 || variant == wenyi::ui::ButtonVariant::kGhost,
            "button variant has visible face unless ghost");
      if (variant != wenyi::ui::ButtonVariant::kSolid) {
        Check(face != previous, "button variants differ");
      }
      previous = face;
    }
    wy_style hover = {};
    wy_style hover_init = {};
    wy_style_init(&hover_init, sizeof(hover_init));
    hover = hover_init;
    Check(state_style(button, WY_STYLE_STATE_HOVER, &hover), "button variant hover style");
    Check(hover.background.r != 0 || hover.background.a != 0, "button hover style has color");
    wy_style pressed = {};
    wy_style_init(&pressed, sizeof(pressed));
    Check(state_style(button, WY_STYLE_STATE_PRESSED, &pressed), "button variant pressed style");
    wy_style focus = {};
    wy_style_init(&focus, sizeof(focus));
    Check(state_style(button, WY_STYLE_STATE_FOCUS, &focus), "button variant focus style");
    wy_style disabled = {};
    wy_style_init(&disabled, sizeof(disabled));
    Check(state_style(button, WY_STYLE_STATE_DISABLED, &disabled), "button variant disabled style");
  }
  wenyi::ui::Button small_button(page, "Small", wenyi::ui::ButtonVariant::kOutline,
                                 wenyi::ui::ControlSize::kSmall);
  wenyi::ui::Button medium_button(page, "Medium", wenyi::ui::ButtonVariant::kOutline,
                                  wenyi::ui::ControlSize::kMedium);
  wenyi::ui::Button large_button(page, "Large", wenyi::ui::ButtonVariant::kOutline,
                                 wenyi::ui::ControlSize::kLarge);
  const auto small_style = small_button.component().get_style();
  const auto medium_style = medium_button.component().get_style();
  const auto large_style = large_button.component().get_style();
  Check(small_style.ok() && medium_style.ok() && large_style.ok(), "button size styles");
  if (small_style.ok() && medium_style.ok() && large_style.ok()) {
    Check(small_style.value().wy().height.value < medium_style.value().wy().height.value &&
              medium_style.value().wy().height.value < large_style.value().wy().height.value,
          "button size heights increase");
  }
  wenyi::ui::Input input_small(page, "Small", wenyi::ui::ControlSize::kSmall);
  wenyi::ui::Input input_large(page, "Large", wenyi::ui::ControlSize::kLarge);
  const auto input_small_style = input_small.component().get_style();
  const auto input_large_style = input_large.component().get_style();
  Check(input_small_style.ok() && input_large_style.ok(), "input size styles");
  if (input_small_style.ok() && input_large_style.ok()) {
    Check(input_small_style.value().wy().height.value < input_large_style.value().wy().height.value,
          "input size heights increase");
  }
  wy_style input_focus = {};
  wy_style_init(&input_focus, sizeof(input_focus));
  Check(state_style(input_small, WY_STYLE_STATE_FOCUS, &input_focus), "input focus state style");
  wy_style input_disabled = {};
  wy_style_init(&input_disabled, sizeof(input_disabled));
  Check(state_style(input_small, WY_STYLE_STATE_DISABLED, &input_disabled),
        "input disabled state style");

  wenyi::ui::TextArea text_area_small(page, "Small", wenyi::ui::ControlSize::kSmall);
  wenyi::ui::TextArea text_area_large(page, "Large", wenyi::ui::ControlSize::kLarge);
  const auto area_small_style = text_area_small.component().get_style();
  const auto area_large_style = text_area_large.component().get_style();
  Check(area_small_style.ok() && area_large_style.ok(), "text area size styles");
  if (area_small_style.ok() && area_large_style.ok()) {
    Check(area_small_style.value().wy().height.value < area_large_style.value().wy().height.value,
          "text area size heights increase");
  }
  wy_style area_focus = {};
  wy_style_init(&area_focus, sizeof(area_focus));
  Check(state_style(text_area_small, WY_STYLE_STATE_FOCUS, &area_focus),
        "text area focus state style");

  wenyi::ui::IconButton icon(page, "*");
  Check(icon.glyph() == "*", "icon button glyph retained");
  icon.variant(wenyi::ui::ButtonVariant::kSolid).size(wenyi::ui::ControlSize::kLarge);
  Check(icon.control_size() == wenyi::ui::ControlSize::kLarge && icon.diameter() > 36.0f,
        "icon button size variant");
  wy_style icon_hover = {};
  wy_style_init(&icon_hover, sizeof(icon_hover));
  Check(state_style(icon, WY_STYLE_STATE_HOVER, &icon_hover), "icon button hover state style");
  wy_style icon_disabled = {};
  wy_style_init(&icon_disabled, sizeof(icon_disabled));
  Check(state_style(icon, WY_STYLE_STATE_DISABLED, &icon_disabled),
        "icon button disabled state style");

  wenyi::ui::Checkbox checkbox_small(page, "Small", false, wenyi::ui::ControlSize::kSmall);
  wenyi::ui::Checkbox checkbox_large(page, "Large", false, wenyi::ui::ControlSize::kLarge);
  const auto checkbox_small_text = checkbox_small.component().get_text_style();
  const auto checkbox_large_text = checkbox_large.component().get_text_style();
  Check(checkbox_small_text.ok() && checkbox_large_text.ok(), "checkbox size text styles");
  if (checkbox_small_text.ok() && checkbox_large_text.ok()) {
    Check(checkbox_small_text.value().wy().size < checkbox_large_text.value().wy().size,
          "checkbox size text sizes increase");
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "variant final commit");
  Check(window->ui().ok(), "variant ui ok");
}

void TestIconButtonNativeIcon() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 220;
  app_options.height = 160;
  app_options.headless = true;
  app_options.renderer = WY_RENDERER_SOFTWARE;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "icon button native application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 220;
  window_options.native.height = 160;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "icon button native window");
  if (!window.ok()) {
    return;
  }
  wy_context* ctx = window->context().native_handle();
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f)
      .height_percent(100.0f)
      .align_items(wenyi::client::Align::kCenter)
      .justify_content(wenyi::client::Justify::kCenter);

  wenyi::ui::IconButton icon(page, "+", 40.0f);
  Check(icon.glyph() == "+", "icon button client glyph retained");
  int activations = 0;
  CheckOk(icon.on_activate([&activations](const wenyi::client::ComponentEvent&) { ++activations; }),
          "icon button activation subscription");
  CheckOk(icon.activate(), "icon button glyph fallback activate");
  Check(activations == 1, "icon button glyph fallback activation delivered");

  const uint8_t texels[4 * 2 * 4] = {
      0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255,
      0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255,
  };
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = texels;
  texture_desc.width = 4;
  texture_desc.height = 2;
  texture_desc.stride = 16;
  texture_desc.format = WY_TEXTURE_RGBA8_UNORM;
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  Check(texture != 0, "icon button native texture created");
  if (texture == 0) {
    return;
  }

  icon.icon(texture);
  const auto icon_handle = icon.component().get_handle(WY_PROP_ICON);
  CheckOk(icon_handle, "icon button native icon handle getter");
  if (icon_handle.ok()) {
    Check(icon_handle.value() == texture, "icon button native icon handle stored");
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "icon button native icon commit");

  auto layout = icon.layout();
  CheckOk(layout, "icon button native icon layout");
  auto tree_has_hidden_text = [](const std::string& json) {
    const std::string needle = "\"kind\":\"text\"";
    size_t position = json.find(needle);
    while (position != std::string::npos) {
      const size_t next = json.find("\"kind\":", position + needle.size());
      const std::string_view chunk(json.data() + position,
                                   (next == std::string::npos ? json.size() : next) - position);
      if (chunk.find("\"display\":3") != std::string_view::npos) {
        return true;
      }
      position = next;
    }
    return false;
  };
  auto dump = window->dump_tree();
  CheckOk(dump, "icon button native icon tree dump");
  if (dump.ok()) {
    Check(dump.value().find("\"kind\":\"image\"") != std::string::npos,
          "icon button tree contains native image node");
    Check(dump.value().find("\"text\":\"+\"") != std::string::npos,
          "icon button tree keeps client glyph text fallback");
    Check(tree_has_hidden_text(dump.value()),
          "icon button hides client glyph text while native icon paints");
  }

  auto pixel_capture = [&](bool* ok_out) -> std::vector<uint8_t> {
    *ok_out = false;
    wy_image* image = nullptr;
    if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
      return {};
    }
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    std::vector<uint8_t> copy;
    if (pixels != nullptr && width == 220 && height == 160 && stride >= width * 4) {
      copy.assign(pixels, pixels + static_cast<size_t>(stride) * height);
      *ok_out = true;
    }
    wy_image_release(image);
    return copy;
  };

  bool capture_ok = false;
  std::vector<uint8_t> pixels = pixel_capture(&capture_ok);
  Check(capture_ok, "icon button native icon capture");
  if (capture_ok && layout.ok()) {
    const int cx = static_cast<int>(std::lround(layout.value().x + layout.value().w * 0.5f));
    const int cy = static_cast<int>(std::lround(layout.value().y + layout.value().h * 0.5f));
    auto pixel = [&](int x, int y) {
      return pixels.data() + static_cast<size_t>(y) * 220u * 4u + static_cast<size_t>(x) * 4u;
    };
    const uint8_t* center = pixel(cx, cy);
    Check(center[1] > 200 && center[0] < 40 && center[2] < 40,
          "client icon texture paints natively");
    const uint8_t* face = pixel(cx + 13, cy);
    Check(face[0] > 220 && face[1] > 220 && face[2] > 220,
          "client icon button face surrounds native texture");
  }

  CheckOk(icon.activate(), "icon button native icon activate");
  Check(activations == 2, "icon button native icon activation delivered");

  wy_a11y_info a11y = {};
  a11y.struct_size = sizeof(a11y);
  Check(wy_component_get_a11y(ctx, icon.handle(), &a11y) == WY_OK,
        "icon button a11y metadata query");
  Check(a11y.role == WY_A11Y_ROLE_BUTTON && a11y.name != nullptr && std::string(a11y.name) == "+",
        "icon button keeps accessible name with native texture");

  icon.variant(wenyi::ui::ButtonVariant::kSolid).size(wenyi::ui::ControlSize::kLarge);
  Check(icon.variant() == wenyi::ui::ButtonVariant::kSolid &&
            icon.control_size() == wenyi::ui::ControlSize::kLarge && icon.diameter() > 40.0f,
        "icon button variant and size after native icon");
  CheckOk(window->commit(WY_COMMIT_FORCE), "icon button variant commit");
  layout = icon.layout();
  pixels = pixel_capture(&capture_ok);
  Check(capture_ok && layout.ok(), "icon button variant capture");
  if (capture_ok && layout.ok()) {
    const int cx = static_cast<int>(std::lround(layout.value().x + layout.value().w * 0.5f));
    const int cy = static_cast<int>(std::lround(layout.value().y + layout.value().h * 0.5f));
    auto pixel = [&](int x, int y) {
      return pixels.data() + static_cast<size_t>(y) * 220u * 4u + static_cast<size_t>(x) * 4u;
    };
    const uint8_t* center = pixel(cx, cy);
    Check(center[1] > 200 && center[0] < 40 && center[2] < 40,
          "native texture icon survives variant and size change");
    const uint8_t* face = pixel(cx + 14, cy);
    Check(face[0] < 80 && face[1] < 80 && face[2] < 80,
          "solid variant paints native icon button background");
  }

  icon.glyph("*");
  Check(icon.glyph() == "*", "icon button glyph setter after native icon");
  const auto cleared_handle = icon.component().get_handle(WY_PROP_ICON);
  CheckOk(cleared_handle, "icon button glyph clears native handle getter");
  if (cleared_handle.ok()) {
    Check(cleared_handle.value() == 0, "icon button glyph clears native icon handle");
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "icon button glyph fallback commit");
  layout = icon.layout();
  pixels = pixel_capture(&capture_ok);
  Check(capture_ok && layout.ok(), "icon button glyph fallback capture");
  if (capture_ok && layout.ok()) {
    const int cx = static_cast<int>(std::lround(layout.value().x + layout.value().w * 0.5f));
    const int cy = static_cast<int>(std::lround(layout.value().y + layout.value().h * 0.5f));
    const uint8_t* center =
        pixels.data() + static_cast<size_t>(cy) * 220u * 4u + static_cast<size_t>(cx) * 4u;
    Check(!(center[1] > 200 && center[0] < 40 && center[2] < 40),
          "glyph fallback clears native texture paint");
  }
  auto fallback_dump = window->dump_tree();
  CheckOk(fallback_dump, "icon button glyph fallback tree dump");
  if (fallback_dump.ok()) {
    Check(fallback_dump.value().find("\"text\":\"*\"") != std::string::npos,
          "icon button glyph fallback updates client text");
    Check(!tree_has_hidden_text(fallback_dump.value()),
          "icon button shows client glyph text when no native icon is active");
  }

  icon.icon(0xdeadbeefu);
  const auto invalid_handle = icon.component().get_handle(WY_PROP_ICON);
  CheckOk(invalid_handle, "icon button invalid native handle getter");
  if (invalid_handle.ok()) {
    Check(invalid_handle.value() == 0, "invalid native icon handle preserves glyph fallback");
  }
  icon.icon(texture);
  icon.icon(0);
  CheckOk(window->commit(WY_COMMIT_FORCE), "icon button icon clear commit");
  const auto zero_handle = icon.component().get_handle(WY_PROP_ICON);
  CheckOk(zero_handle, "icon button zero native handle getter");
  if (zero_handle.ok()) {
    Check(zero_handle.value() == 0, "icon button zero handle restores glyph fallback");
  }

  wy_texture_release(ctx, texture);
}

void RunIconButtonGlyphPointerScenario(float content_scale, const char* tag) {
  const auto label = [tag](const char* suffix) {
    return std::string("icon glyph pointer ") + tag + " " + suffix;
  };
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 320;
  app_options.height = 240;
  app_options.headless = true;
  app_options.renderer = WY_RENDERER_SOFTWARE;
  app_options.content_scale = content_scale;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, label("application").c_str());
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 320;
  window_options.native.height = 240;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, label("window").c_str());
  if (!window.ok()) {
    return;
  }
  wy_context* ctx = window->context().native_handle();
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f)
      .height_percent(100.0f)
      .align_items(wenyi::client::Align::kCenter)
      .justify_content(wenyi::client::Justify::kCenter);
  wenyi::ui::IconButton icon(page, "+", 40.0f);
  int activations = 0;
  CheckOk(icon.on_activate([&activations](const wenyi::client::ComponentEvent&) { ++activations; }),
          label("activation subscription").c_str());
  CheckOk(window->commit(WY_COMMIT_FORCE), label("initial commit").c_str());
  const auto layout = icon.layout();
  CheckOk(layout, label("layout").c_str());
  if (!layout.ok()) {
    return;
  }
  const float cx = layout.value().x + layout.value().w * 0.5f;
  const float cy = layout.value().y + layout.value().h * 0.5f;
  const float outside_x = layout.value().x + layout.value().w + 12.0f;
  const float outside_y = layout.value().y + layout.value().h + 12.0f;
  const wy_node hit = wy_context_hit_test(ctx, cx, cy);
  Check(hit != 0 && hit != static_cast<wy_node>(icon.handle()),
        label("center hits glyph child instead of button").c_str());
  auto pointer = [&](int32_t type, float x, float y, uint32_t button = 0) {
    Check(wy_context_inject_pointer(ctx, type, x, y, button) == WY_OK,
          label("pointer injection").c_str());
  };
  auto property = [&](uint32_t prop) { return icon.component().get_bool(prop).value_or(false); };
  auto computed_background = [&]() -> uint8_t {
    wy_style style = {};
    wy_style_init(&style, sizeof(style));
    const wy_status status = wy_component_query(
        ctx, icon.handle(), WY_QUERY_COMPUTED_STYLE, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          if (item != nullptr && item->data != nullptr && item->data_size >= sizeof(wy_style)) {
            *static_cast<wy_style*>(user) = *static_cast<const wy_style*>(item->data);
          }
          return WY_QUERY_STOP;
        },
        &style);
    Check(status == WY_OK, label("computed style query").c_str());
    return style.background.r;
  };
  Check(computed_background() == 0xEF && !property(WY_PROP_HOVERED) && !property(WY_PROP_PRESSED) &&
            !property(WY_PROP_FOCUSED),
        label("initial state").c_str());

  pointer(WY_EVENT_POINTER_MOVE, cx, cy);
  Check(property(WY_PROP_HOVERED) && computed_background() == 0xE4,
        label("glyph center hover").c_str());
  pointer(WY_EVENT_POINTER_DOWN, cx, cy, 1);
  Check(property(WY_PROP_PRESSED) && property(WY_PROP_FOCUSED) && activations == 0 &&
            computed_background() == 0xD4,
        label("glyph center press and focus").c_str());
  pointer(WY_EVENT_POINTER_MOVE, outside_x, outside_y, 1);
  pointer(WY_EVENT_POINTER_UP, outside_x, outside_y, 1);
  Check(activations == 0 && !property(WY_PROP_PRESSED) && !property(WY_PROP_HOVERED),
        label("press released outside does not activate").c_str());

  pointer(WY_EVENT_POINTER_MOVE, cx, cy);
  pointer(WY_EVENT_POINTER_DOWN, cx, cy, 1);
  pointer(WY_EVENT_POINTER_UP, cx, cy, 1);
  Check(activations == 1 && !property(WY_PROP_PRESSED) && property(WY_PROP_HOVERED) &&
            computed_background() == 0xE4,
        label("glyph center click activates").c_str());
  pointer(WY_EVENT_POINTER_MOVE, outside_x, outside_y);
  Check(!property(WY_PROP_HOVERED) && computed_background() == 0xEF,
        label("pointer leave clears hover").c_str());

  Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0) == WY_OK,
        label("focused key injection").c_str());
  Check(activations == 2, label("focused glyph button activates from keyboard").c_str());

  icon.enabled(false);
  CheckOk(window->commit(WY_COMMIT_FORCE), label("disabled commit").c_str());
  Check(icon.disabled(), label("disabled state").c_str());
  pointer(WY_EVENT_POINTER_MOVE, cx, cy);
  pointer(WY_EVENT_POINTER_DOWN, cx, cy, 1);
  pointer(WY_EVENT_POINTER_UP, cx, cy, 1);
  Check(activations == 2 && !property(WY_PROP_PRESSED) && !property(WY_PROP_HOVERED),
        label("disabled glyph center ignores pointer").c_str());
  icon.enabled(true);
  CheckOk(window->commit(WY_COMMIT_FORCE), label("re-enabled commit").c_str());

  const float face_x = layout.value().x + 3.0f;
  const float face_y = layout.value().y + 3.0f;
  pointer(WY_EVENT_POINTER_MOVE, cx, cy);
  pointer(WY_EVENT_POINTER_DOWN, cx, cy, 1);
  pointer(WY_EVENT_POINTER_MOVE, face_x, face_y, 1);
  pointer(WY_EVENT_POINTER_UP, face_x, face_y, 1);
  Check(activations == 3, label("glyph press released on face activates").c_str());
  pointer(WY_EVENT_POINTER_MOVE, outside_x, outside_y);
  Check(window->ui().ok(), label("ui ok").c_str());
}

void TestIconButtonGlyphPointerActivation() {
  RunIconButtonGlyphPointerScenario(1.0f, "1x");
  RunIconButtonGlyphPointerScenario(1.5f, "1.5x");
}

void TestProgressExplicitExtents() {
  wenyi::ui::ApplicationOptions options;
  options.width = 360;
  options.height = 240;
  options.headless = true;
  options.renderer = WY_RENDERER_SOFTWARE;
  auto app = wenyi::ui::Application::create(options);
  CheckOk(app, "progress extents application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 360;
  window_options.native.height = 240;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "progress extents window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  wenyi::ui::Container page(root);
  page.width_percent(100.0f).height_percent(100.0f);
  wenyi::ui::Container host(page);
  host.absolute().left(20.0f).top(20.0f).width(300.0f).height(160.0f);
  wenyi::ui::ProgressBar horizontal(host, 0.5);
  horizontal.absolute().left(10.0f).top(10.0f).width(180.0f).height(10.0f);
  wenyi::ui::ProgressBar vertical(host, 0.5);
  vertical.vertical(true).width(14.0f).height(120.0f);
  vertical.absolute().left(220.0f).top(10.0f);
  CheckOk(window->commit(WY_COMMIT_FORCE), "progress extents commit");

  const auto horizontal_rect = horizontal.layout();
  CheckOk(horizontal_rect, "horizontal progress extents layout");
  if (horizontal_rect.ok()) {
    Check(std::fabs(horizontal_rect.value().x - 30.0f) <= 0.05f &&
              std::fabs(horizontal_rect.value().y - 30.0f) <= 0.05f &&
              std::fabs(horizontal_rect.value().w - 180.0f) <= 0.05f &&
              std::fabs(horizontal_rect.value().h - 10.0f) <= 0.05f,
          "horizontal progress keeps explicit extents");
  }
  const auto vertical_rect = vertical.layout();
  CheckOk(vertical_rect, "vertical progress extents layout");
  if (vertical_rect.ok()) {
    Check(std::fabs(vertical_rect.value().x - 240.0f) <= 0.05f &&
              std::fabs(vertical_rect.value().y - 30.0f) <= 0.05f &&
              std::fabs(vertical_rect.value().w - 14.0f) <= 0.05f &&
              std::fabs(vertical_rect.value().h - 120.0f) <= 0.05f,
          "vertical progress keeps explicit extents");
  }
  Check(window->ui().ok(), "progress extents ui ok");
}

void TestTextAreaEditingAndModalDefaults() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 520;
  app_options.height = 420;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "editing application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 520;
  window_options.native.height = 420;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "editing window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f);
  wy_context* ctx = window->context().native_handle();
  auto query_rect = [&](wenyi::ui::Element& element, uint32_t query) {
    wy_rect rect = {};
    Check(wy_component_query(
              ctx, element.handle(), query, nullptr, 0,
              [](void* user, const wy_query_item* item) -> wy_status {
                *static_cast<wy_rect*>(user) = item->value.rect;
                return WY_QUERY_STOP;
              },
              &rect) == WY_OK,
          "client query rect");
    return rect;
  };
  auto query_i64 = [&](wenyi::ui::Element& element, uint32_t query) {
    int64_t value = 0;
    Check(wy_component_query(
              ctx, element.handle(), query, nullptr, 0,
              [](void* user, const wy_query_item* item) -> wy_status {
                *static_cast<int64_t*>(user) = item->value.kind == WY_VALUE_U64
                                                   ? static_cast<int64_t>(item->value.u64)
                                                   : item->value.i64;
                return WY_QUERY_STOP;
              },
              &value) == WY_OK,
          "client query i64");
    return value;
  };

  wenyi::ui::TextArea area(page, "Notes");
  area.absolute().left(20.0f).top(20.0f).width(260.0f);
  area.focus(true);
  Check(wy_context_inject_text(ctx, "ab", 2) == WY_OK, "text area inject text");
  Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0) == WY_OK,
        "text area inject enter");
  CheckOk(window->commit(WY_COMMIT_FORCE), "text area enter commit");
  auto value = area.value();
  Check(value.ok() && value.value() == "ab\n", "text area Enter inserts newline");
  Check(area.caret() == 3 && area.selection_start() == 3 && area.selection_end() == 3,
        "text area Enter caret and selection");
  Check(query_i64(area, WY_QUERY_LINE_COUNT) == 2, "text area Enter line count");
  const wy_rect area_rect = query_rect(area, WY_QUERY_LAYOUT);
  const wy_rect caret_rect = query_rect(area, WY_QUERY_CARET_RECT);
  Check(caret_rect.y >= area_rect.y && caret_rect.y <= area_rect.y + area_rect.h &&
            caret_rect.y + caret_rect.h <= area_rect.y + area_rect.h + 1.0f,
        "text area Enter caret stays inside field");
  Check(wy_context_inject_text(ctx, "cd", 2) == WY_OK, "text area inject second line");
  value = area.value();
  Check(value.ok() && value.value() == "ab\ncd", "text area second line text");

  // Selection replacement and undo/redo round-trip.
  area.value("hello");
  CheckOk(area.component().invoke_i64(WY_ACTION_SET_CARET, 1), "text area caret setup");
  CheckOk(area.component().invoke_i64(WY_ACTION_SET_CARET, 4), "text area selection end setup");
  wy_value selection[2] = {wy_value_i64(1), wy_value_i64(4)};
  CheckOk(area.component().invoke(WY_ACTION_SET_SELECTION, selection, 2),
          "text area selection setup");
  Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0) == WY_OK,
        "text area replace selection enter");
  value = area.value();
  Check(value.ok() && value.value() == "h\no" && area.caret() == 2,
        "text area Enter replaces selection");
  area.undo();
  value = area.value();
  Check(value.ok() && value.value() == "hello", "text area undo restores text");
  area.redo();
  value = area.value();
  Check(value.ok() && value.value() == "h\no", "text area redo restores newline");

  // Read-only, max-length, and CRLF normalization for multiline TextArea.
  area.value("keep");
  area.read_only(true);
  area.focus(true);
  Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0) == WY_OK,
        "text area read-only enter");
  value = area.value();
  Check(value.ok() && value.value() == "keep", "text area read-only ignores Enter");
  area.read_only(false);
  area.value("123");
  area.max_length(3);
  CheckOk(area.component().invoke_i64(WY_ACTION_SET_CARET, 3), "text area max caret");
  Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0) == WY_OK,
        "text area max length enter");
  value = area.value();
  Check(value.ok() && value.value() == "123", "text area max length blocks newline");
  area.max_length(0);
  area.value("");
  CheckOk(area.component().invoke_i64(WY_ACTION_SET_CARET, 0), "text area clear caret");
  Check(wy_context_inject_text(ctx, "a\rb\r\nc", 6) == WY_OK, "text area CR input");
  value = area.value();
  Check(value.ok() && value.value() == "a\nb\nc", "text area normalizes CR and CRLF");

  // Single-line Input ignores Enter and line-break text input.
  wenyi::ui::Input input(page, "Input");
  input.absolute().left(20.0f).top(140.0f).width(260.0f);
  input.value("ab");
  input.focus(true);
  CheckOk(input.component().invoke_i64(WY_ACTION_SET_CARET, 2), "input caret end");
  Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0) == WY_OK,
        "input enter ignored");
  auto input_value = input.value();
  Check(input_value.ok() && input_value.value() == "ab", "single-line Input ignores Enter");
  Check(wy_context_inject_text(ctx, "\r", 1) == WY_OK, "input CR ignored");
  input_value = input.value();
  Check(input_value.ok() && input_value.value() == "ab", "single-line Input strips CR");
  Check(wy_context_inject_text(ctx, "c\r\n", 3) == WY_OK, "input text normalization");
  input_value = input.value();
  Check(input_value.ok() && input_value.value() == "abc", "single-line Input strips CRLF");

  // Modal default placement is centered in the window viewport even through a
  // nested parent, updates on resize, and preserves explicit overrides.
  auto nested = std::make_unique<wenyi::ui::Container>(page);
  nested->absolute().left(40.0f).top(50.0f).width(200.0f).height(120.0f);
  auto modal = std::make_unique<wenyi::ui::Modal>(*nested, "Confirm", "Continue?");
  modal->open(true);
  CheckOk(window->commit(WY_COMMIT_FORCE), "modal centered commit");
  auto modal_rect = modal->layout();
  CheckOk(modal_rect, "modal centered layout");
  if (modal_rect.ok()) {
    Check(std::fabs(modal_rect.value().x - 50.0f) < 0.05f &&
              std::fabs(modal_rect.value().y - ((420.0f - modal_rect.value().h) * 0.5f)) < 0.05f,
          "modal centers in window viewport through nested parent");
  }
  Check(wy_context_resize(ctx, 800, 600, 800, 600, 1.0f) == WY_OK, "modal resize");
  CheckOk(window->commit(WY_COMMIT_FORCE), "modal resized commit");
  modal_rect = modal->layout();
  CheckOk(modal_rect, "modal resized layout");
  if (modal_rect.ok()) {
    Check(std::fabs(modal_rect.value().x - ((800.0f - modal_rect.value().w) * 0.5f)) < 0.05f &&
              std::fabs(modal_rect.value().y - ((600.0f - modal_rect.value().h) * 0.5f)) < 0.05f,
          "modal centers after window resize");
  }
  auto fixed = std::make_unique<wenyi::ui::Modal>(page, "Fixed", "Explicit");
  fixed->absolute().left(20.0f).top(160.0f);
  fixed->open(true);
  CheckOk(window->commit(WY_COMMIT_FORCE), "fixed modal commit");
  auto fixed_rect = fixed->layout();
  CheckOk(fixed_rect, "fixed modal layout");
  if (fixed_rect.ok()) {
    Check(std::fabs(fixed_rect.value().x - 20.0f) < 0.05f &&
              std::fabs(fixed_rect.value().y - 160.0f) < 0.05f,
          "explicit modal left/top override preserved");
  }
  auto notification = std::make_unique<wenyi::ui::Notification>(page, "Saved");
  notification->show();
  auto tooltip = std::make_unique<wenyi::ui::Tooltip>(page, "Hint");
  tooltip->show();
  CheckOk(window->commit(WY_COMMIT_FORCE), "overlay distinct commit");
  auto notification_rect = notification->layout();
  auto tooltip_rect = tooltip->layout();
  CheckOk(notification_rect, "notification layout");
  CheckOk(tooltip_rect, "tooltip layout");
  // Placement is owned by core; only verify functional bounds here so core
  // placement work is not duplicated or over-constrained in the client tests.
  if (notification_rect.ok()) {
    const wy_rect rect = notification_rect.value();
    Check(rect.w > 0.0f && rect.h > 0.0f && rect.x >= -0.05f && rect.y >= -0.05f &&
              rect.x + rect.w <= 800.05f && rect.y + rect.h <= 600.05f,
          "notification layout is non-empty and inside the viewport");
  }
  if (tooltip_rect.ok()) {
    const wy_rect rect = tooltip_rect.value();
    Check(rect.w > 0.0f && rect.h > 0.0f && rect.x >= -0.05f && rect.y >= -0.05f &&
              rect.x + rect.w <= 800.05f && rect.y + rect.h <= 600.05f,
          "tooltip layout is non-empty and inside the viewport");
  }
  Check(window->ui().ok(), "editing/modal ui ok");
}

void TestScrollbarAndNestedWheelContainment() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 720;
  app_options.height = 640;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "containment application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 720;
  window_options.native.height = 640;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "containment window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  wy_context* ctx = window->context().native_handle();
  std::vector<std::unique_ptr<wenyi::ui::Text>> owned_text_rows;
  wenyi::ui::ScrollView outer(root, 560.0f);
  outer.viewport().width(620.0f).height(560.0f);
  auto& content = outer.content();
  content.gap(6.0f).padding(4.0f);

  auto area = std::make_unique<wenyi::ui::TextArea>(content, "Inner area");
  area->width(360.0f).height(90.0f);
  area->value(
      "line a\nline b\nline c\nline d\nline e\nline f\nline g\nline h\nline i\nline j\nline k\n"
      "line l\nline m\nline n\nline o\nline p\nline q\nline r\nline s\nline t");
  auto list = std::make_unique<wenyi::ui::List>(content, 80.0f, 24.0f);
  list->width(360.0f);
  for (int index = 0; index < 20; ++index) {
    list->append_item("row " + std::to_string(index));
  }
  auto virtual_list = std::make_unique<wenyi::ui::List>(content, 80.0f, 24.0f);
  virtual_list->width(360.0f);
  auto model = std::make_shared<TestListModel>();
  virtual_list->data_source(model);
  auto scroll_area = std::make_unique<wenyi::ui::ScrollArea>(content, 80.0f);
  scroll_area->width(360.0f);
  for (int index = 0; index < 12; ++index) {
    auto row = std::make_unique<wenyi::ui::Text>(*scroll_area, "area row " + std::to_string(index));
    row->height(24.0f);
    owned_text_rows.push_back(std::move(row));
  }
  auto inner_scroll = std::make_unique<wenyi::ui::ScrollView>(content, 80.0f);
  inner_scroll->viewport().width(360.0f).height(80.0f);
  for (int index = 0; index < 12; ++index) {
    auto row = std::make_unique<wenyi::ui::Text>(inner_scroll->content(),
                                                 "inner row " + std::to_string(index));
    row->height(24.0f);
    owned_text_rows.push_back(std::move(row));
  }
  for (int index = 0; index < 20; ++index) {
    auto filler =
        std::make_unique<wenyi::ui::Text>(content, "outer filler " + std::to_string(index));
    filler->height(24.0f);
    owned_text_rows.push_back(std::move(filler));
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "containment layout commit");
  outer.sync();
  inner_scroll->sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "containment synced commit");
  outer.sync();
  inner_scroll->sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "containment final layout commit");
  outer.sync();
  auto wheel_at = [&](wenyi::ui::Element& element) {
    const auto rect = element.layout();
    CheckOk(rect, "containment inner layout");
    if (!rect.ok()) {
      return;
    }
    const float x = rect.value().x + rect.value().w * 0.5f;
    const float y = rect.value().y + rect.value().h * 0.5f;
    Check(wy_context_inject_wheel(ctx, x, y, 0.0f, 48.0f, 0) == WY_OK, "containment wheel inject");
    CheckOk(window->commit(WY_COMMIT_FORCE), "containment wheel commit");
    outer.sync();
    inner_scroll->sync();
  };

  // Background wheel scrolls the outer page.
  outer.scroll_to(0.0f);
  window->commit(WY_COMMIT_FORCE);
  outer.sync();
  Check(wy_context_inject_wheel(ctx, 600.0f, 40.0f, 0.0f, 48.0f, 0) == WY_OK,
        "outer background wheel");
  CheckOk(window->commit(WY_COMMIT_FORCE), "outer background wheel commit");
  outer.sync();
  Check(outer.offset() > 0.0f, "outer page scrolls over background");
  Check(window->ui().ok(), "containment ui ok");

  // Each nested native/client scrollable consumes wheel without scrolling outer.
  wenyi::ui::Element* inners[] = {area.get(), list.get(), virtual_list.get(), scroll_area.get(),
                                  &inner_scroll->viewport()};
  const char* labels[] = {"TextArea", "List", "VirtualList/ListModel", "ScrollArea", "ScrollView"};
  for (size_t index = 0; index < std::size(inners); ++index) {
    outer.scroll_to(0.0f);
    outer.sync();
    CheckOk(window->commit(WY_COMMIT_FORCE), "containment reset commit");
    outer.sync();
    if (index == 1) {
      list->scroll_to(0.0);
    } else if (index == 2) {
      virtual_list->scroll_to(0.0);
    } else if (index == 3) {
      scroll_area->scroll_to(0.0);
    } else if (index == 4) {
      inner_scroll->scroll_to(0.0f);
      inner_scroll->sync();
    }
    CheckOk(window->commit(WY_COMMIT_FORCE), "containment inner reset commit");
    if (index == 4) {
      inner_scroll->sync();
    }
    outer.scroll_to(0.0f);
    outer.sync();
    CheckOk(window->commit(WY_COMMIT_FORCE), "containment outer reset commit");
    wheel_at(*inners[index]);
    Check(std::fabs(outer.offset()) < 0.01f,
          (std::string(labels[index]) + " wheel stays contained in inner control").c_str());
    if (index == 1) {
      Check(list->offset() > 0.0, "List wheel scrolls list");
    } else if (index == 2) {
      Check(virtual_list->offset() > 0.0, "provider List wheel scrolls virtual list");
    } else if (index == 3) {
      Check(scroll_area->offset() > 0.0, "ScrollArea wheel scrolls area");
    } else if (index == 4) {
      Check(inner_scroll->offset() > 0.0f, "inner ScrollView wheel scrolls");
    }
    // Boundary wheel stays consumed by the overflowing inner control.
    if (index == 1) {
      list->scroll_to(100000.0);
      window->commit(WY_COMMIT_FORCE);
      wheel_at(*inners[index]);
      Check(std::fabs(outer.offset()) < 0.01f, "List boundary wheel contained");
    } else if (index == 3) {
      scroll_area->scroll_to(100000.0);
      window->commit(WY_COMMIT_FORCE);
      outer.sync();
      wheel_at(*inners[index]);
      Check(std::fabs(outer.offset()) < 0.01f, "ScrollArea boundary wheel contained");
    } else if (index == 4) {
      inner_scroll->scroll_to(100000.0f);
      inner_scroll->sync();
      window->commit(WY_COMMIT_FORCE);
      outer.sync();
      wheel_at(*inners[index]);
      Check(std::fabs(outer.offset()) < 0.01f, "ScrollView boundary wheel contained");
    }
  }
  Check(window->ui().ok(), "containment wheel ui ok");
}

void TestClientScrollbarStyleDefaults() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 520;
  app_options.height = 420;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "scrollbar defaults application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 520;
  window_options.native.height = 420;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "scrollbar defaults window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f);

  wenyi::ui::ScrollView view(page, 120.0f);
  view.viewport().width(300.0f).height(120.0f);
  for (int index = 0; index < 3; ++index) {
    wenyi::ui::Text(view.content(), "short row " + std::to_string(index)).height(20.0f);
  }
  const wy_style& track_style = view.track().style().wy();
  const wy_style& thumb_style = view.thumb().style().wy();
  Check(track_style.background.a == 0, "scroll view track is transparent");
  Check(track_style.width.kind == WY_LENGTH_PX && std::fabs(track_style.width.value - 4.0f) < 0.01f,
        "scroll view track is 4px wide");
  Check(thumb_style.background.r == 0x9E && thumb_style.background.g == 0x9E &&
            thumb_style.background.b == 0x9E && thumb_style.background.a == 0xFF,
        "scroll view thumb uses the Chrome gray");
  Check(thumb_style.width.kind == WY_LENGTH_PX && std::fabs(thumb_style.width.value - 4.0f) < 0.01f,
        "scroll view thumb is 4px wide");
  Check(thumb_style.border_radius[0] == 2.0f && thumb_style.border_radius[1] == 2.0f &&
            thumb_style.border_radius[2] == 2.0f && thumb_style.border_radius[3] == 2.0f,
        "scroll view thumb is a pill with radius 2");
  Check(!view.track().is_visible() && !view.thumb().is_visible(),
        "scroll view hides scrollbar before overflow");
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll view underflow commit");
  view.sync();
  Check(view.maximum() <= 0.01f, "scroll view underflow has no range");
  Check(!view.track().is_visible() && !view.thumb().is_visible(),
        "scroll view keeps scrollbar hidden without overflow");

  for (int index = 0; index < 40; ++index) {
    wenyi::ui::Text(view.content(), "tall row " + std::to_string(index)).height(80.0f);
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll view overflow layout");
  view.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll view overflow style commit");
  view.sync();
  Check(view.maximum() > 2000.0f, "scroll view tall overflow range");
  Check(view.track().is_visible() && view.thumb().is_visible(),
        "scroll view shows scrollbar on overflow");
  const auto viewport_rect = view.viewport().layout();
  const auto track_rect = view.track().layout();
  const auto thumb_rect = view.thumb().layout();
  Check(viewport_rect.ok() && track_rect.ok() && thumb_rect.ok(), "scroll view scrollbar layouts");
  if (viewport_rect.ok() && track_rect.ok() && thumb_rect.ok()) {
    Check(std::fabs(track_rect.value().w - 4.0f) < 0.01f &&
              std::fabs(track_rect.value().h - 120.0f) < 0.01f &&
              std::fabs(track_rect.value().x + track_rect.value().w -
                        (viewport_rect.value().x + viewport_rect.value().w)) < 0.01f,
          "scroll view track fills the viewport edge");
    Check(std::fabs(thumb_rect.value().w - 4.0f) < 0.01f &&
              std::fabs(thumb_rect.value().h - 24.0f) < 0.05f,
          "scroll view thumb clamps to the 24px minimum");
    Check(std::fabs(thumb_rect.value().x + thumb_rect.value().w -
                    (viewport_rect.value().x + viewport_rect.value().w)) < 0.01f &&
              std::fabs(thumb_rect.value().y - viewport_rect.value().y) < 0.01f,
          "scroll view thumb starts at the track origin");
  }
  view.scroll_to(view.maximum());
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll view thumb end commit");
  const auto thumb_end = view.thumb().layout();
  if (viewport_rect.ok() && thumb_end.ok()) {
    Check(std::fabs(thumb_end.value().y + thumb_end.value().h -
                    (viewport_rect.value().y + viewport_rect.value().h)) < 0.05f,
          "scroll view thumb end aligns with the track end");
  }

  wenyi::ui::ScrollBar bar(page, true, 0.5, 0.0, 1.0);
  const wy_style& bar_style = bar.style().wy();
  Check(bar_style.background.a == 0, "scroll bar wrapper track is transparent");
  Check(bar_style.width.kind == WY_LENGTH_PX && std::fabs(bar_style.width.value - 4.0f) < 0.01f,
        "scroll bar wrapper defaults to 4px");
  Check(bar_style.border_radius[0] == 2.0f, "scroll bar wrapper uses pill radius");
  Check(std::fabs(bar.component().get_f64(WY_PROP_THICKNESS).value_or(0.0) - 4.0) < 0.01,
        "scroll bar native thickness defaults to 4px");
  bar.thickness(12.0f);
  Check(std::fabs(bar.component().get_f64(WY_PROP_THICKNESS).value_or(0.0) - 12.0) < 0.01 &&
            bar.style().wy().width.kind == WY_LENGTH_PX &&
            std::fabs(bar.style().wy().width.value - 12.0f) < 0.01f,
        "scroll bar explicit thickness updates the cross axis");
  bar.background(wenyi::client::Color::rgb(0x202020));
  bar.vertical(false);
  const wy_style& rotated = bar.style().wy();
  Check(!bar.vertical(), "scroll bar wrapper switches horizontal");
  Check(
      rotated.background.r == 0x20 && rotated.background.g == 0x20 && rotated.background.b == 0x20,
      "scroll bar orientation keeps explicit background");
  Check(rotated.width.kind == WY_LENGTH_PERCENT && rotated.height.kind == WY_LENGTH_PX &&
            std::fabs(rotated.height.value - 12.0f) < 0.01f,
        "scroll bar horizontal dimensions follow thickness");

  wenyi::ui::ScrollBar horizontal_bar(page, false, 0.5, 0.0, 1.0);
  const wy_style& horizontal_style = horizontal_bar.style().wy();
  Check(horizontal_style.background.a == 0 && horizontal_style.width.kind == WY_LENGTH_PERCENT &&
            horizontal_style.height.kind == WY_LENGTH_PX &&
            std::fabs(horizontal_style.height.value - 4.0f) < 0.01f,
        "horizontal scroll bar wrapper defaults to 4px and transparent track");

  wenyi::ui::ScrollArea area(page, 72.0f);
  Check(area.vertical(), "scroll area wrapper defaults to vertical");
  const wy_style& area_style = area.style().wy();
  Check(area_style.height.kind == WY_LENGTH_PX &&
            std::fabs(area_style.height.value - 72.0f) < 0.01f &&
            area_style.overflow_x == WY_OVERFLOW_HIDDEN &&
            area_style.overflow_y == WY_OVERFLOW_HIDDEN,
        "scroll area wrapper keeps its clipped default style");
  CheckOk(window->commit(WY_COMMIT_FORCE), "scrollbar defaults final commit");
  Check(window->ui().ok(), "scrollbar defaults ui ok");
}

void TestHorizontalScrollViewInteraction() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 520;
  app_options.height = 360;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "horizontal scroll application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 520;
  window_options.native.height = 360;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "horizontal scroll window");
  if (!window.ok()) {
    return;
  }
  wy_context* ctx = window->context().native_handle();
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).gap(0.0f);

  wenyi::ui::ScrollView outer(page, 260.0f);
  outer.viewport().width(420.0f).height(260.0f);
  outer.content().gap(0.0f);
  wenyi::ui::ScrollView inner(outer.content(), 120.0f, {}, true);
  inner.viewport().width(300.0f).height(120.0f);
  inner.content().gap(8.0f);
  std::vector<std::unique_ptr<wenyi::ui::Text>> items;
  for (int index = 0; index < 16; ++index) {
    items.push_back(
        std::make_unique<wenyi::ui::Text>(inner.content(), "Column " + std::to_string(index)));
    items.back()->width(120.0f).height(32.0f).flex_shrink(0.0f);
  }
  std::vector<std::unique_ptr<wenyi::ui::Text>> fillers;
  for (int index = 0; index < 24; ++index) {
    fillers.push_back(std::make_unique<wenyi::ui::Text>(outer.content(),
                                                        "outer filler " + std::to_string(index)));
    fillers.back()->height(48.0f);
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal scroll layout commit");
  outer.sync();
  inner.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal scroll synced commit");
  outer.sync();
  inner.sync();
  Check(inner.maximum() > 1000.0f, "horizontal scroll view range");
  Check(outer.maximum() > 500.0f, "horizontal containment outer range");

  const wy_style& track_style = inner.track().style().wy();
  const wy_style& thumb_style = inner.thumb().style().wy();
  Check(track_style.background.a == 0 && track_style.width.kind == WY_LENGTH_PERCENT &&
            track_style.height.kind == WY_LENGTH_PX &&
            std::fabs(track_style.height.value - 4.0f) < 0.01f,
        "horizontal scroll track is transparent 4px high");
  Check(thumb_style.background.r == 0x9E && thumb_style.background.g == 0x9E &&
            thumb_style.background.b == 0x9E && thumb_style.background.a == 0xFF &&
            thumb_style.height.kind == WY_LENGTH_PX &&
            std::fabs(thumb_style.height.value - 4.0f) < 0.01f &&
            thumb_style.border_radius[0] == 2.0f,
        "horizontal scroll thumb matches the vertical Chrome style");

  const auto viewport_rect = inner.viewport().layout();
  CheckOk(viewport_rect, "horizontal scroll viewport layout");
  if (!viewport_rect.ok()) {
    return;
  }
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal scroll thumb layout commit");
  inner.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal scroll final layout commit");
  const auto track_rect = inner.track().layout();
  const auto thumb_rect = inner.thumb().layout();
  Check(track_rect.ok() && thumb_rect.ok(), "horizontal scroll indicator layouts");
  if (track_rect.ok() && thumb_rect.ok()) {
    Check(std::fabs(track_rect.value().h - 4.0f) < 0.01f &&
              std::fabs(track_rect.value().w - viewport_rect.value().w) < 0.01f &&
              std::fabs(track_rect.value().y + track_rect.value().h -
                        (viewport_rect.value().y + viewport_rect.value().h)) < 0.01f,
          "horizontal scroll track spans the bottom edge");
    const float content_width = inner.content().layout().ok() ? inner.content().layout().value().w
                                                              : viewport_rect.value().w;
    const float expected_thumb = std::clamp(
        viewport_rect.value().w * (viewport_rect.value().w / std::max(content_width, 1.0f)),
        std::min(24.0f, viewport_rect.value().w), viewport_rect.value().w);
    Check(std::fabs(thumb_rect.value().h - 4.0f) < 0.01f &&
              std::fabs(thumb_rect.value().w - expected_thumb) < 0.5f &&
              thumb_rect.value().w >= 24.0f &&
              std::fabs(thumb_rect.value().y - track_rect.value().y) < 0.01f &&
              std::fabs(thumb_rect.value().x - viewport_rect.value().x) < 0.01f,
          "horizontal scroll thumb matches proportional travel geometry");
  }

  float previous_offset = -1.0f;
  const float fractions[] = {0.25f, 0.5f, 0.75f, 1.0f};
  for (float fraction : fractions) {
    const float target = inner.maximum() * fraction;
    inner.scroll_to(target);
    Check(std::fabs(inner.offset() - target) < 0.01f, "horizontal scroll_to active axis target");
    Check(inner.offset() >= previous_offset, "horizontal scroll_to offsets stay monotonic");
    previous_offset = inner.offset();
  }
  Check(std::fabs(inner.offset() - inner.maximum()) < 0.01f,
        "horizontal scroll_to reaches maximum");
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal scroll end commit");
  const auto content_style = inner.content().component().get_style();
  CheckOk(content_style, "horizontal scroll content applied style");
  if (content_style.ok()) {
    const wy_style& applied = content_style.value().wy();
    Check(std::fabs(applied.transform[4] + inner.maximum()) < 0.01f &&
              std::fabs(applied.transform[5]) < 0.01f,
          "horizontal scroll translates content on the x axis");
  }
  const auto thumb_end = inner.thumb().layout();
  Check(thumb_end.ok(), "horizontal scroll thumb end layout");
  if (thumb_end.ok()) {
    Check(std::fabs(thumb_end.value().x + thumb_end.value().w -
                    (viewport_rect.value().x + viewport_rect.value().w)) < 0.5f,
          "horizontal scroll thumb end reaches the track end");
  }

  inner.scroll_to(0.0f);
  inner.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal scroll wheel reset commit");
  const float wheel_x = viewport_rect.value().x + viewport_rect.value().w * 0.5f;
  const float wheel_y = viewport_rect.value().y + viewport_rect.value().h * 0.5f;
  Check(wy_context_inject_wheel(ctx, wheel_x, wheel_y, 48.0f, 0.0f, 0) == WY_OK,
        "horizontal scroll wheel x inject");
  Check(std::fabs(inner.offset() - 48.0f) < 0.01f, "horizontal wheel delta_x advances active axis");
  Check(wy_context_inject_wheel(ctx, wheel_x, wheel_y, 0.0f, 48.0f, 0) == WY_OK,
        "horizontal scroll wheel y inject");
  Check(std::fabs(inner.offset() - 96.0f) < 0.01f,
        "horizontal viewport maps wheel delta_y to the active axis");
  Check(wy_context_inject_wheel(ctx, wheel_x, wheel_y, 0.0f, -96.0f, 0) == WY_OK,
        "horizontal scroll wheel back inject");
  Check(std::fabs(inner.offset()) < 0.01f, "horizontal wheel scrolls back to zero");
  Check(std::fabs(outer.offset()) < 0.01f, "horizontal wheel stays contained in inner view");

  outer.scroll_to(0.0f);
  outer.sync();
  inner.scroll_to(0.0f);
  inner.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal containment reset commit");
  outer.sync();
  inner.sync();
  Check(wy_context_inject_wheel(ctx, wheel_x, wheel_y, 48.0f, 0.0f, 0) == WY_OK,
        "horizontal containment wheel inject");
  Check(inner.offset() > 0.0f && std::fabs(outer.offset()) < 0.01f,
        "nested horizontal wheel scrolls inner without outer");
  inner.scroll_to(inner.maximum());
  inner.sync();
  outer.scroll_to(0.0f);
  outer.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal boundary reset commit");
  outer.sync();
  inner.sync();
  Check(wy_context_inject_wheel(ctx, wheel_x, wheel_y, 48.0f, 0.0f, 0) == WY_OK,
        "horizontal boundary wheel inject");
  Check(std::fabs(outer.offset()) < 0.01f, "horizontal boundary wheel remains contained");
  {
    const auto outer_viewport = outer.viewport().layout();
    CheckOk(outer_viewport, "outer viewport layout for filler wheel");
    if (outer_viewport.ok()) {
      const float filler_x = outer_viewport.value().x + 12.0f;
      const float filler_y = outer_viewport.value().y + outer_viewport.value().h - 16.0f;
      Check(wy_context_inject_wheel(ctx, filler_x, filler_y, 0.0f, 48.0f, 0) == WY_OK,
            "outer filler wheel inject");
      Check(outer.offset() > 0.0f, "outer viewport scrolls over its own content");
    }
  }

  outer.scroll_to(0.0f);
  outer.sync();
  inner.scroll_to(0.0f);
  inner.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal drag reset commit");
  inner.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal drag thumb commit");
  const auto drag_viewport = inner.viewport().layout();
  const auto drag_thumb = inner.thumb().layout();
  Check(drag_viewport.ok() && drag_thumb.ok(), "horizontal drag layouts");
  if (drag_viewport.ok() && drag_thumb.ok()) {
    const float travel = drag_viewport.value().w - drag_thumb.value().w;
    Check(travel > 0.0f, "horizontal thumb travel");
    const float pointer_x = drag_thumb.value().x + drag_thumb.value().w * 0.5f;
    const float pointer_y = drag_thumb.value().y + drag_thumb.value().h * 0.5f;
    const float grab = pointer_x - drag_thumb.value().x;
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, pointer_x, pointer_y, 1) == WY_OK,
          "horizontal thumb pointer down");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE,
                                    drag_viewport.value().x + travel * 0.5f + grab, pointer_y,
                                    1) == WY_OK,
          "horizontal thumb pointer move half");
    Check(std::fabs(inner.offset() - inner.maximum() * 0.5f) < 1.0f,
          "horizontal thumb midpoint maps to half offset");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE,
                                    drag_viewport.value().x + drag_viewport.value().w + 80.0f,
                                    pointer_y, 1) == WY_OK,
          "horizontal thumb pointer move beyond end");
    Check(std::fabs(inner.offset() - inner.maximum()) < 0.01f,
          "horizontal thumb drag clamps to maximum");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP,
                                    drag_viewport.value().x + drag_viewport.value().w + 80.0f,
                                    pointer_y, 1) == WY_OK,
          "horizontal thumb pointer up");
    const float released = inner.offset();
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, drag_viewport.value().x + 20.0f,
                                    pointer_y, 0) == WY_OK,
          "horizontal pointer move after release");
    Check(std::fabs(inner.offset() - released) < 0.01f,
          "horizontal pointer release ends thumb capture");
  }

  inner.scroll_to(inner.maximum() * 0.5f);
  inner.sync();
  CheckOk(window->commit(WY_COMMIT_FORCE), "horizontal track click commit");
  const auto track_viewport = inner.viewport().layout();
  CheckOk(track_viewport, "horizontal track click layout");
  if (track_viewport.ok()) {
    const float track_y = track_viewport.value().y + track_viewport.value().h - 4.0f;
    const float before_right = inner.offset();
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN,
                                    track_viewport.value().x + track_viewport.value().w - 3.0f,
                                    track_y, 1) == WY_OK,
          "horizontal track pointer down right");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP,
                                    track_viewport.value().x + track_viewport.value().w - 3.0f,
                                    track_y, 1) == WY_OK,
          "horizontal track pointer up right");
    Check(inner.offset() > before_right, "horizontal track click pages right");
    const float before_left = inner.offset();
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, track_viewport.value().x + 3.0f,
                                    track_y, 1) == WY_OK,
          "horizontal track pointer down left");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, track_viewport.value().x + 3.0f,
                                    track_y, 1) == WY_OK,
          "horizontal track pointer up left");
    Check(inner.offset() < before_left, "horizontal track click pages left");
  }
  Check(window->ui().ok(), "horizontal scroll ui ok");
}

void TestScrollViewInputImeAreaFollowsScroll() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 360;
  app_options.height = 260;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "scroll ime application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 360;
  window_options.native.height = 260;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "scroll ime window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  wy_context* ctx = window->context().native_handle();
  auto scroll = std::make_unique<wenyi::ui::ScrollView>(root, 140.0f);
  scroll->viewport().width(320.0f).height(140.0f);
  scroll->content().gap(4.0f).padding(4.0f);
  std::vector<std::unique_ptr<wenyi::ui::Text>> rows;
  for (int index = 0; index < 16; ++index) {
    rows.push_back(
        std::make_unique<wenyi::ui::Text>(scroll->content(), "row " + std::to_string(index)));
    rows.back()->height(24.0f);
  }
  auto input = std::make_unique<wenyi::ui::Input>(scroll->content(), "Type here");
  input->width(220.0f).height(32.0f);
  input->value("hello");
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll ime initial commit");
  scroll->sync();
  Check(scroll->maximum() > 0.0f, "scroll ime range");
  const auto input_layout = input->layout();
  const auto viewport_layout = scroll->viewport().layout();
  CheckOk(input_layout, "scroll ime input layout");
  CheckOk(viewport_layout, "scroll ime viewport layout");
  if (!input_layout.ok() || !viewport_layout.ok()) {
    return;
  }
  const float target = std::clamp(input_layout.value().y - viewport_layout.value().y - 16.0f, 0.0f,
                                  scroll->maximum());
  scroll->scroll_to(target);
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll ime scrolled commit");
  Check(scroll->offset() > 0.0f, "scroll ime applied offset");

  input->focus(true);
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll ime focus commit");
  auto query_rect = [&](uint32_t property) {
    wy_value value = wy_value_zero();
    const wy_status status = wy_component_get(ctx, input->handle(), property, &value);
    Check(status == WY_OK && value.kind == WY_VALUE_RECT, "scroll ime query rect");
    return status == WY_OK && value.kind == WY_VALUE_RECT ? value.rect : wy_rect{};
  };
  const wy_rect raw_layout = query_rect(WY_PROP_LAYOUT_RECT);
  const wy_rect ime = query_rect(WY_PROP_IME_AREA);
  const float visible_y = raw_layout.y - scroll->offset();
  Check(
      visible_y >= viewport_layout.value().y - 0.5f &&
          visible_y + raw_layout.h <= viewport_layout.value().y + viewport_layout.value().h + 0.5f,
      "scroll ime input visible inside viewport");
  Check(ime.y >= visible_y - 0.5f && ime.y + ime.h <= visible_y + raw_layout.h + 0.5f,
        "scroll ime area follows scrolled visual input");
  Check(ime.y < visible_y + raw_layout.h, "scroll ime area is not at pre-scroll layout");

  // Scrolling the focused input's container must republish the transformed
  // scene-space IME area by the same delta.
  const float before_y = ime.y;
  const float next_target = std::clamp(target - 24.0f, 0.0f, scroll->maximum());
  const float offset_delta = next_target - scroll->offset();
  scroll->scroll_to(next_target);
  CheckOk(window->commit(WY_COMMIT_FORCE), "scroll ime second scroll commit");
  const wy_rect ime_after = query_rect(WY_PROP_IME_AREA);
  Check(std::fabs((ime_after.y - before_y) + offset_delta) <= 0.5f,
        "scroll ime area tracks focused container scroll delta");
  Check(window->ui().ok(), "scroll ime ui ok");
}

void TestClientRunLoopAndPostQueue() {
  wenyi::client::Config config;
  config.width = 240;
  config.height = 160;
  config.headless = true;
  auto context = wenyi::client::Context::create(config);
  CheckOk(context, "loop post context");
  if (!context.ok()) {
    return;
  }
  Check(!context->has_pending_posts(), "post queue starts empty");
  int posted_order = 0;
  Check(context->post([&posted_order] { posted_order = 1; }), "loop post queue");
  Check(context->has_pending_posts(), "post queue reports pending work");
  context->pump_posted();
  Check(posted_order == 1 && !context->has_pending_posts(), "post queue drains");

  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 240;
  app_options.height = 160;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "loop application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.width = 240;
  window_options.native.height = 160;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "loop window");
  if (!window.ok()) {
    return;
  }

  std::vector<std::string> order;
  wenyi::client::Context& context_ref = window->context();
  Check(context_ref.post([&order] { order.push_back("post0"); }), "loop post0");
  auto tasks = app->runtime().tasks();
  uint64_t fake_now = 1000;
  CheckOk(tasks.set_clock([&fake_now]() { return fake_now; }), "loop deterministic clock");
  CheckOk(tasks.post([&order] { order.push_back("task0"); }), "loop task0");
  CheckOk(tasks.post_after(0, 100, [&order] { order.push_back("timer"); }), "loop delayed task");
  wenyi::client::AppWindowDesc window_desc;
  window_desc.id = 9901;
  auto app_window = app->runtime().windows().register_window(window_desc);
  CheckOk(app_window, "loop message window");
  if (!app_window.ok()) {
    return;
  }
  auto bus = app->runtime().messages();
  auto subscription = bus.subscribe(
      9901, 4242,
      [&order](wenyi::client::AppWindowId, wenyi::client::AppWindowId, wenyi::client::MessageId,
               const wenyi::client::Value*) { order.push_back("message0"); });
  CheckOk(subscription, "loop message subscription");
  if (!subscription.ok()) {
    return;
  }
  wenyi::client::Value payload = wenyi::client::Value::from_i64(5);
  CheckOk(bus.send(9901, 9901, 4242, &payload), "loop message send");

  int frames = 0;
  wenyi::ui::RunOptions run;
  run.max_frames = 3;
  run.on_frame = [&](double dt) {
    Check(dt >= 0.0, "loop frame dt non-negative");
    if (frames == 0) {
      order.push_back("frame0");
      fake_now = 1100;
      Check(context_ref.post([&order] { order.push_back("post1"); }), "loop post1");
      CheckOk(app->runtime().tasks().post([&order] { order.push_back("task1"); }), "loop task1");
    } else if (frames == 1) {
      order.push_back("frame1");
    } else {
      order.push_back("frame2");
    }
    ++frames;
  };
  Check(window->run(run) == 0, "loop run returns zero");
  Check(frames == 3, "loop runs max_frames iterations");
  const std::vector<std::string> expected = {"post0", "task0", "message0", "frame0", "post1",
                                             "timer", "task1", "frame1",   "frame2"};
  Check(order == expected, "loop preserves deterministic task/timer/message/frame order");
  CheckOk(tasks.clear_clock(), "loop clear deterministic clock");
  CheckOk(app_window->unregister(), "loop message window unregister");
}

void TestCompositeFocusSelectionWrappers() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 480;
  app_options.height = 320;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "composite wrapper application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "composite wrapper tests";
  window_options.native.width = 480;
  window_options.native.height = 320;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "composite wrapper window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).gap(8.0f);
  wenyi::ui::FocusScope scope(page);
  scope.composite_orientation(WY_COMPOSITE_ORIENTATION_HORIZONTAL)
      .composite_loop(false)
      .composite_selection_mode(WY_COMPOSITE_SELECTION_SINGLE)
      .composite_follow_focus(true)
      .composite_follow_selection(false)
      .composite_rtl(false)
      .composite_typeahead(true)
      .composite_page_stride(2);
  Check(scope.component().get_i64(WY_PROP_COMPOSITE_ORIENTATION).value_or(-1) ==
            WY_COMPOSITE_ORIENTATION_HORIZONTAL,
        "composite wrapper orientation");
  Check(scope.component().get_bool(WY_PROP_COMPOSITE_LOOP).value_or(true) == false,
        "composite wrapper loop");
  Check(scope.component().get_i64(WY_PROP_COMPOSITE_SELECTION_MODE).value_or(-1) ==
            WY_COMPOSITE_SELECTION_SINGLE,
        "composite wrapper selection mode");
  Check(scope.component().get_bool(WY_PROP_COMPOSITE_FOLLOW_FOCUS).value_or(false),
        "composite wrapper follow focus");
  Check(scope.component().get_i64(WY_PROP_COMPOSITE_PAGE_STRIDE).value_or(0) == 2,
        "composite wrapper page stride");

  wenyi::ui::Button alpha(scope, "Alpha");
  wenyi::ui::Button bravo(scope, "Bravo");
  wenyi::ui::Button charlie(scope, "Charlie");
  CheckOk(alpha.component().set_u64(WY_PROP_COMPOSITE_ITEM_KEY, 101),
          "composite wrapper item key alpha");
  CheckOk(bravo.component().set_u64(WY_PROP_COMPOSITE_ITEM_KEY, 102),
          "composite wrapper item key bravo");
  CheckOk(charlie.component().set_u64(WY_PROP_COMPOSITE_ITEM_KEY, 103),
          "composite wrapper item key charlie");
  Check(alpha.component().get_u64(WY_PROP_COMPOSITE_ITEM_KEY).value_or(0) == 101,
        "composite wrapper item key getter");

  auto state = scope.composite_state();
  CheckOk(state, "composite wrapper state");
  if (state.ok()) {
    Check(state.value().item_count == 3, "composite wrapper item count");
    Check(state.value().active_index == -1, "composite wrapper initial active");
  }
  auto item = scope.composite_item(1);
  CheckOk(item, "composite wrapper item query");
  if (item.ok()) {
    Check(item.value().index == 1 && item.value().key == 102, "composite wrapper item record");
    Check(item.value().component == bravo.handle(), "composite wrapper item component");
  }
  Check(scope.composite_item(99).status().is(WY_ERR_NOT_FOUND),
        "composite wrapper item out of range");
  Check(bravo.component().composite_state().status().is(WY_ERR_UNSUPPORTED),
        "composite wrapper unsupported state query");

  std::vector<std::pair<uint32_t, int64_t>> events;
  auto active_sub = scope.component().on_composite_active_changed(
      [&events](const wenyi::client::ComponentEvent& event) {
        events.emplace_back(event.event_id, event.payload.i64);
      });
  auto selection_sub = scope.component().on_composite_selection_changed(
      [&events](const wenyi::client::ComponentEvent& event) {
        events.emplace_back(event.event_id, event.payload.i64);
      });
  CheckOk(active_sub, "composite wrapper active subscription");
  CheckOk(selection_sub, "composite wrapper selection subscription");

  scope.composite_set_active(1);
  Check(scope.component().get_i64(WY_PROP_COMPOSITE_ACTIVE_INDEX).value_or(-1) == 1,
        "composite wrapper set active");
  Check(bravo.component().get_bool(WY_PROP_FOCUSED).value_or(false),
        "composite wrapper active focuses item");
  Check(events.size() == 2 && events[0].first == WY_EVENT_COMPOSITE_ACTIVE_CHANGED &&
            events[0].second == 1 && events[1].first == WY_EVENT_COMPOSITE_SELECTION_CHANGED &&
            events[1].second == 1,
        "composite wrapper active then selection events");
  Check(bravo.component().get_bool(WY_PROP_SELECTED).value_or(false),
        "composite wrapper follow focus selects");

  events.clear();
  Check(wy_context_inject_key(window->context().native_handle(), WY_EVENT_KEY_DOWN, WY_KEY_RIGHT,
                              0) == WY_OK,
        "composite wrapper key right");
  state = scope.composite_state();
  CheckOk(state, "composite wrapper state after key");
  if (state.ok()) {
    Check(state.value().active_index == 2, "composite wrapper key moves active");
    Check(state.value().selected_count == 1, "composite wrapper follow focus selection");
  }
  Check(charlie.component().get_bool(WY_PROP_SELECTED).value_or(false),
        "composite wrapper charlie selected");

  CheckOk(scope.component().composite_typeahead("alp"), "composite wrapper typeahead call");
  Check(scope.component().get_i64(WY_PROP_COMPOSITE_ACTIVE_INDEX).value_or(-1) == 0,
        "composite wrapper typeahead wraps to alpha");

  scope.composite_follow_selection(true);
  events.clear();
  scope.composite_select(2);
  state = scope.composite_state();
  CheckOk(state, "composite wrapper follow selection state");
  if (state.ok()) {
    Check(state.value().active_index == 2 && state.value().selected_count == 1,
          "composite wrapper follow selection moves active");
  }
  Check(events.size() == 2 && events[0].first == WY_EVENT_COMPOSITE_ACTIVE_CHANGED &&
            events[1].first == WY_EVENT_COMPOSITE_SELECTION_CHANGED,
        "composite wrapper follow selection event order");

  Check(scope.component().composite_select_all().status().is(WY_ERR_UNSUPPORTED),
        "composite wrapper select all unsupported in single mode");
  scope.composite_selection_mode(WY_COMPOSITE_SELECTION_RANGE);
  scope.composite_clear_selection();
  scope.composite_select(0);
  scope.composite_select(2, 2);
  state = scope.composite_state();
  CheckOk(state, "composite wrapper range state");
  if (state.ok()) {
    Check(state.value().selected_count == 3 && state.value().anchor_index == 0,
          "composite wrapper range interval");
  }
  scope.composite_clear_selection();
  Check(scope.composite_state().value_or(wy_composite_state{}).selected_count == 0,
        "composite wrapper clear selection");
  scope.composite_follow_selection(false);
  scope.composite_selection_mode(WY_COMPOSITE_SELECTION_MULTIPLE);
  scope.composite_select_all();
  Check(scope.composite_state().value_or(wy_composite_state{}).selected_count == 3,
        "composite wrapper select all multiple");
}

void TestPresenceWrappers() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 480;
  app_options.height = 320;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "presence wrapper application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "presence wrapper tests";
  window_options.native.width = 480;
  window_options.native.height = 320;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "presence wrapper window");
  if (!window.ok()) {
    return;
  }
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  wenyi::ui::Button item(page, "Presence");
  CheckOk(item.component().set_visible(false), "presence wrapper initial hide");
  auto state = item.component().presence_state();
  CheckOk(state, "presence wrapper initial state");
  if (state.ok()) {
    Check(state.value().phase == WY_PRESENCE_PHASE_HIDDEN, "presence wrapper initial hidden phase");
    Check(state.value().enter_ms == 0 && state.value().exit_ms == 0 &&
              state.value().hide_on_exit == 1,
          "presence wrapper initial defaults");
    Check(state.value().component == item.handle(), "presence wrapper component handle");
  }
  CheckOk(item.component().set_i64(WY_PROP_PRESENCE_ENTER_MS, 100),
          "presence wrapper enter duration");
  CheckOk(item.component().set_i64(WY_PROP_PRESENCE_EXIT_MS, 100),
          "presence wrapper exit duration");
  std::vector<std::pair<uint32_t, int64_t>> events;
  auto context = [&]() { return window->context().native_handle(); };
  auto needs_frame = [&]() {
    wy_buffer* buffer = nullptr;
    if (wy_context_snapshot_json(context(), WY_DIAG_CORE_MOTION, 0, &buffer) != WY_OK ||
        buffer == nullptr) {
      return false;
    }
    uint32_t size = 0;
    const char* data = wy_buffer_data(buffer, &size);
    const std::string json = data == nullptr ? std::string() : std::string(data, size);
    wy_buffer_release(buffer);
    return json.find("\"needs_frame\":true") != std::string::npos;
  };
  auto frame = [&](double dt) { return wy_context_frame(context(), dt); };
  auto phase_sub = item.component().on_presence_phase_changed(
      [&events](const wenyi::client::ComponentEvent& event) {
        events.emplace_back(event.event_id, event.payload.i64);
      });
  auto enter_sub = item.component().on_presence_enter_completed(
      [&events](const wenyi::client::ComponentEvent& event) {
        events.emplace_back(event.event_id, event.payload.i64);
      });
  auto exit_sub = item.component().on_presence_exit_completed(
      [&events](const wenyi::client::ComponentEvent& event) {
        events.emplace_back(event.event_id, event.payload.i64);
      });
  CheckOk(phase_sub, "presence wrapper phase subscription");
  CheckOk(enter_sub, "presence wrapper enter subscription");
  CheckOk(exit_sub, "presence wrapper exit subscription");
  CheckOk(item.component().presence_show(), "presence wrapper show");
  state = item.component().presence_state();
  CheckOk(state, "presence wrapper entering state");
  if (state.ok()) {
    Check(state.value().phase == WY_PRESENCE_PHASE_ENTERING && state.value().elapsed_ms == 0.0 &&
              state.value().enter_ms == 100 && state.value().exit_ms == 100,
          "presence wrapper entering fields");
  }
  Check(item.component().get_bool(WY_PROP_VISIBLE).value_or(false),
        "presence wrapper show restores visibility");
  Check(needs_frame(), "presence wrapper entering needs frame");
  frame(0.04);
  state = item.component().presence_state();
  Check(state.ok() && state.value().phase == WY_PRESENCE_PHASE_ENTERING &&
            std::fabs(state.value().elapsed_ms - 40.0) < 1e-6,
        "presence wrapper entering progress");
  frame(0.10);
  state = item.component().presence_state();
  Check(state.ok() && state.value().phase == WY_PRESENCE_PHASE_VISIBLE &&
            state.value().elapsed_ms == 100.0,
        "presence wrapper enter completion");
  Check(events.size() == 3 && events[0].first == WY_EVENT_PRESENCE_PHASE_CHANGED &&
            events[0].second == WY_PRESENCE_PHASE_ENTERING &&
            events[1].first == WY_EVENT_PRESENCE_PHASE_CHANGED &&
            events[1].second == WY_PRESENCE_PHASE_VISIBLE &&
            events[2].first == WY_EVENT_PRESENCE_ENTER_COMPLETED &&
            events[2].second == WY_PRESENCE_PHASE_VISIBLE,
        "presence wrapper enter event order");
  Check(!needs_frame(), "presence wrapper idle after enter");
  events.clear();
  CheckOk(item.component().presence_hide(), "presence wrapper hide");
  state = item.component().presence_state();
  Check(state.ok() && state.value().phase == WY_PRESENCE_PHASE_EXITING,
        "presence wrapper exiting state");
  Check(events.size() == 1 && events[0].first == WY_EVENT_PRESENCE_PHASE_CHANGED &&
            events[0].second == WY_PRESENCE_PHASE_EXITING,
        "presence wrapper exit start event");
  Check(needs_frame(), "presence wrapper exiting needs frame");
  frame(0.05);
  state = item.component().presence_state();
  Check(state.ok() && state.value().phase == WY_PRESENCE_PHASE_EXITING &&
            std::fabs(state.value().elapsed_ms - 50.0) < 1e-6,
        "presence wrapper exiting progress");
  frame(0.05);
  state = item.component().presence_state();
  Check(state.ok() && state.value().phase == WY_PRESENCE_PHASE_HIDDEN &&
            state.value().elapsed_ms == 100.0,
        "presence wrapper exit completion");
  Check(!item.component().get_bool(WY_PROP_VISIBLE).value_or(true),
        "presence wrapper hide_on_exit visibility");
  Check(events.size() == 3 && events[0].first == WY_EVENT_PRESENCE_PHASE_CHANGED &&
            events[0].second == WY_PRESENCE_PHASE_EXITING &&
            events[1].first == WY_EVENT_PRESENCE_PHASE_CHANGED &&
            events[1].second == WY_PRESENCE_PHASE_HIDDEN &&
            events[2].first == WY_EVENT_PRESENCE_EXIT_COMPLETED &&
            events[2].second == WY_PRESENCE_PHASE_HIDDEN,
        "presence wrapper exit event order");
  Check(!needs_frame(), "presence wrapper idle after exit");
}

void TestTextSelectionAndContextMenuWrappers() {
  wenyi::ui::ApplicationOptions app_options;
  app_options.width = 480;
  app_options.height = 360;
  app_options.headless = true;
  auto app = wenyi::ui::Application::create(app_options);
  CheckOk(app, "selection wrapper application");
  if (!app.ok()) {
    return;
  }
  wenyi::ui::WindowOptions window_options;
  window_options.native.title = "selection wrapper tests";
  window_options.native.width = 480;
  window_options.native.height = 360;
  window_options.native.hidden = true;
  auto window = app->create_window(window_options);
  CheckOk(window, "selection wrapper window");
  if (!window.ok()) {
    return;
  }
  wy_context* ctx = window->context().native_handle();
  auto root = window->root();
  auto page = wenyi::ui::Column(root);
  page.width_percent(100.0f).height_percent(100.0f).padding(16.0f).gap(8.0f);

  wenyi::ui::Input input(page, "Editable");
  input.value("hello world");
  input.width(260.0f).height(32.0f);
  wenyi::ui::TextArea area(page, "Read only");
  area.value("read only\ntext");
  area.read_only(true);
  area.width(260.0f).height(90.0f);
  wenyi::ui::Text selectable(page, "log line");
  selectable.selectable(true);
  selectable.width(200.0f).height(30.0f);
  Check(selectable.selectable(), "text selectable getter");

  wenyi::ui::Container target(page);
  target.width(200.0f).height(40.0f).background(wenyi::client::Color::rgb(0xEEEEEE));
  wenyi::ui::ContextMenu menu(root);
  menu.item("Open").item("Copy path");
  menu.attach_to(target);
  Check(menu.item_count() == 2, "context menu item count");
  int activated = -1;
  CheckOk(menu.on_item_activated([&activated](const wenyi::client::ComponentEvent& event) {
    activated = static_cast<int>(event.payload.i64);
  }),
          "context menu activation subscription");
  CheckOk(window->commit(WY_COMMIT_FORCE), "selection wrapper initial commit");

  // The Input's editing keys are handled by the framework core, not by the
  // client wrapper: Shift+Right extends selection and Ctrl+A selects all.
  const auto input_layout = input.layout();
  CheckOk(input_layout, "selection wrapper input layout");
  if (input_layout.ok()) {
    const float y = input_layout.value().y + input_layout.value().h * 0.5f;
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, input_layout.value().x + 20.0f, y,
                                    0) == WY_OK,
          "selection wrapper input move");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, input_layout.value().x + 20.0f, y,
                                    1) == WY_OK,
          "selection wrapper input down");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, input_layout.value().x + 120.0f, y,
                                    1) == WY_OK,
          "selection wrapper input drag");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, input_layout.value().x + 120.0f, y,
                                    1) == WY_OK,
          "selection wrapper input up");
    Check(input.selection_start() < input.selection_end(), "selection wrapper input drag selects");
    Check(input.caret() == input.selection_end(), "selection wrapper input caret at drag end");
    Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_HOME, 0) == WY_OK,
          "selection wrapper input home");
    Check(input.caret() == 0, "selection wrapper input home caret");
    Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, WY_MOD_SHIFT) == WY_OK,
          "selection wrapper input shift right");
    Check(input.selection_start() == 0 && input.selection_end() == 1 && input.caret() == 1,
          "selection wrapper input shift right selection");
    Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_RIGHT, WY_MOD_SHIFT) == WY_OK,
          "selection wrapper input shift right 2");
    Check(input.selection_end() == 2 && input.caret() == 2,
          "selection wrapper input shift right extends");
    Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, 'a', WY_MOD_CTRL) == WY_OK,
          "selection wrapper input ctrl+a");
    Check(input.selection_start() == 0 && input.selection_end() == 11,
          "selection wrapper input select all");
    // Right-click inside a framework window scene opens the default text menu.
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, input_layout.value().x + 24.0f, y,
                                    0) == WY_OK,
          "selection wrapper default menu move");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, input_layout.value().x + 24.0f, y,
                                    WY_POINTER_BUTTON_RIGHT) == WY_OK,
          "selection wrapper default menu down");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, input_layout.value().x + 24.0f, y,
                                    WY_POINTER_BUTTON_RIGHT) == WY_OK,
          "selection wrapper default menu up");
    CheckOk(window->commit(WY_COMMIT_FORCE), "selection wrapper default menu commit");
    wy_component default_menu = 0;
    for (wy_component child : ChildComponents(ctx, root.handle())) {
      wy_component_info info = {};
      info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
      if (wy_component_get_info(ctx, child, &info) == WY_OK &&
          info.type_id == static_cast<uint32_t>(WY_TYPE_CONTEXT_MENU)) {
        wy_value open_value = wy_value_zero();
        if (wy_component_get(ctx, child, WY_PROP_OPEN, &open_value) == WY_OK &&
            open_value.u64 != 0) {
          default_menu = child;
        }
      }
    }
    Check(default_menu != 0, "selection wrapper default text menu opens");
    Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ESCAPE, 0) == WY_OK,
          "selection wrapper default menu escape");
    Check(input.is_focused(), "selection wrapper default menu restores input focus");
  }

  // Read-only TextArea remains selectable through the actual pointer path.
  const auto area_layout = area.layout();
  CheckOk(area_layout, "selection wrapper textarea layout");
  if (area_layout.ok()) {
    const float y = area_layout.value().y + 16.0f;
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, area_layout.value().x + 20.0f, y,
                                    0) == WY_OK,
          "selection wrapper textarea move");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, area_layout.value().x + 20.0f, y,
                                    1) == WY_OK,
          "selection wrapper textarea down");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, area_layout.value().x + 100.0f, y,
                                    1) == WY_OK,
          "selection wrapper textarea drag");
    Check(area.selection_start() < area.selection_end(), "selection wrapper textarea drag selects");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, area_layout.value().x + 100.0f, y,
                                    1) == WY_OK,
          "selection wrapper textarea up");
  }

  // Selectable Text wrapper exposes focus, keyboard selection and copy state.
  const auto text_layout = selectable.layout();
  CheckOk(text_layout, "selection wrapper text layout");
  if (text_layout.ok()) {
    const float y = text_layout.value().y + 10.0f;
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, text_layout.value().x + 10.0f, y,
                                    1) == WY_OK,
          "selection wrapper text down");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, text_layout.value().x + 80.0f, y,
                                    1) == WY_OK,
          "selection wrapper text drag");
    Check(selectable.selection_start() < selectable.selection_end(),
          "selection wrapper text pointer selects");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, text_layout.value().x + 80.0f, y,
                                    1) == WY_OK,
          "selection wrapper text up");
    Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_END, WY_MOD_SHIFT) == WY_OK,
          "selection wrapper text shift end");
    Check(selectable.selection_end() == 8, "selection wrapper text shift end selects line end");
    CheckOk(window->commit(WY_COMMIT_FORCE), "selection wrapper selection commit");
  }

  // Attached business menu opens on right-click and reports the selected index.
  const auto target_layout = target.layout();
  CheckOk(target_layout, "selection wrapper target layout");
  if (target_layout.ok()) {
    const float x = target_layout.value().x + 20.0f;
    const float y = target_layout.value().y + 20.0f;
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_MOVE, x, y, 0) == WY_OK,
          "selection wrapper target move");
    Check(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, x, y, WY_POINTER_BUTTON_RIGHT) ==
              WY_OK,
          "selection wrapper target right down");
    Check(
        wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, x, y, WY_POINTER_BUTTON_RIGHT) == WY_OK,
        "selection wrapper target right up");
    CheckOk(window->commit(WY_COMMIT_FORCE), "selection wrapper menu commit");
    Check(menu.open(), "selection wrapper business menu opens");
    Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_END, 0) == WY_OK,
          "selection wrapper menu end");
    Check(wy_context_inject_key(ctx, WY_EVENT_KEY_DOWN, WY_KEY_ENTER, 0) == WY_OK,
          "selection wrapper menu enter");
    Check(!menu.open(), "selection wrapper business menu closes on activation");
    Check(activated == 1, "selection wrapper business menu item index");
  }
  Check(window->ui().ok(), "selection wrapper ui ok");
}

}  // namespace

int main() {
  TestContextAndResult();
  TestComponentRaiiAndErrors();
  TestEvents();
  TestTypedComponentEvents();
  TestSlots();
  TestA11yRelationsAndValidation();
  TestCompositionAndReactive();
  TestEditorKeyRepeat();
  TestNativeWrappers();
  TestClientScrollInteraction();
  TestClientScrollbarStyleDefaults();
  TestHorizontalScrollViewInteraction();
  TestScrollViewHoverAfterWheel();
  TestDefaultStyleContract();
  TestButtonPointerFeedback();
  TestCoreBlockerClientWrappers();
  TestStoreRuntimeWrappers();
  TestTasksWindowsAndMessages();
  TestComponentModelWrappers();
  TestPagesRouterWrappers();
  TestReactiveRuntimeBacking();
  TestDiagnosticsWrapper();
  TestVariantSizeStateContract();
  TestIconButtonNativeIcon();
  TestIconButtonGlyphPointerActivation();
  TestProgressExplicitExtents();
  TestTextAreaEditingAndModalDefaults();
  TestScrollViewInputImeAreaFollowsScroll();
  TestScrollbarAndNestedWheelContainment();
  TestTextSelectionAndContextMenuWrappers();
  TestCompositeFocusSelectionWrappers();
  TestPresenceWrappers();
  TestClientRunLoopAndPostQueue();

  if (failures != 0) {
    std::fprintf(stderr, "%d client checks failed\n", failures);
    return 1;
  }
  std::printf("client checks passed\n");
  return 0;
}
