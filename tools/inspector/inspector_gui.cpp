// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Optional real-window human inspector frontend. It renders only data obtained
// through the shared JSONL diagnostics protocol; the pipe/AI CLI remain the
// authoritative surface. Keyboard: Up/Down view, P pause, R resume, S frame
// step, C capture, B bundle, Q quit.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "inspector_client.h"
#include "json.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

struct View {
  const char* kind;
  const char* category;
};

const View kViews[] = {
    {"core", "scene"},      {"core", "layout"},     {"core", "display"},
    {"core", "input"},      {"core", "a11y"},       {"core", "window"},
    {"core", "dpi"},        {"core", "present"},    {"core", "performance"},
    {"core", "memory"},     {"core", "threads"},    {"core", "errors"},
    {"core", "automation"}, {"runtime", "stores"},  {"runtime", "selectors"},
    {"runtime", "bindings"},{"runtime", "components"}, {"runtime", "pages"},
    {"runtime", "router"},  {"runtime", "windows"}, {"runtime", "messages"},
    {"runtime", "tasks"},   {"core", "style"},      {"core", "focus"},
    {"core", "hover"},      {"core", "scroll"},     {"debug", "state"},
};

std::string ExtractResult(const std::string& response) {
  const size_t key = response.find("\"result\":");
  if (key == std::string::npos) {
    return response;
  }
  size_t begin = response.find_first_not_of(" \t", key + 9);
  if (begin == std::string::npos) {
    return response;
  }
  const char open = response[begin];
  if (open != '{' && open != '[') {
    const size_t end = response.find_first_of(",}", begin);
    return response.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
  }
  const char close = open == '{' ? '}' : ']';
  int depth = 0;
  bool in_string = false;
  bool escaped = false;
  for (size_t index = begin; index < response.size(); ++index) {
    const char character = response[index];
    if (in_string) {
      if (escaped) {
        escaped = false;
      } else if (character == '\\') {
        escaped = true;
      } else if (character == '"') {
        in_string = false;
      }
      continue;
    }
    if (character == '"') {
      in_string = true;
      continue;
    }
    if (character == open) {
      ++depth;
    } else if (character == close) {
      --depth;
      if (depth == 0) {
        return response.substr(begin, index - begin + 1);
      }
    }
  }
  return response;
}

std::string Pretty(std::string_view json, size_t limit) {
  std::string out;
  out.reserve(std::min(json.size() * 2, limit + 64));
  int indent = 0;
  bool in_string = false;
  bool escaped = false;
  auto newline = [&]() {
    out.push_back('\n');
    out.append(static_cast<size_t>(indent) * 2u, ' ');
  };
  for (char character : json) {
    if (out.size() >= limit) {
      out += "\n...";
      break;
    }
    if (in_string) {
      out.push_back(character);
      if (escaped) {
        escaped = false;
      } else if (character == '\\') {
        escaped = true;
      } else if (character == '"') {
        in_string = false;
      }
      continue;
    }
    switch (character) {
      case '"':
        in_string = true;
        out.push_back(character);
        break;
      case '{':
      case '[':
        out.push_back(character);
        ++indent;
        newline();
        break;
      case '}':
      case ']':
        --indent;
        newline();
        out.push_back(character);
        break;
      case ',':
        out.push_back(character);
        newline();
        break;
      case ':':
        out.append(": ");
        break;
      case ' ':
      case '\n':
      case '\r':
      case '\t':
        break;
      default:
        out.push_back(character);
        break;
    }
  }
  return out;
}

wy_str Str(const char* text) {
  wy_str value = {};
  value.data = text;
  value.len = static_cast<uint32_t>(std::strlen(text));
  value.flags = WY_STR_STATIC;
  return value;
}

struct Gui {
  wy_context* ctx = nullptr;
  wy_window* window = nullptr;
  wy_component header = 0;
  wy_component content = 0;
  wy_node root = 0;
  wy_node graph = 0;
  wenyi::inspector::PipeClient client;
  size_t view = 0;
  std::string graphical_mode = "boxes";
  std::string last_response;
  std::string scene_response;
  std::string display_response;
  bool quit = false;
  bool smoke = false;
  bool in_request = false;
};

