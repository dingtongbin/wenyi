// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "wenyi/wenyi_diagnostics.h"

namespace wenyi {
namespace {

const char* KindName(wy_node_kind kind) {
  switch (kind) {
    case WY_NODE_BOX:
      return "box";
    case WY_NODE_TEXT:
      return "text";
    case WY_NODE_CANVAS:
      return "canvas";
    case WY_NODE_IMAGE:
      return "image";
    case WY_NODE_VIEW3D:
      return "view3d";
  }
  return "unknown";
}

std::string EscapeJson(const std::string& input) {
  std::string out;
  out.reserve(input.size() + 8);
  for (const unsigned char ch : input) {
    switch (ch) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (ch < 0x20) {
          static const char kHex[] = "0123456789abcdef";
          out += "\\u00";
          out += kHex[(ch >> 4) & 0x0f];
          out += kHex[ch & 0x0f];
        } else {
          out += static_cast<char>(ch);
        }
        break;
    }
  }
  return out;
}

void AppendColor(std::ostringstream& out, const wy_color& color) {
  out << "[" << static_cast<int>(color.r) << "," << static_cast<int>(color.g) << ","
      << static_cast<int>(color.b) << "," << static_cast<int>(color.a) << "]";
}

void AppendLength(std::ostringstream& out, const wy_length& length) {
  out << "[" << length.kind << "," << length.value << "]";
}

void AppendStyle(std::ostringstream& out, const wy_style& style) {
  out << "{\"display\":" << style.display << ",\"position\":" << style.position
      << ",\"box_sizing\":" << style.box_sizing << ",\"width\":";
  AppendLength(out, style.width);
  out << ",\"height\":";
  AppendLength(out, style.height);
  out << ",\"left\":";
  AppendLength(out, style.left);
  out << ",\"top\":";
  AppendLength(out, style.top);
  out << ",\"right\":";
  AppendLength(out, style.right);
  out << ",\"bottom\":";
  AppendLength(out, style.bottom);
  out << ",\"min_width\":";
  AppendLength(out, style.min_width);
  out << ",\"min_height\":";
  AppendLength(out, style.min_height);
  out << ",\"max_width\":";
  AppendLength(out, style.max_width);
  out << ",\"max_height\":";
  AppendLength(out, style.max_height);
  out << ",\"margin\":[" << style.margin[0] << "," << style.margin[1] << "," << style.margin[2]
      << "," << style.margin[3] << "],\"padding\":[" << style.padding[0] << "," << style.padding[1]
      << "," << style.padding[2] << "," << style.padding[3] << "],\"border_width\":["
      << style.border_width[0] << "," << style.border_width[1] << "," << style.border_width[2]
      << "," << style.border_width[3] << "],\"background\":";
  AppendColor(out, style.background);
  out << ",\"border_color\":";
  AppendColor(out, style.border_color);
  out << ",\"border_radius\":[" << style.border_radius[0] << "," << style.border_radius[1] << ","
      << style.border_radius[2] << "," << style.border_radius[3] << "],\"gap\":" << style.gap
      << ",\"flex_grow\":" << style.flex_grow << ",\"flex_shrink\":" << style.flex_shrink
      << ",\"flex_basis\":";
  AppendLength(out, style.flex_basis);
  out << ",\"align_items\":" << style.align_items << ",\"align_self\":" << style.align_self
      << ",\"justify_content\":" << style.justify_content << ",\"overflow_x\":" << style.overflow_x
      << ",\"overflow_y\":" << style.overflow_y << ",\"opacity\":" << style.opacity
      << ",\"z_index\":" << style.z_index << ",\"transform\":[" << style.transform[0] << ","
      << style.transform[1] << "," << style.transform[2] << "," << style.transform[3] << ","
      << style.transform[4] << "," << style.transform[5] << "],\"blend_mode\":" << style.blend_mode
      << ",\"blur_radius\":" << style.blur_radius << ",\"shadow_color\":";
  AppendColor(out, style.shadow_color);
  out << ",\"shadow_offset\":[" << style.shadow_offset_x << "," << style.shadow_offset_y
      << "],\"shadow_blur\":" << style.shadow_blur << ",\"ambient_shadow_color\":";
  AppendColor(out, style.shadow_ambient_color);
  out << ",\"ambient_shadow_offset\":[" << style.shadow_ambient_offset_x << ","
      << style.shadow_ambient_offset_y << "],\"ambient_shadow_blur\":" << style.shadow_ambient_blur
      << ",\"transition_duration_ms\":" << style.transition_duration_ms
      << ",\"transition_delay_ms\":" << style.transition_delay_ms
      << ",\"transition_easing\":" << style.transition_easing
      << ",\"transition_properties\":" << style.transition_properties
      << ",\"transition_flags\":" << style.transition_flags << "}";
}

void AppendTextStyle(std::ostringstream& out, const wy_text_style& style) {
  const char* family_end =
      static_cast<const char*>(std::memchr(style.font_family, '\0', WY_FONT_FAMILY_MAX));
  const std::string family(
      style.font_family, family_end != nullptr ? static_cast<size_t>(family_end - style.font_family)
                                               : static_cast<size_t>(WY_FONT_FAMILY_MAX));
  out << "{\"size\":" << style.size << ",\"line_height\":" << style.line_height << ",\"color\":";
  AppendColor(out, style.color);
  out << ",\"align\":" << style.align << ",\"wrap\":" << style.wrap
      << ",\"letter_spacing\":" << style.letter_spacing << ",\"font_family\":\""
      << EscapeJson(family) << "\",\"font_weight\":" << style.font_weight
      << ",\"font_style\":" << style.font_style << "}";
}

void AppendNode(std::ostringstream& out, const wy_context* ctx, wy_node id) {
  const Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  out << "{";
  out << "\"id\":" << node->id;
  out << ",\"parent\":" << node->parent;
  out << ",\"kind\":\"" << KindName(node->kind) << "\"";
  out << ",\"debug_name\":\"" << EscapeJson(node->DebugName()) << "\"";
  out << ",\"visible\":" << (node->visible ? "true" : "false");
  out << ",\"enabled\":" << (node->enabled ? "true" : "false");
  out << ",\"focused\":" << (node->focused ? "true" : "false");
  out << ",\"dirty\":" << (node->dirty ? "true" : "false");
  out << ",\"lazy\":" << static_cast<int>(node->lazy_policy);
  out << ",\"lazy_margin\":" << node->lazy_margin;
  out << ",\"layout\":[" << node->layout.x << "," << node->layout.y << "," << node->layout.w << ","
      << node->layout.h << "]";
  out << ",\"estimated\":[" << node->estimated_width << "," << node->estimated_height << "]";
  out << ",\"style\":";
  AppendStyle(out, node->style);
  out << ",\"text_style\":";
  AppendTextStyle(out, ToPublicTextStyle(*node));
  out << ",\"paint\":{\"canvas_commands\":" << node->Extras().canvas.size()
      << ",\"image_texture\":" << node->Extras().texture << ",\"image_src\":["
      << node->Extras().image_src.x << "," << node->Extras().image_src.y << ","
      << node->Extras().image_src.w << "," << node->Extras().image_src.h
      << "],\"image_fit\":" << static_cast<int>(node->Extras().image_fit)
      << ",\"view3d_instances\":" << node->Extras().view3d_instances.size() << "}";
  out << ",\"text\":\"" << EscapeJson(node->text) << "\"";
  out << ",\"children\":[";
  for (size_t i = 0; i < node->children.size(); ++i) {
    if (i != 0) {
      out << ",";
    }
    out << node->children[i];
  }
  out << "]";
  out << "}";
}

std::string NodePath(const wy_context* ctx, const Node& node, wy_node scope_root) {
  std::vector<std::string> segments;
  const Node* current = &node;
  for (uint32_t depth = 0; current != nullptr && depth < 4096; ++depth) {
    const std::string& debug_name = current->DebugName();
    segments.push_back(debug_name.empty() ? "#" + std::to_string(current->id) : debug_name);
    if (current->id == scope_root || current->parent == 0) {
      break;
    }
    current = FindNode(ctx, current->parent);
  }
  std::string path;
  for (auto it = segments.rbegin(); it != segments.rend(); ++it) {
    if (!path.empty()) {
      path.push_back('/');
    }
    path += *it;
  }
  return path;
}

void AppendSummaryStyle(std::ostringstream& out, const wy_style& style) {
  out << "{\"display\":" << style.display << ",\"position\":" << style.position << ",\"width\":";
  AppendLength(out, style.width);
  out << ",\"height\":";
  AppendLength(out, style.height);
  out << ",\"margin\":[" << style.margin[0] << "," << style.margin[1] << "," << style.margin[2]
      << "," << style.margin[3] << "],\"padding\":[" << style.padding[0] << "," << style.padding[1]
      << "," << style.padding[2] << "," << style.padding[3] << "],\"gap\":" << style.gap
      << ",\"background\":";
  AppendColor(out, style.background);
  out << ",\"border_color\":";
  AppendColor(out, style.border_color);
  out << ",\"border_width\":[" << style.border_width[0] << "," << style.border_width[1] << ","
      << style.border_width[2] << "," << style.border_width[3] << "],\"border_radius\":["
      << style.border_radius[0] << "," << style.border_radius[1] << "," << style.border_radius[2]
      << "," << style.border_radius[3] << "],\"flex_grow\":" << style.flex_grow
      << ",\"flex_shrink\":" << style.flex_shrink << ",\"align_items\":" << style.align_items
      << ",\"justify_content\":" << style.justify_content << ",\"overflow_x\":" << style.overflow_x
      << ",\"overflow_y\":" << style.overflow_y << ",\"opacity\":" << style.opacity
      << ",\"z_index\":" << style.z_index << "}";
}

void AppendSummaryNode(std::ostringstream& out, const wy_context* ctx, wy_node id,
                       wy_node scope_root) {
  const Node* node = FindNode(ctx, id);
  if (node == nullptr) {
    return;
  }
  out << "{";
  out << "\"id\":" << node->id;
  out << ",\"parent\":" << node->parent;
  out << ",\"kind\":\"" << KindName(node->kind) << "\"";
  out << ",\"debug_name\":\"" << EscapeJson(node->DebugName()) << "\"";
  out << ",\"path\":\"" << EscapeJson(NodePath(ctx, *node, scope_root)) << "\"";
  out << ",\"visible\":" << (node->visible ? "true" : "false");
  out << ",\"enabled\":" << (node->enabled ? "true" : "false");
  out << ",\"focused\":" << (node->focused ? "true" : "false");
  out << ",\"layout\":[" << node->layout.x << "," << node->layout.y << "," << node->layout.w << ","
      << node->layout.h << "]";
  out << ",\"style\":";
  AppendSummaryStyle(out, node->style);
  out << ",\"text\":\"" << EscapeJson(node->text) << "\"";
  out << ",\"children\":[";
  for (size_t i = 0; i < node->children.size(); ++i) {
    if (i != 0) {
      out << ",";
    }
    out << node->children[i];
  }
  out << "]";
  out << "}";
}

bool NodeMatchesTreeFilter(const Node& node, const TreeDumpOptions& options) {
  if (!options.debug_name.empty() && node.DebugName() != options.debug_name) {
    return false;
  }
  if (!options.debug_name_prefix.empty() &&
      node.DebugName().compare(0, options.debug_name_prefix.size(), options.debug_name_prefix) !=
          0) {
    return false;
  }
  if (options.kind_mask != 0) {
    const uint32_t kind_bit = 1u << static_cast<uint32_t>(node.kind);
    if ((options.kind_mask & kind_bit) == 0) {
      return false;
    }
  }
  return true;
}

void CollectSubtreeNodes(const wy_context* ctx, wy_node root, std::vector<wy_node>* ids) {
  if (ctx == nullptr || root == 0) {
    return;
  }
  std::vector<wy_node> stack;
  stack.push_back(root);
  while (!stack.empty()) {
    const wy_node id = stack.back();
    stack.pop_back();
    const Node* node = FindNode(ctx, id);
    if (node == nullptr) {
      continue;
    }
    ids->push_back(id);
    for (auto it = node->children.rbegin(); it != node->children.rend(); ++it) {
      stack.push_back(*it);
    }
  }
}

void CollectFilteredSubtreeNodes(const wy_context* ctx, wy_node scope_root,
                                 const TreeDumpOptions& options, std::vector<wy_node>* ids) {
  if (ctx == nullptr || scope_root == 0) {
    return;
  }
  std::vector<std::pair<wy_node, bool>> stack;
  stack.emplace_back(scope_root, false);
  while (!stack.empty()) {
    const auto [id, ancestor_selected] = stack.back();
    stack.pop_back();
    const Node* node = FindNode(ctx, id);
    if (node == nullptr) {
      continue;
    }
    const bool selected = ancestor_selected || NodeMatchesTreeFilter(*node, options);
    if (selected) {
      ids->push_back(id);
    }
    for (auto it = node->children.rbegin(); it != node->children.rend(); ++it) {
      stack.emplace_back(*it, selected);
    }
  }
}

std::string PrettyJson(const std::string& compact, uint32_t indent) {
  std::string out;
  out.reserve(compact.size() + compact.size() / 4);
  int depth = 0;
  bool in_string = false;
  bool escaped = false;
  auto append_indent = [&]() { out.append(static_cast<size_t>(depth) * indent, ' '); };
  for (size_t index = 0; index < compact.size(); ++index) {
    const char ch = compact[index];
    if (in_string) {
      out.push_back(ch);
      if (escaped) {
        escaped = false;
      } else if (ch == '\\') {
        escaped = true;
      } else if (ch == '"') {
        in_string = false;
      }
      continue;
    }
    switch (ch) {
      case '"':
        in_string = true;
        out.push_back(ch);
        break;
      case '{':
      case '[': {
        out.push_back(ch);
        const bool empty =
            index + 1 < compact.size() &&
            ((ch == '{' && compact[index + 1] == '}') || (ch == '[' && compact[index + 1] == ']'));
        if (!empty) {
          ++depth;
          out.push_back('\n');
          append_indent();
        }
        break;
      }
      case '}':
      case ']': {
        const bool empty = index > 0 && ((ch == '}' && compact[index - 1] == '{') ||
                                         (ch == ']' && compact[index - 1] == '['));
        if (!empty) {
          --depth;
          out.push_back('\n');
          append_indent();
        }
        out.push_back(ch);
        break;
      }
      case ',':
        out.push_back(ch);
        out.push_back('\n');
        append_indent();
        break;
      case ':':
        out.push_back(':');
        out.push_back(' ');
        break;
      default:
        out.push_back(ch);
        break;
    }
  }
  return out;
}

}  // namespace

