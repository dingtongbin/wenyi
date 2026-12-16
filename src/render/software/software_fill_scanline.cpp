// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace wenyi::software {

// Sparse active-edge table for one contour set. Rows must be requested in
// non-decreasing order. It returns exactly the edges that can cross any
// subrow sample in [row, row + 1), so CollectSpans produces the same crossings
// as a full scan without revisiting every edge on every subrow.
class ActiveEdgeTable {
 public:
  ActiveEdgeTable() = default;
  ActiveEdgeTable(std::vector<EdgeEntry>* edges, std::vector<const EdgeEntry*>* active)
      : scratch_edges_(edges), scratch_active_(active) {}

  void Build(const std::vector<Segment>& segments) {
    std::vector<EdgeEntry>& edges = Edges();
    edges.clear();
    Active().clear();
    next_ = 0;
    edges.reserve(segments.size());
    for (const Segment& segment : segments) {
      edges.push_back(EdgeEntry{segment.ax, segment.ay, segment.bx - segment.ax,
                                segment.by - segment.ay, std::min(segment.ax, segment.bx),
                                std::max(segment.ax, segment.bx), std::min(segment.ay, segment.by),
                                std::max(segment.ay, segment.by),
                                segment.by > segment.ay ? 1 : -1});
    }
    std::sort(edges.begin(), edges.end(),
              [](const EdgeEntry& a, const EdgeEntry& b) { return a.min_y < b.min_y; });
  }

  const std::vector<const EdgeEntry*>& AtRow(int row) {
    const std::vector<EdgeEntry>& edges = Edges();
    std::vector<const EdgeEntry*>& active = Active();
    const float top = static_cast<float>(row);
    const float bottom = static_cast<float>(row + 1);
    while (next_ < edges.size() && edges[next_].min_y < bottom) {
      active.push_back(&edges[next_]);
      ++next_;
    }
    active.erase(std::remove_if(active.begin(), active.end(),
                                [top](const EdgeEntry* entry) { return entry->max_y <= top; }),
                 active.end());
    return active;
  }

 private:
  std::vector<EdgeEntry>& Edges() { return scratch_edges_ != nullptr ? *scratch_edges_ : edges_; }
  std::vector<const EdgeEntry*>& Active() {
    return scratch_active_ != nullptr ? *scratch_active_ : active_;
  }

  std::vector<EdgeEntry> edges_;
  std::vector<const EdgeEntry*> active_;
  std::vector<EdgeEntry>* scratch_edges_ = nullptr;
  std::vector<const EdgeEntry*>* scratch_active_ = nullptr;
  size_t next_ = 0;
};

inline int FloorNonNegative(float value) { return static_cast<int>(value); }

inline int CeilNonNegative(float value) {
  const int truncated = static_cast<int>(value);
  return static_cast<float>(truncated) < value ? truncated + 1 : truncated;
}