struct GraphNodeInfo {
  uint64_t id = 0;
  uint64_t parent = 0;
  std::string kind;
  std::string debug_name;
  bool visible = true;
  wy_rect layout = {};
  int depth = 0;
};

struct OverdrawRect {
  wy_rect rect = {};
  float opacity = 1.0f;
};

void SetText(wy_context* ctx, wy_component component, const std::string& text) {
  if (component != 0) {
    wy_component_set_str(ctx, component, WY_PROP_TEXT, text.data(),
                         static_cast<uint32_t>(text.size()));
  }
}

bool ReadRectArray(const wenyi::mcp::JsonValue* value, wy_rect* out) {
  if (value == nullptr || !value->IsArray() || value->array.size() != 4) {
    return false;
  }
  for (size_t index = 0; index < 4; ++index) {
    if (!value->array[index].IsNumber() || !std::isfinite(value->array[index].number)) {
      return false;
    }
  }
  out->x = static_cast<float>(value->array[0].number);
  out->y = static_cast<float>(value->array[1].number);
  out->w = static_cast<float>(value->array[2].number);
  out->h = static_cast<float>(value->array[3].number);
  return true;
}

std::vector<GraphNodeInfo> ParseGraphNodes(const std::string& response) {
  std::vector<GraphNodeInfo> nodes;
  wenyi::mcp::JsonValue root;
  std::string error;
  if (response.empty() || !wenyi::mcp::ParseJson(response, &root, &error)) {
    return nodes;
  }
  const wenyi::mcp::JsonValue* result = root.Find("result");
  const wenyi::mcp::JsonValue* data =
      result == nullptr ? nullptr : result->Find("data");
  const wenyi::mcp::JsonValue* array =
      data == nullptr ? nullptr : data->Find("nodes");
  if (array == nullptr || !array->IsArray()) {
    return nodes;
  }
  for (const wenyi::mcp::JsonValue& item : array->array) {
    if (!item.IsObject()) {
      continue;
    }
    GraphNodeInfo node;
    int64_t number = 0;
    if (!wenyi::mcp::GetInt64(item, "id", &number) || number <= 0) {
      continue;
    }
    node.id = static_cast<uint64_t>(number);
    number = 0;
    if (wenyi::mcp::GetInt64(item, "parent", &number) && number > 0) {
      node.parent = static_cast<uint64_t>(number);
    }
    wenyi::mcp::GetString(item, "kind", &node.kind);
    wenyi::mcp::GetString(item, "debug_name", &node.debug_name);
    wenyi::mcp::GetBool(item, "visible", &node.visible);
    ReadRectArray(item.Find("layout"), &node.layout);
    nodes.push_back(std::move(node));
  }
  for (GraphNodeInfo& node : nodes) {
    uint64_t parent = node.parent;
    int depth = 0;
    while (parent != 0 && depth < 64) {
      bool found = false;
      for (const GraphNodeInfo& candidate : nodes) {
        if (candidate.id == parent) {
          parent = candidate.parent;
          found = true;
          break;
        }
      }
      if (!found) {
        break;
      }
      ++depth;
    }
    node.depth = depth;
  }
  return nodes;
}