const char* PaintKindName(PaintCommandKind kind) {
  switch (kind) {
    case PaintCommandKind::kRect:
      return "rect";
    case PaintCommandKind::kView3D:
      return "view3d";
    case PaintCommandKind::kPath:
      return "path";
    case PaintCommandKind::kImage:
      return "image";
    case PaintCommandKind::kText:
      return "text";
    case PaintCommandKind::kPushClipRect:
      return "push_clip_rect";
    case PaintCommandKind::kPushClipPath:
      return "push_clip_path";
    case PaintCommandKind::kPopClip:
      return "pop_clip";
    case PaintCommandKind::kPushLayer:
      return "push_layer";
    case PaintCommandKind::kPopLayer:
      return "pop_layer";
  }
  return "unknown";
}

void AppendState(std::ostringstream& out, const PaintState& state) {
  out << "{\"transform\":[" << state.transform.m[0] << "," << state.transform.m[1] << ","
      << state.transform.m[2] << "," << state.transform.m[3] << "," << state.transform.m[4] << ","
      << state.transform.m[5] << "],\"opacity\":" << state.opacity << ",\"blend\":" << state.blend
      << ",\"antialias\":" << (state.antialias ? "true" : "false") << ",\"blur\":" << state.blur
      << ",\"shadow_color\":";
  AppendColor(out, state.shadow_color);
  out << ",\"shadow_offset\":[" << state.shadow_offset_x << "," << state.shadow_offset_y
      << "],\"shadow_blur\":" << state.shadow_blur << "}";
}

