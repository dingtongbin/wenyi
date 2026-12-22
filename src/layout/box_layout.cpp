// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "layout/box_layout.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace wenyi {
namespace {

constexpr float kEpsilon = 0.0001f;

struct Edges {
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
  float left = 0.0f;

  float horizontal() const { return left + right; }
  float vertical() const { return top + bottom; }
};

struct Measure {
  float border_w = 0.0f;
  float border_h = 0.0f;
  float content_w = 0.0f;
  float content_h = 0.0f;
};

Edges Padding(const wy_style& style) {
  return Edges{style.padding[0], style.padding[1], style.padding[2], style.padding[3]};
}

Edges Border(const wy_style& style) {
  return Edges{style.border_width[0], style.border_width[1], style.border_width[2],
               style.border_width[3]};
}

Edges Margin(const wy_style& style) {
  return Edges{style.margin[0], style.margin[1], style.margin[2], style.margin[3]};
}

bool ResolveLength(const wy_length& length, float base, float* out) {
  switch (static_cast<wy_length_kind>(length.kind)) {
    case WY_LENGTH_PX:
      *out = length.value;
      return true;
    case WY_LENGTH_PERCENT:
      *out = base * length.value * 0.01f;
      return true;
    case WY_LENGTH_AUTO:
    default:
      return false;
  }
}

float BoxExtra(const wy_style& style, bool horizontal) {
  const Edges padding = Padding(style);
  const Edges border = Border(style);
  return horizontal ? padding.horizontal() + border.horizontal()
                    : padding.vertical() + border.vertical();
}

float ClampBorderSizeLimited(float border, const wy_style& style, bool horizontal, float base,
                             float extra, bool has_limit) {
  if (!has_limit) {
    return std::max(0.0f, border);
  }
  const wy_length& min_length = horizontal ? style.min_width : style.min_height;
  const wy_length& max_length = horizontal ? style.max_width : style.max_height;
  auto to_border = [&](float value) {
    return style.box_sizing == WY_BOX_BORDER_BOX ? value : value + extra;
  };
  float value = 0.0f;
  if (ResolveLength(min_length, base, &value)) {
    border = std::max(border, to_border(value));
  }
  if (ResolveLength(max_length, base, &value)) {
    border = std::min(border, to_border(value));
  }
  return std::max(0.0f, border);
}

float ClampBorderSize(float border, const wy_style& style, bool horizontal, float base) {
  const wy_length& min_length = horizontal ? style.min_width : style.min_height;
  const wy_length& max_length = horizontal ? style.max_width : style.max_height;
  if (min_length.kind == WY_LENGTH_AUTO && max_length.kind == WY_LENGTH_AUTO) {
    return std::max(0.0f, border);
  }
  return ClampBorderSizeLimited(border, style, horizontal, base, BoxExtra(style, horizontal), true);
}

bool SpecifiedBorder(const wy_length& length, const wy_style& style, float base, float extra,
                     float* border, float* content) {
  float value = 0.0f;
  if (!ResolveLength(length, base, &value)) {
    return false;
  }
  if (style.box_sizing == WY_BOX_BORDER_BOX) {
    *border = std::max(0.0f, value);
    *content = std::max(0.0f, *border - extra);
  } else {
    *content = std::max(0.0f, value);
    *border = *content + extra;
  }
  return true;
}

bool IsFlowChild(const Node& node) {
  return node.style.display != WY_DISPLAY_NONE && node.style.position != WY_POSITION_ABSOLUTE;
}

bool IsAbsoluteChild(const Node& node) {
  return node.style.display != WY_DISPLAY_NONE && node.style.position == WY_POSITION_ABSOLUTE;
}

Measure MeasureNode(wy_context* ctx, Node* node, float available_w, float available_h,
                    bool fill_width);
void ArrangeNode(wy_context* ctx, Node* node, float x, float y, float border_w, float border_h);
void ShiftSubtree(wy_context* ctx, Node* node, float dx, float dy);

float IntrinsicContentWidth(wy_context* ctx, Node* node, float available_h, bool row) {
  const float gap = std::max(0.0f, node->style.gap);
  float result = 0.0f;
  bool has_child = false;
  for (wy_node child_id : node->children) {
    Node* child = ctx->nodes.Get(child_id);
    if (child == nullptr || !IsFlowChild(*child)) {
      continue;
    }
    const Measure measure = MeasureNode(ctx, child, 0.0f, available_h, false);
    const Edges margin = Margin(child->style);
    const float outer = measure.border_w + margin.horizontal();
    if (row) {
      if (has_child) {
        result += gap;
      }
      result += outer;
    } else {
      result = std::max(result, outer);
    }
    has_child = true;
  }
  return result;
}

wy_align ChildCrossAlign(const Node* parent, const Node* child) {
  return child->style.align_self == WY_ALIGN_AUTO ? static_cast<wy_align>(parent->style.align_items)
                                                  : static_cast<wy_align>(child->style.align_self);
}

float IntrinsicContentHeight(wy_context* ctx, Node* node, float available_w, bool row) {
  const float gap = std::max(0.0f, node->style.gap);
  float result = 0.0f;
  bool has_child = false;
  for (wy_node child_id : node->children) {
    Node* child = ctx->nodes.Get(child_id);
    if (child == nullptr || !IsFlowChild(*child)) {
      continue;
    }
    // A non-stretch cross alignment on an auto width uses the intrinsic size.
    const bool child_fill_width = !row && ChildCrossAlign(node, child) == WY_ALIGN_STRETCH;
    const Measure measure = MeasureNode(ctx, child, available_w, 0.0f, child_fill_width);
    const Edges margin = Margin(child->style);
    const float outer = measure.border_h + margin.vertical();
    if (row) {
      result = std::max(result, outer);
    } else {
      if (has_child) {
        result += gap;
      }
      result += outer;
    }
    has_child = true;
  }
  return result;
}

thread_local wy_context* g_layout_font_ctx = nullptr;
thread_local const Font* g_layout_default_font = nullptr;

const Font* ResolveLayoutFont(wy_context* ctx, const wy_text_style& style) {
  const bool legacy_default = style.font == 0 && style.font_family[0] == '\0' &&
                              style.font_style == WY_FONT_STYLE_NORMAL &&
                              (style.font_weight == 0 || style.font_weight == 400);
  if (legacy_default && ctx == g_layout_font_ctx && g_layout_default_font != nullptr) {
    return g_layout_default_font;
  }
  return ResolveTextStyleFont(ctx, style);
}

struct TextMeasure {
  float width = 0.0f;
  float height = 0.0f;
};

struct LayoutItem {
  Node* node = nullptr;
  float main = 0.0f;
  float cross = 0.0f;
  float margin_main_start = 0.0f;
  float margin_main_end = 0.0f;
  float margin_cross_start = 0.0f;
  float margin_cross_end = 0.0f;
  float grow = 0.0f;
  float shrink = 0.0f;
  float final_main = 0.0f;
  float final_cross = 0.0f;
};

// One reusable item buffer per recursion depth. Layout passes run on the owner
// thread; pooling removes per-container heap allocations across reflows while
// nested ArrangeChildren calls keep independent buffers.
constexpr size_t kLayoutItemPoolDepth = 64;
thread_local std::vector<LayoutItem> g_layout_item_pool[kLayoutItemPoolDepth];
thread_local size_t g_layout_item_depth = 0;

TextMeasure MeasureText(wy_context* ctx, Node& node, float max_width, int32_t wrap, bool ellipsis) {
  TextMeasure result;
  if (node.text.empty()) {
    return result;
  }
  const wy_text_style node_style = ToPublicTextStyle(node);
  const Font* font = ResolveLayoutFont(ctx, node_style);
  if (font == nullptr || !font->valid()) {
    return result;
  }
  const float size = node.text_style.size;
  const float line_height = node.text_style.line_height;
  const float letter_spacing = node.text_style.letter_spacing;
  constexpr float kPixelScale = 1.0f;
  NodeTextMetricsCache& cache = node.Extras().text_metrics;
  if (cache.valid && cache.font == font && cache.size == size && cache.line_height == line_height &&
      cache.letter_spacing == letter_spacing && cache.max_width == max_width &&
      cache.pixel_scale == kPixelScale && cache.wrap == wrap && cache.ellipsis == ellipsis) {
    result.width = cache.width;
    result.height = cache.height;
    return result;
  }
  TextLayoutOptions options;
  options.size = size;
  options.line_height = line_height;
  options.letter_spacing = letter_spacing;
  options.max_width = max_width;
  options.pixel_scale = kPixelScale;
  options.wrap = wrap;
  options.ellipsis = ellipsis;
  const TextLayoutMetrics layout = font->MeasureText(node.text, options);
  result.width = layout.width;
  result.height = layout.height;
  cache.font = font;
  cache.size = size;
  cache.line_height = line_height;
  cache.letter_spacing = letter_spacing;
  cache.max_width = max_width;
  cache.pixel_scale = kPixelScale;
  cache.wrap = wrap;
  cache.ellipsis = ellipsis;
  cache.width = layout.width;
  cache.height = layout.height;
  cache.valid = true;
  return result;
}

Measure MeasureLeaf(wy_context* ctx, Node* node, float available_w, float available_h,
                    bool fill_width) {
  const Edges padding = Padding(node->style);
  const Edges border = Border(node->style);
  const float extra_w = padding.horizontal() + border.horizontal();
  const float extra_h = padding.vertical() + border.vertical();

  float border_w = 0.0f;
  float content_w = 0.0f;
  float border_h = 0.0f;
  float content_h = 0.0f;

  const bool has_text = node->kind == WY_NODE_TEXT && !node->text.empty();
  TextMeasure text_measure;
  bool text_measure_ready = false;
  const auto ensure_text_measure = [&]() {
    if (!text_measure_ready && has_text) {
      text_measure = MeasureText(ctx, *node, 0.0f, 0, false);
      text_measure_ready = true;
    }
  };

  const bool has_w =
      SpecifiedBorder(node->style.width, node->style, available_w, extra_w, &border_w, &content_w);
  bool width_constrained = has_w;
  if (!has_w) {
    if (fill_width && available_w > 0.0f) {
      content_w = std::max(0.0f, available_w - extra_w);
      width_constrained = true;
    } else if (node->estimated_width > 0.0f) {
      content_w = node->estimated_width;
    } else {
      ensure_text_measure();
      content_w = text_measure.width;
    }
    border_w = content_w + extra_w;
  }

  const uint32_t paint_flags = node->paint_flags;
  // Clamp width before measuring wrapped text height so max-width constraints
  // shrink the content box and produce the matching wrapped line count.
  border_w = ClampBorderSizeLimited(border_w, node->style, true, available_w, extra_w,
                                    (paint_flags & kNodePaintWidthLimit) != 0);
  content_w = std::max(0.0f, border_w - extra_w);
  if ((paint_flags & kNodePaintWidthLimit) != 0) {
    width_constrained = true;
  }
  const bool has_h =
      SpecifiedBorder(node->style.height, node->style, available_h, extra_h, &border_h, &content_h);
  if (!has_h) {
    float text_height = 0.0f;
    if (has_text) {
      if (width_constrained && content_w > 0.0f) {
        const bool ellipsis = node->text_style.wrap == 0;
        const TextMeasure fitted =
            MeasureText(ctx, *node, content_w, node->text_style.wrap, ellipsis);
        text_height = fitted.height;
      } else {
        ensure_text_measure();
        text_height = text_measure.height;
      }
    }
    content_h = node->estimated_height > 0.0f ? node->estimated_height : text_height;
    border_h = content_h + extra_h;
  }
  border_h = ClampBorderSizeLimited(border_h, node->style, false, available_h, extra_h,
                                    (paint_flags & kNodePaintHeightLimit) != 0);
  content_h = std::max(0.0f, border_h - extra_h);
  return Measure{border_w, border_h, content_w, content_h};
}

Measure MeasureNode(wy_context* ctx, Node* node, float available_w, float available_h,
                    bool fill_width) {
  if (node == nullptr || node->style.display == WY_DISPLAY_NONE) {
    return Measure{};
  }
  if (node->children.empty()) {
    return MeasureLeaf(ctx, node, available_w, available_h, fill_width);
  }

  const Edges padding = Padding(node->style);
  const Edges border = Border(node->style);
  const float extra_w = padding.horizontal() + border.horizontal();
  const float extra_h = padding.vertical() + border.vertical();
  const bool row = node->style.display == WY_DISPLAY_ROW;

  float border_w = 0.0f;
  float content_w = 0.0f;
  float border_h = 0.0f;
  float content_h = 0.0f;

  const bool has_w =
      SpecifiedBorder(node->style.width, node->style, available_w, extra_w, &border_w, &content_w);
  if (!has_w) {
    if (fill_width && available_w > 0.0f) {
      content_w = std::max(0.0f, available_w - extra_w);
    } else {
      content_w = IntrinsicContentWidth(ctx, node, available_h, row);
    }
    border_w = content_w + extra_w;
  }

  const uint32_t paint_flags = node->paint_flags;
  border_w = ClampBorderSizeLimited(border_w, node->style, true, available_w, extra_w,
                                    (paint_flags & kNodePaintWidthLimit) != 0);
  content_w = std::max(0.0f, border_w - extra_w);
  const bool has_h =
      SpecifiedBorder(node->style.height, node->style, available_h, extra_h, &border_h, &content_h);
  if (!has_h) {
    content_h = IntrinsicContentHeight(ctx, node, content_w, row);
    border_h = content_h + extra_h;
  }
  border_h = ClampBorderSizeLimited(border_h, node->style, false, available_h, extra_h,
                                    (paint_flags & kNodePaintHeightLimit) != 0);
  content_h = std::max(0.0f, border_h - extra_h);
  return Measure{border_w, border_h, content_w, content_h};
}

float AlignOffset(wy_align align, float available, float used) {
  switch (align) {
    case WY_ALIGN_CENTER:
      return (available - used) * 0.5f;
    case WY_ALIGN_END:
      return available - used;
    case WY_ALIGN_START:
    case WY_ALIGN_STRETCH:
    default:
      return 0.0f;
  }
}

void ClearLayoutSubtree(wy_context* ctx, Node* node) {
  if (node == nullptr) {
    return;
  }
  node->layout = wy_rect{0.0f, 0.0f, 0.0f, 0.0f};
  for (wy_node child_id : node->children) {
    ClearLayoutSubtree(ctx, ctx->nodes.Get(child_id));
  }
}

void ArrangeChildren(wy_context* ctx, Node* node, float content_x, float content_y, float content_w,
                     float content_h) {
  const bool row = node->style.display == WY_DISPLAY_ROW;
  const float gap = std::max(0.0f, node->style.gap);

  const size_t pool_depth = g_layout_item_depth;
  struct DepthGuard {
    size_t previous;
    ~DepthGuard() { g_layout_item_depth = previous; }
  } depth_guard{pool_depth};
  g_layout_item_depth = pool_depth + 1;
  std::vector<LayoutItem> overflow_items;
  std::vector<LayoutItem>& items =
      pool_depth < kLayoutItemPoolDepth ? g_layout_item_pool[pool_depth] : overflow_items;
  items.clear();
  items.reserve(node->children.size());
  // Absolute children are arranged after flow items. Collect them during the
  // flow pass so the common no-absolute case never rescans every child.
  std::vector<Node*> absolute_children;
  float total_main = 0.0f;
  float total_grow = 0.0f;
  float total_shrink = 0.0f;
  const float base_main = row ? content_w : content_h;
  bool any_main_limit = false;

  for (wy_node child_id : node->children) {
    Node* child = ctx->nodes.Get(child_id);
    if (child == nullptr) {
      continue;
    }
    if (child->style.display == WY_DISPLAY_NONE) {
      if (child->layout.w != 0.0f || child->layout.h != 0.0f || child->layout.x != 0.0f ||
          child->layout.y != 0.0f) {
        ClearLayoutSubtree(ctx, child);
      }
      continue;
    }
    if (IsAbsoluteChild(*child)) {
      absolute_children.push_back(child);
      continue;
    }
    const bool fill_child_width = !row && ChildCrossAlign(node, child) == WY_ALIGN_STRETCH;
    const Measure measure = MeasureNode(ctx, child, content_w, content_h, fill_child_width);
    LayoutItem& item = items.emplace_back();
    item.node = child;
    const Edges margin = Margin(child->style);
    if (row) {
      item.margin_main_start = margin.left;
      item.margin_main_end = margin.right;
      item.margin_cross_start = margin.top;
      item.margin_cross_end = margin.bottom;
      item.main = measure.border_w;
      item.cross = measure.border_h;
    } else {
      item.margin_main_start = margin.top;
      item.margin_main_end = margin.bottom;
      item.margin_cross_start = margin.left;
      item.margin_cross_end = margin.right;
      item.main = measure.border_h;
      item.cross = measure.border_w;
    }

    const bool has_main_limit =
        ((child->paint_flags & (row ? kNodePaintWidthLimit : kNodePaintHeightLimit)) != 0);
    any_main_limit = any_main_limit || has_main_limit;
    float basis = 0.0f;
    if (ResolveLength(child->style.flex_basis, base_main, &basis)) {
      item.main = std::max(0.0f, basis);
      if (has_main_limit) {
        item.main = ClampBorderSize(item.main, child->style, row, base_main);
      }
    }
    item.grow = std::max(0.0f, child->style.flex_grow);
    item.shrink = std::max(0.0f, child->style.flex_shrink);
    item.final_main = item.main;
    total_main += item.main + item.margin_main_start + item.margin_main_end;
    total_grow += item.grow;
    total_shrink += item.shrink * item.main;
  }

  const size_t count = items.size();
  const float content_main = row ? content_w : content_h;
  const float content_cross = row ? content_h : content_w;
  const float available_main = content_main - static_cast<float>(count > 0 ? count - 1 : 0) * gap;
  float free = available_main - total_main;

  if (free > kEpsilon && total_grow > kEpsilon) {
    const float distributable = free;
    for (LayoutItem& item : items) {
      if (item.grow <= 0.0f) {
        continue;
      }
      item.final_main += distributable * (item.grow / total_grow);
      if (any_main_limit &&
          (item.node->paint_flags & (row ? kNodePaintWidthLimit : kNodePaintHeightLimit)) != 0) {
        item.final_main = ClampBorderSize(item.final_main, item.node->style, row, base_main);
      }
    }
  } else if (free < -kEpsilon && total_shrink > kEpsilon) {
    const float deficit = -free;
    for (LayoutItem& item : items) {
      if (item.shrink <= 0.0f || item.main <= 0.0f) {
        continue;
      }
      const float weight = (item.shrink * item.main) / total_shrink;
      item.final_main = std::max(0.0f, item.final_main - deficit * weight);
      if (any_main_limit &&
          (item.node->paint_flags & (row ? kNodePaintWidthLimit : kNodePaintHeightLimit)) != 0) {
        item.final_main = ClampBorderSize(item.final_main, item.node->style, row, base_main);
      }
    }
  }

  float used = 0.0f;
  for (const LayoutItem& item : items) {
    used += item.final_main + item.margin_main_start + item.margin_main_end;
  }
  free = content_main - used - static_cast<float>(count > 0 ? count - 1 : 0) * gap;

  float leading = 0.0f;
  float extra_gap = 0.0f;
  switch (static_cast<wy_justify>(node->style.justify_content)) {
    case WY_JUSTIFY_CENTER:
      leading = free * 0.5f;
      break;
    case WY_JUSTIFY_END:
      leading = free;
      break;
    case WY_JUSTIFY_SPACE_BETWEEN:
      if (count > 1) {
        extra_gap = std::max(0.0f, free) / static_cast<float>(count - 1);
      }
      break;
    case WY_JUSTIFY_SPACE_AROUND:
      if (count > 0) {
        extra_gap = std::max(0.0f, free) / static_cast<float>(count);
        leading = extra_gap * 0.5f;
      }
      break;
    case WY_JUSTIFY_START:
    default:
      break;
  }

  float cursor = (row ? content_x : content_y) + leading;
  for (LayoutItem& item : items) {
    const wy_align align = item.node->style.align_self == WY_ALIGN_AUTO
                               ? static_cast<wy_align>(node->style.align_items)
                               : static_cast<wy_align>(item.node->style.align_self);
    const wy_length& cross_length = row ? item.node->style.height : item.node->style.width;
    const bool cross_auto = cross_length.kind == WY_LENGTH_AUTO;
    if (align == WY_ALIGN_STRETCH && cross_auto) {
      item.final_cross =
          std::max(0.0f, content_cross - item.margin_cross_start - item.margin_cross_end);
      if ((item.node->paint_flags & (row ? kNodePaintHeightLimit : kNodePaintWidthLimit)) != 0) {
        item.final_cross = ClampBorderSize(item.final_cross, item.node->style, !row, content_cross);
      }
    } else {
      // MeasureNode already clamped the child's border-box cross size with the
      // same style limits and base.
      item.final_cross = item.cross;
    }

    const float main_start = cursor + item.margin_main_start;
    const float cross_start =
        (row ? content_y : content_x) + item.margin_cross_start +
        AlignOffset(align, content_cross - item.margin_cross_start - item.margin_cross_end,
                    item.final_cross);

    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    if (row) {
      x = main_start;
      y = cross_start;
      w = item.final_main;
      h = item.final_cross;
    } else {
      x = cross_start;
      y = main_start;
      w = item.final_cross;
      h = item.final_main;
    }
    ArrangeNode(ctx, item.node, x, y, w, h);
    if ((item.node->paint_flags & kNodePaintRelativeOffset) != 0) {
      float dx = 0.0f;
      float dy = 0.0f;
      float offset = 0.0f;
      if (ResolveLength(item.node->style.left, content_w, &offset)) {
        dx = offset;
      } else if (ResolveLength(item.node->style.right, content_w, &offset)) {
        dx = -offset;
      }
      if (ResolveLength(item.node->style.top, content_h, &offset)) {
        dy = offset;
      } else if (ResolveLength(item.node->style.bottom, content_h, &offset)) {
        dy = -offset;
      }
      if (std::fabs(dx) > kEpsilon || std::fabs(dy) > kEpsilon) {
        ShiftSubtree(ctx, item.node, dx, dy);
      }
    }
    cursor += item.final_main + item.margin_main_end + gap + extra_gap;
  }

  const Node* viewport_node = ctx->nodes.Get(SceneRoot(ctx));
  for (Node* child : absolute_children) {
    const Measure measure = MeasureNode(ctx, child, content_w, content_h, false);
    const Edges margin = Margin(child->style);
    float child_w = measure.border_w;
    float child_h = measure.border_h;
    float left = 0.0f;
    float right = 0.0f;
    float top = 0.0f;
    float bottom = 0.0f;
    const bool has_left = ResolveLength(child->style.left, content_w, &left);
    const bool has_right = ResolveLength(child->style.right, content_w, &right);
    const bool has_top = ResolveLength(child->style.top, content_h, &top);
    const bool has_bottom = ResolveLength(child->style.bottom, content_h, &bottom);
    const bool has_width = child->style.width.kind != WY_LENGTH_AUTO;
    const bool has_height = child->style.height.kind != WY_LENGTH_AUTO;

    const float containing_w = content_w;
    const float containing_h = content_h;
    if (!has_width && has_left && has_right) {
      child_w = std::max(0.0f, containing_w - left - right - margin.horizontal());
    }
    if (!has_height && has_top && has_bottom) {
      child_h = std::max(0.0f, containing_h - top - bottom - margin.vertical());
    }

    float x = content_x + margin.left;
    float y = content_y + margin.top;
    if (has_left) {
      x = content_x + left + margin.left;
    } else if (has_right) {
      x = content_x + containing_w - right - child_w - margin.right;
    }
    if (has_top) {
      y = content_y + top + margin.top;
    } else if (has_bottom) {
      y = content_y + containing_h - bottom - child_h - margin.bottom;
    }
    // Default modal overlays center against the scene/window viewport rather
    // than the (possibly nested) parent content box. Any explicit
    // left/right/top/bottom or transform override disables auto-centering on
    // the affected axis.
    if (viewport_node != nullptr && child != viewport_node) {
      if (ModalAxisAutoCentered(*child, true)) {
        x = viewport_node->layout.x + (viewport_node->layout.w - child_w) * 0.5f;
      }
      if (ModalAxisAutoCentered(*child, false)) {
        y = viewport_node->layout.y + (viewport_node->layout.h - child_h) * 0.5f;
      }
    }
    ArrangeNode(ctx, child, x, y, child_w, child_h);
  }
}

void ArrangeNode(wy_context* ctx, Node* node, float x, float y, float border_w, float border_h) {
  if (node == nullptr || node->style.display == WY_DISPLAY_NONE) {
    if (node != nullptr) {
      node->layout = wy_rect{0.0f, 0.0f, 0.0f, 0.0f};
    }
    return;
  }

  node->layout = wy_rect{x, y, std::max(0.0f, border_w), std::max(0.0f, border_h)};
  if (node->children.empty()) {
    return;
  }
  const Edges padding = Padding(node->style);
  const Edges border = Border(node->style);
  Edges implicit_inset{};
  if (node->id == SceneRoot(ctx)) {
    // Platform safe-area and on-screen-keyboard insets constrain the root's
    // children without shrinking the root border box itself, so the app
    // background still paints under system bars and the IME.
    implicit_inset =
        Edges{std::max(0.0f, ctx->root_insets.top), std::max(0.0f, ctx->root_insets.right),
              std::max(0.0f, ctx->root_insets.bottom), std::max(0.0f, ctx->root_insets.left)};
  }
  const float content_x = x + border.left + padding.left + implicit_inset.left;
  const float content_y = y + border.top + padding.top + implicit_inset.top;
  const float content_w = std::max(
      0.0f, border_w - border.horizontal() - padding.horizontal() - implicit_inset.horizontal());
  const float content_h =
      std::max(0.0f, border_h - border.vertical() - padding.vertical() - implicit_inset.vertical());
  ArrangeChildren(ctx, node, content_x, content_y, content_w, content_h);
}

void ShiftSubtree(wy_context* ctx, Node* node, float dx, float dy) {
  if (node == nullptr) {
    return;
  }
  node->layout.x += dx;
  node->layout.y += dy;
  for (wy_node child_id : node->children) {
    ShiftSubtree(ctx, ctx->nodes.Get(child_id), dx, dy);
  }
}

}  // namespace

void LayoutTree(wy_context* ctx, float viewport_width, float viewport_height) {
  if (ctx == nullptr) {
    return;
  }
  Node* root = ctx->nodes.Get(wenyi::SceneRoot(ctx));
  if (root == nullptr) {
    return;
  }
  g_layout_font_ctx = ctx;
  g_layout_default_font = ResolveContextFont(ctx, 0);
  ArrangeNode(ctx, root, 0.0f, 0.0f, std::max(0.0f, viewport_width),
              std::max(0.0f, viewport_height));
  g_layout_font_ctx = nullptr;
  g_layout_default_font = nullptr;
}

}  // namespace wenyi