std::vector<OverdrawRect> ParseDisplayRects(const std::string& response) {
  std::vector<OverdrawRect> rects;
  wenyi::mcp::JsonValue root;
  std::string error;
  if (response.empty() || !wenyi::mcp::ParseJson(response, &root, &error)) {
    return rects;
  }
  const wenyi::mcp::JsonValue* result = root.Find("result");
  const wenyi::mcp::JsonValue* data =
      result == nullptr ? nullptr : result->Find("data");
  const wenyi::mcp::JsonValue* commands =
      data == nullptr ? nullptr : data->Find("commands");
  if (commands == nullptr || !commands->IsArray()) {
    return rects;
  }
  for (const wenyi::mcp::JsonValue& command : commands->array) {
    if (!command.IsObject()) {
      continue;
    }
    std::string kind;
    if (!wenyi::mcp::GetString(command, "kind", &kind) || kind != "rect") {
      continue;
    }
    OverdrawRect item;
    if (!ReadRectArray(command.Find("rect"), &item.rect)) {
      continue;
    }
    const wenyi::mcp::JsonValue* state = command.Find("state");
    if (state != nullptr && state->IsObject()) {
      double opacity = 1.0;
      if (state->Find("opacity") != nullptr &&
          state->Find("opacity")->IsNumber()) {
        opacity = state->Find("opacity")->number;
      }
      if (std::isfinite(opacity)) {
        item.opacity = static_cast<float>(std::clamp(opacity, 0.0, 1.0));
      }
    }
    rects.push_back(item);
  }
  return rects;
}

wy_color DepthColor(int depth, uint8_t alpha) {
  static const wy_color kPalette[] = {
      {93, 173, 255, 255},  {255, 179, 71, 255},  {126, 217, 87, 255},
      {244, 114, 182, 255}, {150, 170, 255, 255}, {255, 214, 102, 255},
      {100, 220, 220, 255}, {220, 150, 255, 255}};
  wy_color color = kPalette[static_cast<size_t>(depth < 0 ? 0 : depth) %
                            (sizeof(kPalette) / sizeof(kPalette[0]))];
  color.a = alpha;
  return color;
}

void DrawCanvasText(wy_canvas* canvas, const std::string& text, float x, float y,
                    float size, wy_color color) {
  if (text.empty() || canvas == nullptr) {
    return;
  }
  wy_text_style style = {};
  wy_text_style_init(&style);
  style.size = size;
  style.color = color;
  wy_canvas_draw_text(canvas, text.c_str(), static_cast<uint32_t>(text.size()),
                      wy_point{x, y}, &style);
}

void DrawOutline(wy_canvas* canvas, const wy_rect& rect, wy_color color, float width) {
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, rect, 0.0f, 0.0f);
  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.width = width;
  stroke.color = color;
  wy_canvas_stroke(canvas, &stroke);
}

void DrawBoxView(wy_canvas* canvas, Gui* gui, float width, float height) {
  const std::vector<GraphNodeInfo> nodes = ParseGraphNodes(gui->scene_response);
  if (nodes.empty()) {
    DrawCanvasText(canvas, "no scene nodes available", 12.0f, 22.0f, 12.0f,
                   wy_color{180, 190, 205, 255});
    return;
  }
  float source_width = 1.0f;
  float source_height = 1.0f;
  for (const GraphNodeInfo& node : nodes) {
    if (node.parent == 0 && node.layout.w > 0.0f && node.layout.h > 0.0f) {
      source_width = node.layout.w;
      source_height = node.layout.h;
      break;
    }
  }
  if (source_width <= 1.0f || source_height <= 1.0f) {
    for (const GraphNodeInfo& node : nodes) {
      source_width = std::max(source_width, node.layout.x + node.layout.w);
      source_height = std::max(source_height, node.layout.y + node.layout.h);
    }
  }
  const float scale = std::min((width - 16.0f) / source_width,
                               (height - 16.0f) / source_height);
  const float draw_scale = scale > 0.0f ? scale : 1.0f;
  const float offset_x = (width - source_width * draw_scale) * 0.5f;
  const float offset_y = (height - source_height * draw_scale) * 0.5f;
  for (const GraphNodeInfo& node : nodes) {
    if (!node.visible || node.layout.w <= 0.0f || node.layout.h <= 0.0f) {
      continue;
    }
    wy_rect dst = {
        offset_x + node.layout.x * draw_scale,
        offset_y + node.layout.y * draw_scale,
        node.layout.w * draw_scale,
        node.layout.h * draw_scale};
    dst.w = std::max(dst.w, 1.0f);
    dst.h = std::max(dst.h, 1.0f);
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, dst, 0.0f, 0.0f);
    wy_canvas_fill(canvas, DepthColor(node.depth, 46), WY_FILL_NONZERO);
    DrawOutline(canvas, dst, DepthColor(node.depth, 255), 2.0f);
    if (dst.w > 30.0f && dst.h > 13.0f) {
      std::string label = node.debug_name.empty() ? node.kind : node.debug_name;
      if (label.size() > 28) {
        label.resize(28);
      }
      DrawCanvasText(canvas, label, dst.x + 3.0f, dst.y + 12.0f, 10.0f,
                     wy_color{235, 240, 248, 255});
    }
  }
}