bool SortCrossings(std::vector<std::pair<float, int>>* crossings) {
  auto& values = *crossings;
  const size_t count = values.size();
  if (count < 2) {
    return false;
  }
  if (count <= 8) {
    bool duplicate = false;
    for (size_t index = 1; index < count; ++index) {
      const std::pair<float, int> value = values[index];
      size_t slot = index;
      while (slot > 0 && value.first < values[slot - 1].first) {
        values[slot] = values[slot - 1];
        --slot;
      }
      if (slot > 0 && values[slot - 1].first == value.first) {
        duplicate = true;
      }
      values[slot] = value;
    }
    return duplicate;
  }
  std::sort(values.begin(), values.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  for (size_t index = 1; index < count; ++index) {
    if (values[index].first == values[index - 1].first) {
      return true;
    }
  }
  return false;
}

template <bool EvenOdd, typename EmitSpan>
void EmitSpansFromCrossings(const std::vector<const EdgeEntry*>& all_edges, float y,
                            float clip_left, float clip_right, int left_winding, int left_count,
                            std::vector<std::pair<float, int>>* crossings, EmitSpan&& emit) {
  if (crossings->empty()) {
    if ((EvenOdd ? left_count != 0 : left_winding != 0)) {
      emit(clip_left, clip_right);
    }
    return;
  }
  const bool has_duplicate_x = SortCrossings(crossings);
  if (has_duplicate_x) {
    // Coincident crossings can split spans at the same x in a way that depends
    // on the unstable sort order of the full crossing list. Reproduce the
    // original full sort so AA coverage remains bit-identical.
    crossings->clear();
    for (const EdgeEntry* entry : all_edges) {
      if (y < entry->min_y || y >= entry->max_y) {
        continue;
      }
      const float t = (y - entry->ay) / entry->dy;
      crossings->emplace_back(entry->ax + t * entry->dx, entry->direction);
    }
    std::sort(crossings->begin(), crossings->end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    int winding = 0;
    bool inside = false;
    float span_start = 0.0f;
    for (const auto& crossing : *crossings) {
      if constexpr (EvenOdd) {
        if (!inside) {
          span_start = crossing.first;
          inside = true;
        } else {
          const float start = std::max(span_start, clip_left);
          const float end = std::min(crossing.first, clip_right);
          if (end > start) {
            emit(start, end);
          }
          inside = false;
        }
      } else {
        const int previous = winding;
        winding += crossing.second;
        if (previous == 0 && winding != 0) {
          span_start = crossing.first;
        } else if (previous != 0 && winding == 0) {
          const float start = std::max(span_start, clip_left);
          const float end = std::min(crossing.first, clip_right);
          if (end > start) {
            emit(start, end);
          }
        }
      }
    }
    return;
  }
  int winding = 0;
  bool inside = false;
  float span_start = 0.0f;
  if constexpr (EvenOdd) {
    inside = left_count != 0;
    span_start = inside ? clip_left : 0.0f;
  } else {
    winding = left_winding;
    span_start = winding != 0 ? clip_left : 0.0f;
  }
  for (const auto& crossing : *crossings) {
    if constexpr (EvenOdd) {
      if (!inside) {
        span_start = crossing.first;
        inside = true;
      } else {
        emit(span_start, crossing.first);
        inside = false;
      }
    } else {
      const int previous = winding;
      winding += crossing.second;
      if (previous == 0 && winding != 0) {
        span_start = crossing.first;
      } else if (previous != 0 && winding == 0) {
        emit(span_start, crossing.first);
      }
    }
  }
  const bool still_inside = EvenOdd ? inside : winding != 0;
  if (still_inside) {
    if (clip_right > span_start) {
      emit(span_start, clip_right);
    }
  }
}

void BuildSpansFromCrossings(const std::vector<const EdgeEntry*>& all_edges, wy_fill_rule rule,
                             float y, float clip_left, float clip_right, int left_winding,
                             int left_count, std::vector<std::pair<float, int>>* crossings,
                             std::vector<Span>* spans) {
  auto emit = [spans](float start, float end) { spans->push_back(Span{start, end}); };
  if (rule == WY_FILL_EVENODD) {
    EmitSpansFromCrossings<true>(all_edges, y, clip_left, clip_right, left_winding, left_count,
                                 crossings, emit);
  } else {
    EmitSpansFromCrossings<false>(all_edges, y, clip_left, clip_right, left_winding, left_count,
                                  crossings, emit);
  }
}

void CollectSpans(const std::vector<const EdgeEntry*>& edges, wy_fill_rule rule, float y,
                  float clip_left, float clip_right, std::vector<std::pair<float, int>>* crossings,
                  std::vector<Span>* spans) {
  crossings->clear();
  int left_winding = 0;
  int left_count = 0;
  for (const EdgeEntry* entry : edges) {
    if (y < entry->min_y || y >= entry->max_y) {
      continue;
    }
    if (entry->max_x < clip_left) {
      if (rule == WY_FILL_EVENODD) {
        left_count ^= 1;
      } else {
        left_winding += entry->direction;
      }
      continue;
    }
    if (entry->min_x > clip_right) {
      continue;
    }
    const float t = (y - entry->ay) / entry->dy;
    const float crossing_x = entry->ax + t * entry->dx;
    if (crossing_x < clip_left) {
      if (rule == WY_FILL_EVENODD) {
        left_count ^= 1;
      } else {
        left_winding += entry->direction;
      }
      continue;
    }
    if (crossing_x > clip_right) {
      continue;
    }
    crossings->emplace_back(crossing_x, entry->direction);
  }
  BuildSpansFromCrossings(edges, rule, y, clip_left, clip_right, left_winding, left_count,
                          crossings, spans);
}

void IntersectSpans(std::vector<Span>* spans, const std::vector<Span>& clip_spans) {
  size_t span_index = 0;
  size_t clip_index = 0;
  std::vector<Span> result;
  result.reserve(spans->size());
  while (span_index < spans->size() && clip_index < clip_spans.size()) {
    const float start = std::max((*spans)[span_index].start, clip_spans[clip_index].start);
    const float end = std::min((*spans)[span_index].end, clip_spans[clip_index].end);
    if (end > start) {
      result.push_back(Span{start, end});
    }
    if ((*spans)[span_index].end < clip_spans[clip_index].end) {
      ++span_index;
    } else {
      ++clip_index;
    }
  }
  *spans = std::move(result);
}

bool RasterizeFillScanline(Surface& surface, const PaintPath& path, const PaintState& state,
                           const std::vector<Segment>& world_segments, const Affine2D& inverse,
                           const std::vector<Clip>& clips) {
  if (!state.antialias || world_segments.empty()) {
    return false;
  }
  const Bounds world = SegmentBounds(world_segments);
  const int x0 = std::max(0, static_cast<int>(std::floor(world.min_x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(world.min_y)));
  const int x1 = std::min(surface.width, static_cast<int>(std::ceil(world.max_x)));
  const int y1 = std::min(surface.height, static_cast<int>(std::ceil(world.max_y)));
  if (x0 >= x1 || y0 >= y1) {
    return true;
  }
  // Large DPI-scaled windows have smaller physical edges; 8 subrows with analytic
  // horizontal coverage is visually equivalent while keeping resize interactive.
  const int kSubSamples = (static_cast<int64_t>(surface.width) * surface.height > 1000000) ? 8 : 16;
  const float sub_samples_reciprocal = 1.0f / static_cast<float>(kSubSamples);
  const bool flat_fill = !path.use_gradient;
  const Color flat_color = flat_fill ? FromWyColor(path.color) : Color{};
  const bool opaque_flat_src_over = flat_fill && flat_color.a >= 1.0f && state.opacity >= 1.0f &&
                                    state.blend == WY_BLEND_SRC_OVER && surface.overdraw == nullptr;
  uint32_t packed = 0;
  if (opaque_flat_src_over) {
    packed = static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.r) * 255.0f)) |
             (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.g) * 255.0f)) << 8) |
             (static_cast<uint32_t>(static_cast<uint8_t>(Clamp01(flat_color.b) * 255.0f)) << 16) |
             (255u << 24);
  }
  // Scratch buffers persist on pooled worker threads across tiles/frames so
  // scanline fills do not allocate per tile.
  SoftwareScratch* scratch = CurrentSoftwareScratch();
  std::optional<SoftwareScratch> local_scratch;
  if (scratch == nullptr) {
    local_scratch.emplace();
    scratch = &*local_scratch;
  }
  std::vector<std::pair<float, int>>& crossings = scratch->crossings;
  std::vector<Span>& spans = scratch->spans;
  std::vector<Span>& clip_spans = scratch->clip_spans;
  std::vector<float>& partial = scratch->partial;
  std::vector<int32_t>& full_delta = scratch->full_delta;
  std::vector<const EdgeEntry*>& row_full = scratch->row_full;
  std::vector<const EdgeEntry*>& row_partial = scratch->row_partial;
  std::array<std::vector<std::pair<float, int>>, 16>& sub_crossings = scratch->sub_crossings;
  // Partial pixel overlap per column, plus a difference array that counts how
  // many subrows fully cover a column. Fully covered columns never enter the
  // per-pixel loop; only the two sub-pixel edges of a span do. The per-row
  // fills below zero both arrays before any column is read.
  const size_t span_columns = static_cast<size_t>(x1 - x0);
  if (partial.size() != span_columns) {
    partial.resize(span_columns);
  }
  if (full_delta.size() != span_columns + 1) {
    full_delta.resize(span_columns + 1);
  }
  ActiveEdgeTable edges(&scratch->edge_entries, &scratch->active_edges);
  edges.Build(world_segments);
  std::vector<ActiveEdgeTable> clip_tables;
  clip_tables.reserve(clips.size());
  for (const Clip& clip : clips) {
    clip_tables.emplace_back();
    clip_tables.back().Build(clip.segments);
  }
  std::vector<const std::vector<const EdgeEntry*>*> clip_rows;
  clip_rows.reserve(clips.size());
  row_full.reserve(128);
  row_partial.reserve(32);
  std::array<float, 16> sub_sample_y{};
  std::array<int, 16> sub_left_winding{};
  std::array<int, 16> sub_left_count{};
  const bool even_odd = path.fill_rule == WY_FILL_EVENODD;
  const float x0f = static_cast<float>(x0);
  const float x1f = static_cast<float>(x1);
  int touched_lo = 0;
  int touched_hi = 0;
  auto accumulate_span = [&](float span_start, float span_end) {
    const float clipped_start = std::max(span_start, x0f);
    const float clipped_end = std::min(span_end, x1f);
    if (clipped_end <= clipped_start) {
      return;
    }
    const int first = std::max(x0, FloorNonNegative(clipped_start));
    const int last = std::min(x1 - 1, CeilNonNegative(clipped_end) - 1);
    const int first_full = std::max(x0, CeilNonNegative(clipped_start));
    const int last_full = std::min(x1 - 1, FloorNonNegative(clipped_end) - 1);
    touched_lo = std::min(touched_lo, first - x0);
    touched_hi = std::max(touched_hi, last - x0 + 1);
    if (first_full <= last_full) {
      ++full_delta[static_cast<size_t>(first_full - x0)];
      --full_delta[static_cast<size_t>(last_full + 1 - x0)];
      if (first < first_full) {
        partial[static_cast<size_t>(first - x0)] += static_cast<float>(first + 1) - clipped_start;
      }
      const int right_x = last_full + 1;
      if (right_x <= last) {
        partial[static_cast<size_t>(right_x - x0)] += clipped_end - static_cast<float>(right_x);
      }
    } else {
      for (int x = first; x <= last; ++x) {
        partial[static_cast<size_t>(x - x0)] += std::min(clipped_end, static_cast<float>(x + 1)) -
                                                std::max(clipped_start, static_cast<float>(x));
      }
    }
  };
  int clear_lo = 0;
  int clear_hi = static_cast<int>(span_columns);
  for (int y = y0; y < y1; ++y) {
    if (clear_hi > clear_lo) {
      std::fill(partial.begin() + clear_lo, partial.begin() + clear_hi, 0.0f);
      std::fill(full_delta.begin() + clear_lo,
                full_delta.begin() + std::min(clear_hi + 1, static_cast<int>(span_columns) + 1), 0);
    }
    touched_lo = static_cast<int>(span_columns);
    touched_hi = 0;
    const std::vector<const EdgeEntry*>& row_segments = edges.AtRow(y);
    clip_rows.clear();
    for (ActiveEdgeTable& table : clip_tables) {
      clip_rows.push_back(&table.AtRow(y));
    }
    const float top = static_cast<float>(y);
    const float bottom = static_cast<float>(y + 1);
    for (int sub = 0; sub < kSubSamples; ++sub) {
      sub_sample_y[sub] = static_cast<float>(y) +
                          (static_cast<float>(sub) + 0.5f) / static_cast<float>(kSubSamples);
      if (clips.empty()) {
        sub_crossings[sub].clear();
        sub_left_winding[sub] = 0;
        sub_left_count[sub] = 0;
      }
    }
    if (clips.empty()) {
      // Edges entirely right of the clip range never contribute; left edges
      // that span the whole row contribute the same winding to every subrow.
      // Hoist both out of the per-subrow scan; edges spanning the whole row
      // skip the per-subrow crossing test. The duplicate-crossing fallback
      // still walks the full ordered row edge list so coverage stays exact.
      row_full.clear();
      row_partial.clear();
      for (const EdgeEntry* entry : row_segments) {
        if (entry->min_x > x1f) {
          continue;
        }
        const bool left = entry->max_x < x0f;
        const bool full = entry->min_y <= top && entry->max_y >= bottom;
        if (left && full) {
          if (even_odd) {
            for (int sub = 0; sub < kSubSamples; ++sub) {
              sub_left_count[sub] ^= 1;
            }
          } else {
            for (int sub = 0; sub < kSubSamples; ++sub) {
              sub_left_winding[sub] += entry->direction;
            }
          }
          continue;
        }
        if (full) {
          row_full.push_back(entry);
        } else {
          row_partial.push_back(entry);
        }
      }
      auto add_left = [&](int sub, const EdgeEntry* entry) {
        if (even_odd) {
          sub_left_count[sub] ^= 1;
        } else {
          sub_left_winding[sub] += entry->direction;
        }
      };
      for (const EdgeEntry* entry : row_full) {
        for (int sub = 0; sub < kSubSamples; ++sub) {
          const float sample_y = sub_sample_y[sub];
          const float t = (sample_y - entry->ay) / entry->dy;
          const float crossing_x = entry->ax + t * entry->dx;
          if (crossing_x < x0f) {
            add_left(sub, entry);
            continue;
          }
          if (crossing_x <= x1f) {
            sub_crossings[sub].emplace_back(crossing_x, entry->direction);
          }
        }
      }
      for (const EdgeEntry* entry : row_partial) {
        const bool left = entry->max_x < x0f;
        for (int sub = 0; sub < kSubSamples; ++sub) {
          const float sample_y = sub_sample_y[sub];
          if (sample_y < entry->min_y || sample_y >= entry->max_y) {
            continue;
          }
          if (left) {
            add_left(sub, entry);
            continue;
          }
          const float t = (sample_y - entry->ay) / entry->dy;
          const float crossing_x = entry->ax + t * entry->dx;
          if (crossing_x < x0f) {
            add_left(sub, entry);
            continue;
          }
          if (crossing_x <= x1f) {
            sub_crossings[sub].emplace_back(crossing_x, entry->direction);
          }
        }
      }
    }
    for (int sub = 0; sub < kSubSamples; ++sub) {
      const float sample_y = sub_sample_y[sub];
      if (clips.empty()) {
        if (even_odd) {
          EmitSpansFromCrossings<true>(row_segments, sample_y, x0f, x1f, sub_left_winding[sub],
                                       sub_left_count[sub], &sub_crossings[sub], accumulate_span);
        } else {
          EmitSpansFromCrossings<false>(row_segments, sample_y, x0f, x1f, sub_left_winding[sub],
                                        sub_left_count[sub], &sub_crossings[sub], accumulate_span);
        }
        continue;
      }
      spans.clear();
      CollectSpans(row_segments, path.fill_rule, sample_y, x0f, x1f, &crossings, &spans);
      for (size_t clip_index = 0; clip_index < clips.size(); ++clip_index) {
        if (spans.empty()) {
          break;
        }
        clip_spans.clear();
        CollectSpans(*clip_rows[clip_index], clips[clip_index].rule, sample_y, x0f, x1f, &crossings,
                     &clip_spans);
        IntersectSpans(&spans, clip_spans);
      }
      for (const Span& span : spans) {
        accumulate_span(span.start, span.end);
      }
    }
    int32_t full_count = 0;
    int run_start = -1;
    uint8_t* row_pixels = surface.pixels + static_cast<size_t>(y) * surface.stride;
    auto flush_run = [&](int end_x) {
      if (run_start >= 0) {
        std::fill_n(reinterpret_cast<uint32_t*>(row_pixels + static_cast<size_t>(run_start) * 4),
                    static_cast<size_t>(end_x - run_start), packed);
        run_start = -1;
      }
    };
    const int loop_begin = x0 + touched_lo;
    const int loop_end = x0 + touched_hi;
    for (int x = loop_begin; x < loop_end; ++x) {
      const size_t column = static_cast<size_t>(x - x0);
      full_count += full_delta[column];
      if (opaque_flat_src_over && full_count >= kSubSamples) {
        if (run_start < 0) {
          run_start = x;
        }
        continue;
      }
      if (run_start >= 0) {
        flush_run(x);
      }
      const float total = static_cast<float>(full_count) + partial[column];
      const float alpha = std::min(1.0f, total * sub_samples_reciprocal);
      if (alpha <= 0.0f) {
        continue;
      }
      if (opaque_flat_src_over) {
        const float color_alpha = flat_color.a * alpha;
        const float source_alpha = Clamp01((color_alpha * 1.0f) * state.opacity);
        if (source_alpha >= 1.0f) {
          uint8_t* pixel = row_pixels + static_cast<size_t>(x) * 4;
          pixel[0] = static_cast<uint8_t>(packed);
          pixel[1] = static_cast<uint8_t>(packed >> 8);
          pixel[2] = static_cast<uint8_t>(packed >> 16);
          pixel[3] = 255;
          continue;
        }
        uint8_t* pixel = row_pixels + static_cast<size_t>(x) * 4;
        if (pixel[3] == 255) {
          const float dst_weight = 1.0f - source_alpha;
          const float* byte_to_float = ByteToFloatTable();
          pixel[0] = static_cast<uint8_t>(
              Clamp01(flat_color.r * source_alpha + byte_to_float[pixel[0]] * dst_weight) * 255.0f);
          pixel[1] = static_cast<uint8_t>(
              Clamp01(flat_color.g * source_alpha + byte_to_float[pixel[1]] * dst_weight) * 255.0f);
          pixel[2] = static_cast<uint8_t>(
              Clamp01(flat_color.b * source_alpha + byte_to_float[pixel[2]] * dst_weight) * 255.0f);
          continue;
        }
        BlendCoverage(surface, x, y, Color{flat_color.r, flat_color.g, flat_color.b, color_alpha},
                      1.0f, state.opacity, state.blend);
        continue;
      }
      Color color = flat_color;
      if (!flat_fill) {
        float lx = 0.0f;
        float ly = 0.0f;
        AffineApply(inverse, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, &lx, &ly);
        color = SampleGradient(path.gradient, lx, ly);
      }
      color.a *= alpha;
      BlendCoverage(surface, x, y, color, 1.0f, state.opacity, state.blend);
    }
    flush_run(loop_end);
    clear_lo = touched_lo;
    clear_hi = touched_hi;
  }
  return true;
}

}  // namespace wenyi::software
