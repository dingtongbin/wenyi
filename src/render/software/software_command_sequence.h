// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "render/software/software_internal.h"

namespace wenyi::software {

inline Affine2D TranslateTransform(const Affine2D& transform, float translate_x,
                                   float translate_y) {
  return AffineMultiply(AffineTranslate(translate_x, translate_y), transform);
}

inline PaintState TranslatePaintState(const PaintState& state, float translate_x,
                                      float translate_y) {
  PaintState translated = state;
  translated.transform = TranslateTransform(state.transform, translate_x, translate_y);
  return translated;
}

struct DirectSequence {
  const std::vector<PaintCommand>& commands;
  const PaintCommand& operator[](size_t index) const { return commands[index]; }
};

struct IndexedSequence {
  const std::vector<PaintCommand>& commands;
  const uint32_t* indices = nullptr;
  const PaintCommand& operator[](size_t index) const { return commands[indices[index]]; }
};

template <typename Sequence>
size_t FindLayerEnd(const Sequence& sequence, size_t start, size_t end) {
  int depth = 1;
  for (size_t index = start + 1; index < end; ++index) {
    const PaintCommandKind kind = sequence[index].kind;
    if (kind == PaintCommandKind::kPushLayer) {
      ++depth;
    } else if (kind == PaintCommandKind::kPopLayer) {
      --depth;
      if (depth == 0) {
        return index;
      }
    }
  }
  return end;
}

template <typename Sequence>
void RenderSequence(wy_context* ctx, const Sequence& sequence, size_t begin, size_t end,
                    Surface& surface, std::vector<Clip> clips, float translate_x,
                    float translate_y) {
  const bool translated = translate_x != 0.0f || translate_y != 0.0f;
  for (size_t position = begin; position < end; ++position) {
    const PaintCommand& command = sequence[position];
    switch (command.kind) {
      case PaintCommandKind::kPushClipRect:
      case PaintCommandKind::kPushClipPath: {
        Clip clip;
        clip.rule = command.clip.fill_rule;
        std::vector<Segment> local;
        if (command.clip.rect) {
          const wy_rect rect = command.clip.rect_value;
          AddSegment(local, rect.x, rect.y, rect.x + rect.w, rect.y);
          AddSegment(local, rect.x + rect.w, rect.y, rect.x + rect.w, rect.y + rect.h);
          AddSegment(local, rect.x + rect.w, rect.y + rect.h, rect.x, rect.y + rect.h);
          AddSegment(local, rect.x, rect.y + rect.h, rect.x, rect.y);
        } else {
          FlattenPath(command.clip.verbs, local, false);
        }
        const Affine2D transform =
            translated ? TranslateTransform(command.clip.transform, translate_x, translate_y)
                       : command.clip.transform;
        clip.segments.reserve(local.size());
        for (const Segment& segment : local) {
          float ax = 0.0f;
          float ay = 0.0f;
          float bx = 0.0f;
          float by = 0.0f;
          AffineApply(transform, segment.ax, segment.ay, &ax, &ay);
          AffineApply(transform, segment.bx, segment.by, &bx, &by);
          AddSegment(clip.segments, ax, ay, bx, by);
        }
        clips.push_back(std::move(clip));
        break;
      }
      case PaintCommandKind::kPopClip:
        if (!clips.empty()) {
          clips.pop_back();
        }
        break;
      case PaintCommandKind::kRect: {
        PaintRect rect = command.rect;
        if (translated) {
          rect.state = TranslatePaintState(command.rect.state, translate_x, translate_y);
        }
        DrawRect(surface, rect, clips);
        break;
      }
      case PaintCommandKind::kPath: {
        if (translated) {
          const PaintState state =
              TranslatePaintState(command.path.state, translate_x, translate_y);
          DrawPath(surface, command.path, state, clips);
        } else {
          DrawPath(surface, command.path, command.path.state, clips);
        }
        break;
      }
      case PaintCommandKind::kImage: {
        PaintImage image = command.image;
        if (translated) {
          image.state = TranslatePaintState(command.image.state, translate_x, translate_y);
        }
        DrawImage(ctx, surface, image, clips);
        break;
      }
      case PaintCommandKind::kText: {
        if (translated) {
          const PaintState state =
              TranslatePaintState(command.text.state, translate_x, translate_y);
          DrawText(ctx, surface, command.text, state, clips);
        } else {
          DrawText(ctx, surface, command.text, command.text.state, clips);
        }
        break;
      }
      case PaintCommandKind::kView3D: {
        PaintView3D view = command.view3d;
        if (translated) {
          view.state = TranslatePaintState(command.view3d.state, translate_x, translate_y);
        }
        const float det = std::fabs(view.state.transform.m[0] * view.state.transform.m[3] -
                                    view.state.transform.m[1] * view.state.transform.m[2]);
        const float scale = std::max(0.01f, std::sqrt(det));
        PaintView3D scaled = view;
        scaled.rect.w *= scale;
        scaled.rect.h *= scale;
        Image image;
        if (RenderView3DImage(ctx, scaled, &image)) {
          DrawCpuImage(surface, image, command.view3d.rect, view.state, clips);
        }
        break;
      }
      case PaintCommandKind::kPushLayer: {
        const size_t match = FindLayerEnd(sequence, position, end);
        Image layer;
        layer.width = static_cast<uint32_t>(surface.width);
        layer.height = static_cast<uint32_t>(surface.height);
        layer.stride = layer.width * 4;
        layer.rgba.assign(static_cast<size_t>(layer.stride) * layer.height, 0);
        Surface layer_surface{layer.rgba.data(), surface.width, surface.height,
                              static_cast<int>(layer.stride)};
        RenderSequence(ctx, sequence, position + 1, match, layer_surface, clips, translate_x,
                       translate_y);
        if (command.layer.shadow_color.a != 0) {
          Image shadow = layer;
          for (size_t pixel = 0; pixel + 3 < shadow.rgba.size(); pixel += 4) {
            shadow.rgba[pixel] = command.layer.shadow_color.r;
            shadow.rgba[pixel + 1] = command.layer.shadow_color.g;
            shadow.rgba[pixel + 2] = command.layer.shadow_color.b;
            shadow.rgba[pixel + 3] =
                static_cast<uint8_t>(static_cast<uint32_t>(shadow.rgba[pixel + 3]) *
                                     command.layer.shadow_color.a / 255u);
          }
          BlurImage(&shadow, command.layer.shadow_blur);
          CompositeImage(surface, shadow,
                         static_cast<int>(std::lround(command.layer.shadow_offset_x)),
                         static_cast<int>(std::lround(command.layer.shadow_offset_y)),
                         command.layer.opacity, command.layer.blend, {});
        }
        BlurImage(&layer, command.layer.blur);
        CompositeImage(surface, layer, 0, 0, command.layer.opacity, command.layer.blend, {});
        position = match;
        break;
      }
      case PaintCommandKind::kPopLayer:
        break;
    }
  }
}

}  // namespace wenyi::software