void DrawTreeView(wy_canvas* canvas, Gui* gui, float width, float height) {
  std::vector<GraphNodeInfo> nodes = ParseGraphNodes(gui->scene_response);
  if (nodes.empty()) {
    DrawCanvasText(canvas, "no scene tree available", 12.0f, 22.0f, 12.0f,
                   wy_color{180, 190, 205, 255});
    return;
  }
  std::sort(nodes.begin(), nodes.end(), [](const GraphNodeInfo& a, const GraphNodeInfo& b) {
    if (a.depth != b.depth) {
      return a.depth < b.depth;
    }
    return a.id < b.id;
  });
  const float row_height = 15.0f;
  const size_t max_rows =
      static_cast<size_t>(std::max(1.0f, (height - 6.0f) / row_height));
  float y = 6.0f;
  for (size_t index = 0; index < nodes.size() && index < max_rows; ++index) {
    const GraphNodeInfo& node = nodes[index];
    const float x = 12.0f + static_cast<float>(node.depth) * 18.0f;
    const wy_color color = DepthColor(node.depth, 255);
    if (node.depth > 0 && x > 22.0f) {
      wy_canvas_begin_path(canvas);
      wy_canvas_move_to(canvas, x - 12.0f, y + 5.5f);
      wy_canvas_line_to(canvas, x - 3.0f, y + 5.5f);
      wy_stroke stroke = {};
      stroke.struct_size = sizeof(stroke);
      stroke.width = 1.0f;
      stroke.color = DepthColor(node.depth, 170);
      wy_canvas_stroke(canvas, &stroke);
    }
    wy_canvas_begin_path(canvas);
    wy_canvas_rect(canvas, wy_rect{x, y, 8.0f, 8.0f}, 1.0f, 1.0f);
    wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
    std::string label = node.kind;
    if (!node.debug_name.empty()) {
      label += " ";
      label += node.debug_name;
    }
    if (label.size() > 58) {
      label.resize(58);
    }
    DrawCanvasText(canvas, label, x + 13.0f, y + 9.0f, 10.0f,
                   node.visible ? wy_color{230, 236, 244, 255}
                                : wy_color{120, 130, 145, 255});
    y += row_height;
  }
  if (nodes.size() > max_rows) {
    DrawCanvasText(canvas, "... " + std::to_string(nodes.size() - max_rows) +
                               " more nodes", width - 120.0f, height - 5.0f, 9.0f,
                   wy_color{180, 190, 205, 255});
  }
}