std::string DumpDisplayList(wy_context* ctx) {
  std::ostringstream out;
  if (ctx == nullptr) {
    return "{\"commands\":[]}";
  }
  const FrameSnapshot* frame = ctx->frame.get();
  std::unique_ptr<FrameSnapshot> local;
  if (frame == nullptr || ctx->dirty) {
    local = BuildFrameSnapshot(ctx);
    frame = local.get();
  }
  out << "{\"frame\":" << (frame == nullptr ? 0 : frame->frame_id)
      << ",\"width\":" << (frame == nullptr ? 0 : frame->width)
      << ",\"height\":" << (frame == nullptr ? 0 : frame->height) << ",\"commands\":[";
  if (frame != nullptr) {
    for (size_t index = 0; index < frame->commands.size(); ++index) {
      if (index != 0) {
        out << ",";
      }
      const PaintCommand& command = frame->commands[index];
      out << "{\"kind\":\"" << PaintKindName(command.kind) << "\"";
      switch (command.kind) {
        case PaintCommandKind::kRect:
          out << ",\"rect\":[" << command.rect.rect.x << "," << command.rect.rect.y << ","
              << command.rect.rect.w << "," << command.rect.rect.h << "],\"color\":";
          AppendColor(out, command.rect.color);
          out << ",\"radius\":[" << command.rect.radius[0] << "," << command.rect.radius[1] << ","
              << command.rect.radius[2] << "," << command.rect.radius[3] << "]";
          break;
        case PaintCommandKind::kPath:
          out << ",\"stroke\":" << (command.path.stroke ? "true" : "false")
              << ",\"fill_rule\":" << command.path.fill_rule << ",\"color\":";
          AppendColor(out, command.path.color);
          out << ",\"width\":" << command.path.stroke_width << ",\"verbs\":[";
          for (size_t verb_index = 0; verb_index < command.path.verbs.size(); ++verb_index) {
            if (verb_index != 0) {
              out << ",";
            }
            const PathVerb& verb = command.path.verbs[verb_index];
            out << "{\"kind\":" << static_cast<int>(verb.kind) << ",\"values\":[" << verb.values[0]
                << "," << verb.values[1] << "," << verb.values[2] << "," << verb.values[3] << ","
                << verb.values[4] << "," << verb.values[5] << "]}";
          }
          out << "]";
          break;
        case PaintCommandKind::kImage:
          out << ",\"texture\":" << command.image.texture << ",\"dst\":[" << command.image.dst.x
              << "," << command.image.dst.y << "," << command.image.dst.w << ","
              << command.image.dst.h << "],\"src\":[" << command.image.src.x << ","
              << command.image.src.y << "," << command.image.src.w << "," << command.image.src.h
              << "],\"tint\":";
          AppendColor(out, command.image.tint);
          break;
        case PaintCommandKind::kText:
          out << ",\"text\":\"" << EscapeJson(command.text.text) << "\",\"position\":["
              << command.text.position.x << "," << command.text.position.y << "]";
          break;
        case PaintCommandKind::kView3D:
          out << ",\"rect\":[" << command.view3d.rect.x << "," << command.view3d.rect.y << ","
              << command.view3d.rect.w << "," << command.view3d.rect.h
              << "],\"instances\":" << command.view3d.instances.size();
          break;
        case PaintCommandKind::kPushClipRect:
          out << ",\"rect\":[" << command.clip.rect_value.x << "," << command.clip.rect_value.y
              << "," << command.clip.rect_value.w << "," << command.clip.rect_value.h << "]";
          break;
        case PaintCommandKind::kPushClipPath:
          out << ",\"fill_rule\":" << command.clip.fill_rule << ",\"verbs\":[";
          for (size_t verb_index = 0; verb_index < command.clip.verbs.size(); ++verb_index) {
            if (verb_index != 0) {
              out << ",";
            }
            const PathVerb& verb = command.clip.verbs[verb_index];
            out << "{\"kind\":" << static_cast<int>(verb.kind) << ",\"values\":[" << verb.values[0]
                << "," << verb.values[1] << "," << verb.values[2] << "," << verb.values[3] << ","
                << verb.values[4] << "," << verb.values[5] << "]}";
          }
          out << "]";
          break;
        case PaintCommandKind::kPushLayer:
          out << ",\"opacity\":" << command.layer.opacity << ",\"blend\":" << command.layer.blend
              << ",\"blur\":" << command.layer.blur;
          break;
        case PaintCommandKind::kPopClip:
        case PaintCommandKind::kPopLayer:
          break;
      }
      if (command.kind == PaintCommandKind::kRect) {
        out << ",\"state\":";
        AppendState(out, command.rect.state);
      } else if (command.kind == PaintCommandKind::kPath) {
        out << ",\"state\":";
        AppendState(out, command.path.state);
      } else if (command.kind == PaintCommandKind::kImage) {
        out << ",\"state\":";
        AppendState(out, command.image.state);
      } else if (command.kind == PaintCommandKind::kText) {
        out << ",\"state\":";
        AppendState(out, command.text.state);
      } else if (command.kind == PaintCommandKind::kView3D) {
        out << ",\"state\":";
        AppendState(out, command.view3d.state);
      }
      out << "}";
    }
  }
  out << "]}";
  return out.str();
}