void DrawOverdrawView(wy_canvas* canvas, Gui* gui, float width, float height) {
  const std::vector<OverdrawRect> rects = ParseDisplayRects(gui->display_response);
  if (rects.empty()) {
    DrawCanvasText(canvas, "no display rect commands available", 12.0f, 22.0f, 12.0f,
                   wy_color{180, 190, 205, 255});
    return;
  }
  float source_width = 1.0f;
  float source_height = 1.0f;
  for (const OverdrawRect& item : rects) {
    source_width = std::max(source_width, item.rect.x + item.rect.w);
    source_height = std::max(source_height, item.rect.y + item.rect.h);
  }
  const int columns = 48;
  const int rows = 14;
  std::vector<int> counts(static_cast<size_t>(columns * rows), 0);
  for (const OverdrawRect& item : rects) {
    if (item.rect.w <= 0.0f || item.rect.h <= 0.0f || item.opacity <= 0.0f) {
      continue;
    }
    const int c0 = std::clamp(static_cast<int>(std::floor(item.rect.x / source_width *
                                                           columns)),
                              0, columns - 1);
    const int c1 = std::clamp(static_cast<int>(std::ceil((item.rect.x + item.rect.w) /
                                                          source_width * columns)) - 1,
                              0, columns - 1);
    const int r0 = std::clamp(static_cast<int>(std::floor(item.rect.y / source_height *
                                                           rows)),
                              0, rows - 1);
    const int r1 = std::clamp(static_cast<int>(std::ceil((item.rect.y + item.rect.h) /
                                                          source_height * rows)) - 1,
                              0, rows - 1);
    for (int row = r0; row <= r1; ++row) {
      for (int column = c0; column <= c1; ++column) {
        counts[static_cast<size_t>(row * columns + column)] += 1;
      }
    }
  }
  int max_count = 0;
  for (int count : counts) {
    max_count = std::max(max_count, count);
  }
  const float label_space = 16.0f;
  const float cell_width = width / static_cast<float>(columns);
  const float cell_height = (height - label_space) / static_cast<float>(rows);
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      const int count = counts[static_cast<size_t>(row * columns + column)];
      wy_color color = {16, 22, 34, 255};
      if (count == 1) {
        color = {36, 150, 120, 255};
      } else if (count == 2) {
        color = {196, 188, 62, 255};
      } else if (count == 3) {
        color = {232, 128, 48, 255};
      } else if (count >= 4) {
        color = {235, 64, 74, 255};
      }
      wy_rect cell = {column * cell_width + 0.5f, row * cell_height + 0.5f,
                      std::max(0.5f, cell_width - 1.0f),
                      std::max(0.5f, cell_height - 1.0f)};
      wy_canvas_begin_path(canvas);
      wy_canvas_rect(canvas, cell, 0.0f, 0.0f);
      wy_canvas_fill(canvas, color, WY_FILL_NONZERO);
    }
  }
  std::string label = "overdraw rects=" + std::to_string(rects.size()) +
                      " max=" + std::to_string(max_count) +
                      " grid=" + std::to_string(columns) + "x" +
                      std::to_string(rows);
  DrawCanvasText(canvas, label, 8.0f, height - 4.0f, 10.0f,
                 wy_color{205, 214, 226, 255});
}

void DrawGraph(Gui* gui) {
  if (gui == nullptr || gui->ctx == nullptr || gui->graph == 0) {
    return;
  }
  wy_canvas* canvas = wy_canvas_begin(gui->ctx, gui->graph);
  if (canvas == nullptr) {
    return;
  }
  const wy_rect layout = wy_node_get_layout(gui->ctx, gui->graph);
  const float width = layout.w > 32.0f ? layout.w : 940.0f;
  const float height = layout.h > 32.0f ? layout.h : 250.0f;
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{0.0f, 0.0f, width, height}, 0.0f, 0.0f);
  wy_canvas_fill(canvas, wy_color{10, 14, 22, 255}, WY_FILL_NONZERO);
  if (gui->graphical_mode == "tree") {
    DrawTreeView(canvas, gui, width, height);
  } else if (gui->graphical_mode == "overdraw") {
    DrawOverdrawView(canvas, gui, width, height);
  } else {
    DrawBoxView(canvas, gui, width, height);
  }
  (void)wy_canvas_end(canvas);
}

void PumpWindow(void* user) {
  auto* gui = static_cast<Gui*>(user);
  // Do not dispatch input while a synchronous protocol request is in flight:
  // a key handler that starts another request would re-enter the client.
  if (gui != nullptr && gui->window != nullptr && !gui->in_request) {
    wy_window_pump_events(gui->window, nullptr, nullptr);
  }
}

bool Request(Gui* gui, const std::string& command, std::string* response) {
  gui->in_request = true;
  const bool result = gui->client.Request(command, response, 2000, &PumpWindow, gui);
  gui->in_request = false;
  return result;
}

std::string SnapshotCommand(size_t view) {
  const View& selected = kViews[view];
  if (std::strcmp(selected.kind, "debug") == 0) {
    return "{\"command\":\"debug.state\"}";
  }
  return std::string("{\"command\":\"snapshot\",\"kind\":\"") + selected.kind +
         "\",\"category\":\"" + selected.category + "\"}";
}

void Refresh(Gui* gui) {
  if (gui->ctx == nullptr) {
    return;
  }
  std::string response;
  std::string state_response;
  std::string body = "disconnected";
  if (Request(gui, SnapshotCommand(gui->view), &response)) {
    gui->last_response = response;
    body = Pretty(ExtractResult(response), 8000);
    if (gui->view == 0) {
      gui->scene_response = response;
    } else if (gui->view == 2) {
      gui->display_response = response;
    }
  } else {
    body = "protocol query failed";
  }
  if (gui->view != 0) {
    if (!Request(gui, "{\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"scene\"}",
                 &gui->scene_response)) {
      gui->scene_response.clear();
    }
  }
  if (gui->view != 2) {
    if (!Request(gui, "{\"command\":\"snapshot\",\"kind\":\"core\",\"category\":\"display\"}",
                 &gui->display_response)) {
      gui->display_response.clear();
    }
  }
  std::string state = "?";
  if (Request(gui, "{\"command\":\"debug.state\"}", &state_response)) {
    if (state_response.find("\"paused\":true") != std::string::npos) {
      state = "paused";
    } else {
      state = "running";
    }
  }
  const View& selected = kViews[gui->view];
  const std::string header = std::string("wenyi inspector  ") + selected.kind + "." +
                             selected.category + "  [" + state + "]  graph:" +
                             gui->graphical_mode +
                             "  Up/Down view  G graph  1/2/3  P pause  R resume  S step  C capture  B bundle  Q quit";
  SetText(gui->ctx, gui->header, header);
  SetText(gui->ctx, gui->content, body);
  DrawGraph(gui);
  wy_context_request_frame(gui->ctx);
}

int Compute(wy_context* ctx) {
  return static_cast<int>(wy_context_commit(ctx, WY_COMMIT_FORCE));
}

int KeyHandler(void* user, const wy_event* event) {
  auto* gui = static_cast<Gui*>(user);
  if (gui == nullptr || event == nullptr || event->type != WY_EVENT_KEY_DOWN) {
    return WY_EVENT_CONTINUE;
  }
  bool changed = false;
  switch (event->key) {
    case WY_KEY_UP:
      if (gui->view > 0) {
        --gui->view;
        changed = true;
      }
      break;
    case WY_KEY_DOWN:
      if (gui->view + 1 < sizeof(kViews) / sizeof(kViews[0])) {
        ++gui->view;
        changed = true;
      }
      break;
    default:
      break;
  }
  if (event->key == 'G' || event->key == 'g') {
    if (gui->graphical_mode == "boxes") {
      gui->graphical_mode = "tree";
    } else if (gui->graphical_mode == "tree") {
      gui->graphical_mode = "overdraw";
    } else {
      gui->graphical_mode = "boxes";
    }
    changed = true;
  } else if (event->key == '1') {
    gui->graphical_mode = "boxes";
    changed = true;
  } else if (event->key == '2') {
    gui->graphical_mode = "tree";
    changed = true;
  } else if (event->key == '3') {
    gui->graphical_mode = "overdraw";
    changed = true;
  }
  if (event->key == 'P' || event->key == 'p') {
    std::string response;
    Request(gui, "{\"command\":\"debug.pause\"}", &response);
    changed = true;
  } else if (event->key == 'R' || event->key == 'r') {
    std::string response;
    Request(gui, "{\"command\":\"debug.resume\"}", &response);
    changed = true;
  } else if (event->key == 'S' || event->key == 's') {
    std::string response;
    Request(gui, "{\"command\":\"debug.step\",\"kind\":\"frame\"}", &response);
    changed = true;
  } else if (event->key == 'C' || event->key == 'c') {
    std::string response;
    Request(gui, "{\"command\":\"capture\",\"path\":\"inspector_capture.bmp\"}", &response);
  } else if (event->key == 'B' || event->key == 'b') {
    std::string response;
    Request(gui, "{\"command\":\"bundle.write\",\"path\":\"inspector_bundle\"}", &response);
  } else if (event->key == 'Q' || event->key == 'q') {
    gui->quit = true;
  }
  if (changed) {
    Refresh(gui);
    wy_context_request_frame(gui->ctx);
  }
  return WY_EVENT_CONTINUE;
}