std::string DumpEvents(const wy_context* ctx) {
  std::ostringstream out;
  out << "{\"events\":[";
  if (ctx != nullptr) {
    for (size_t index = 0; index < ctx->events.size(); ++index) {
      if (index != 0) {
        out << ",";
      }
      const DebugEvent& event = ctx->events[index];
      out << "{\"type\":" << event.type << ",\"target\":" << event.target << ",\"x\":" << event.x
          << ",\"y\":" << event.y << ",\"dx\":" << event.dx << ",\"dy\":" << event.dy
          << ",\"button\":" << event.button << ",\"pointer_id\":" << event.pointer_id
          << ",\"pressure\":" << event.pressure << ",\"key\":" << event.key
          << ",\"modifiers\":" << event.modifiers << ",\"text\":\"" << EscapeJson(event.text)
          << "\",\"selection_start\":" << event.selection_start
          << ",\"selection_end\":" << event.selection_end
          << ",\"composition_start\":" << event.composition_start
          << ",\"composition_end\":" << event.composition_end
          << ",\"a11y_action\":" << event.a11y_action << ",\"a11y_value\":" << event.a11y_value
          << ",\"candidate_count\":" << event.candidate_count
          << ",\"selected_candidate\":" << event.selected_candidate << ",\"candidates\":[";
      for (size_t candidate = 0; candidate < event.candidate_items.size(); ++candidate) {
        if (candidate != 0) {
          out << ",";
        }
        out << "\"" << EscapeJson(event.candidate_items[candidate]) << "\"";
      }
      out << "]"
          << ",\"repeat\":" << (event.repeat ? 1 : 0) << ",\"pointer_type\":" << event.pointer_type
          << ",\"gesture\":" << event.gesture << ",\"gesture_scale\":" << event.gesture_scale
          << ",\"paths\":[";
      for (size_t path = 0; path < event.paths.size(); ++path) {
        if (path != 0) {
          out << ",";
        }
        out << "\"" << EscapeJson(event.paths[path]) << "\"";
      }
      out << "]"
          << ",\"timestamp\":" << event.timestamp << "}";
    }
  }
  out << "]}";
  return out.str();
}