wy_component MakeComponent(wy_context* ctx, uint32_t type, wy_node parent, const char* name) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = type;
  desc.parent = parent;
  desc.debug_name = Str(name);
  wy_component component = 0;
  if (wy_component_create(ctx, &desc, &component) != WY_OK) {
    return 0;
  }
  return component;
}

bool BuildUi(Gui* gui) {
  gui->root = wy_context_root(gui->ctx);
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{8, 12, 20, 255};
  root_style.display = WY_DISPLAY_COLUMN;
  root_style.padding[0] = 8;
  root_style.padding[1] = 8;
  root_style.padding[2] = 8;
  root_style.padding[3] = 8;
  root_style.gap = 6;
  wy_node_set_style(gui->ctx, gui->root, &root_style);
  wy_a11y_info a11y = {};
  a11y.struct_size = sizeof(a11y);
  a11y.role = WY_A11Y_ROLE_GROUP;
  a11y.flags = WY_A11Y_FOCUSABLE;
  a11y.name = "Inspector";
  wy_node_set_a11y(gui->ctx, gui->root, &a11y);
  wy_node_set_focus(gui->ctx, gui->root, 1);
  wy_node_on_event(gui->ctx, gui->root, WY_EVENT_MASK(WY_EVENT_KEY_DOWN), &KeyHandler, gui);

  gui->header = MakeComponent(gui->ctx, WY_TYPE_TEXT, gui->root, "inspector.header");
  if (gui->header == 0) {
    return false;
  }
  wy_style header_style = {};
  wy_style_init(&header_style, sizeof(header_style));
  header_style.height.kind = WY_LENGTH_PX;
  header_style.height.value = 44.0f;
  wy_component_set_style(gui->ctx, gui->header, &header_style);
  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 11.0f;
  text_style.color = wy_color{180, 210, 255, 255};
  wy_component_set_text_style(gui->ctx, gui->header, &text_style);

  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  canvas_desc.style.width.kind = WY_LENGTH_PERCENT;
  canvas_desc.style.width.value = 100.0f;
  canvas_desc.style.height.kind = WY_LENGTH_PX;
  canvas_desc.style.height.value = 250.0f;
  canvas_desc.style.background = wy_color{10, 14, 22, 255};
  gui->graph = wy_canvas_create(gui->ctx, gui->root, &canvas_desc);
  if (gui->graph == 0) {
    return false;
  }
  wy_node_set_debug_name(gui->ctx, gui->graph, "inspector.graph");

  const wy_component scroll = MakeComponent(gui->ctx, WY_TYPE_SCROLL_AREA, gui->root, "inspector.scroll");
  if (scroll == 0) {
    return false;
  }
  wy_style scroll_style = {};
  wy_style_init(&scroll_style, sizeof(scroll_style));
  scroll_style.flex_grow = 1.0f;
  scroll_style.height.kind = WY_LENGTH_PX;
  scroll_style.height.value = 280.0f;
  wy_component_set_style(gui->ctx, scroll, &scroll_style);
  gui->content = MakeComponent(gui->ctx, WY_TYPE_TEXT, scroll, "inspector.content");
  if (gui->content == 0) {
    return false;
  }
  wy_text_style content_style = {};
  wy_text_style_init(&content_style);
  content_style.size = 12.0f;
  content_style.color = wy_color{230, 235, 244, 255};
  wy_component_set_text_style(gui->ctx, gui->content, &content_style);
  return true;
}