std::string DumpA11y(const wy_context* ctx) {
  std::ostringstream out;
  out << "{\"root\":" << (ctx == nullptr ? 0 : SceneRoot(ctx)) << ",\"nodes\":[";
  if (ctx != nullptr) {
    const wy_node root = SceneRoot(ctx);
    bool first = true;
    ctx->nodes.ForEach([&](const Node& node) {
      if (node.id != root && !IsDescendant(ctx, root, node.id)) {
        return;
      }
      if (!first) {
        out << ",";
      }
      first = false;
      out << "{\"node\":" << node.id << ",\"role\":" << static_cast<int32_t>(node.a11y_role)
          << ",\"flags\":" << node.a11y_flags;
      const NodeA11yRelations& relations = node.A11yRelations();
      out << ",\"labelled_by\":" << relations.labelled_by
          << ",\"described_by\":" << relations.described_by
          << ",\"controls\":" << relations.controls << ",\"owns\":" << relations.owns
          << ",\"active_descendant\":" << relations.active_descendant
          << ",\"input_scope\":" << node.a11y_input_scope << ",\"name\":\""
          << EscapeJson(node.A11yName()) << "\",\"description\":\""
          << EscapeJson(node.A11yDescription()) << "\",\"value\":[" << node.a11y_value_now << ","
          << node.a11y_value_min << "," << node.a11y_value_max << "]"
          << ",\"layout\":[" << node.layout.x << "," << node.layout.y << "," << node.layout.w << ","
          << node.layout.h << "],\"focused\":" << (node.focused ? "true" : "false")
          << ",\"enabled\":" << (node.enabled ? "true" : "false")
          << ",\"visible\":" << (node.visible ? "true" : "false") << ",\"children\":[";
      for (size_t index = 0; index < node.children.size(); ++index) {
        if (index != 0) {
          out << ",";
        }
        out << node.children[index];
      }
      out << "]}";
    });
  }
  out << "]}";
  return out.str();
}

std::string DumpTree(const wy_context* ctx) { return DumpTree(ctx, TreeDumpOptions{}); }

std::string DumpTree(const wy_context* ctx, const TreeDumpOptions& options) {
  const bool summary = (options.flags & WY_TREE_DUMP_SUMMARY) != 0;
  const bool pretty = (options.flags & WY_TREE_DUMP_PRETTY) != 0;
  const wy_node scene_root = ctx == nullptr ? 0 : SceneRoot(ctx);
  wy_node scope_root = options.node != 0 ? options.node : scene_root;
  if (ctx == nullptr || (options.node != 0 && FindNode(ctx, options.node) == nullptr)) {
    scope_root = 0;
  }
  std::ostringstream out;
  out << "{\"root\":" << scope_root;
  out << ",\"frame\":" << (ctx == nullptr ? 0 : ctx->frame_index);
  if (summary) {
    out << ",\"mode\":\"summary\"";
  }
  out << ",\"nodes\":[";
  if (ctx != nullptr && scope_root != 0) {
    std::vector<wy_node> ids;
    const bool has_filter =
        !options.debug_name.empty() || !options.debug_name_prefix.empty() || options.kind_mask != 0;
    if (has_filter) {
      CollectFilteredSubtreeNodes(ctx, scope_root, options, &ids);
    } else {
      CollectSubtreeNodes(ctx, scope_root, &ids);
    }
    std::sort(ids.begin(), ids.end());
    for (size_t i = 0; i < ids.size(); ++i) {
      if (i != 0) {
        out << ",";
      }
      if (summary) {
        AppendSummaryNode(out, ctx, ids[i], scope_root);
      } else {
        AppendNode(out, ctx, ids[i]);
      }
    }
  }
  out << "]}";
  std::string compact = out.str();
  if (pretty) {
    return PrettyJson(compact, options.indent == 0 ? 2 : options.indent);
  }
  return compact;
}

}  // namespace wenyi