bool CreateWindow(Gui* gui, bool hidden, int32_t width, int32_t height) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 0;
  config.renderer = WY_RENDERER_SOFTWARE;
  gui->ctx = wy_context_create(&config);
  if (gui->ctx == nullptr) {
    return false;
  }
  wy_window_desc desc = {};
  desc.struct_size = sizeof(desc);
  desc.title = "wenyi inspector";
  desc.width = width;
  desc.height = height;
  desc.resizable = 1;
  desc.hidden = hidden ? 1 : 0;
  if (wy_window_create(gui->ctx, &desc, &gui->window) != WY_OK) {
    return false;
  }
  return BuildUi(gui);
}

void DestroyGui(Gui* gui) {
  gui->client.Close();
  if (gui->window != nullptr) {
    wy_window_destroy(gui->window);
    gui->window = nullptr;
  }
  if (gui->ctx != nullptr) {
    wy_context_destroy(gui->ctx);
    gui->ctx = nullptr;
  }
}

}  // namespace

int main(int argc, char** argv) {
#ifndef _WIN32
  (void)argc;
  (void)argv;
  return 77;
#else
  std::string pipe;
  std::string smoke_path;
  std::string graphical_mode = "boxes";
  bool smoke = false;
  int frames = 0;
  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--pipe" && index + 1 < argc) {
      pipe = argv[++index];
    } else if (argument == "--smoke" && index + 1 < argc) {
      smoke_path = argv[++index];
      smoke = true;
    } else if (argument == "--graphical-view" && index + 1 < argc) {
      graphical_mode = argv[++index];
    } else if (argument == "--frames" && index + 1 < argc) {
      frames = std::atoi(argv[++index]);
    } else if (argument == "--help" || argument == "-h") {
      std::printf(
          "usage: wenyi_inspector_gui --pipe NAME [--smoke BMP] [--frames N] "
          "[--graphical-view boxes|tree|overdraw]\n");
      return 0;
    }
  }
  if (pipe.empty()) {
    std::fprintf(stderr, "inspector_gui: --pipe is required\n");
    return 2;
  }
  if (graphical_mode != "boxes" && graphical_mode != "tree" &&
      graphical_mode != "overdraw") {
    std::fprintf(stderr, "inspector_gui: invalid --graphical-view\n");
    return 2;
  }
  Gui gui;
  gui.smoke = smoke;
  gui.graphical_mode = graphical_mode;
  if (!CreateWindow(&gui, smoke, 980, 680)) {
    std::fprintf(stderr, "inspector_gui: window/context unavailable\n");
    DestroyGui(&gui);
    return 77;
  }
  if (!gui.client.Connect(pipe, 4000)) {
    std::fprintf(stderr, "inspector_gui: target pipe connect failed\n");
    DestroyGui(&gui);
    return 4;
  }
  Refresh(&gui);
  Compute(gui.ctx);
  if (smoke) {
    // Query every view once so the frontend exercises the complete shared
    // protocol, then render one real frame and capture it.
    for (size_t view = 0; view < sizeof(kViews) / sizeof(kViews[0]); ++view) {
      std::string response;
      Request(&gui, SnapshotCommand(view), &response);
    }
    gui.view = 0;
    Refresh(&gui);
    wy_context_frame(gui.ctx, 1.0 / 60.0);
    const wy_status present = wy_context_present(gui.ctx);
    const wy_status capture = wy_context_capture_bmp(gui.ctx, smoke_path.c_str());
    DestroyGui(&gui);
    if (capture != WY_OK) {
      std::fprintf(stderr, "inspector_gui: capture failed\n");
      return 1;
    }
    if (present != WY_OK) {
      std::fprintf(stderr, "inspector_gui: present failed\n");
      return 1;
    }
    return 0;
  }
  int frame_count = 0;
  while (!gui.quit && (frames == 0 || frame_count < frames)) {
    wy_window_pump_events(gui.window, nullptr, nullptr);
    wy_context_frame(gui.ctx, 1.0 / 60.0);
    wy_context_present(gui.ctx);
    ++frame_count;
    if ((frame_count % 30) == 0) {
      Refresh(&gui);
    }
  }
  DestroyGui(&gui);
  return 0;
#endif
}
