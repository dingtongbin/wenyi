// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_renderer.h"

#include "render/software/software_internal.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "paint/tile_scheduler.h"
#include "text/font.h"

namespace wenyi {
namespace software {

Clip BuildClip(const PaintClip& clip) {
  Clip result;
  result.rule = clip.fill_rule;
  std::vector<Segment> local;
  if (clip.rect) {
    const wy_rect rect = clip.rect_value;
    AddSegment(local, rect.x, rect.y, rect.x + rect.w, rect.y);
    AddSegment(local, rect.x + rect.w, rect.y, rect.x + rect.w, rect.y + rect.h);
    AddSegment(local, rect.x + rect.w, rect.y + rect.h, rect.x, rect.y + rect.h);
    AddSegment(local, rect.x, rect.y + rect.h, rect.x, rect.y);
  } else {
    FlattenPath(clip.verbs, local, false);
  }
  result.segments.reserve(local.size());
  for (const Segment& segment : local) {
    float ax = 0.0f;
    float ay = 0.0f;
    float bx = 0.0f;
    float by = 0.0f;
    AffineApply(clip.transform, segment.ax, segment.ay, &ax, &ay);
    AffineApply(clip.transform, segment.bx, segment.by, &bx, &by);
    AddSegment(result.segments, ax, ay, bx, by);
  }
  return result;
}

size_t FindLayerEnd(const std::vector<PaintCommand>& commands, size_t start, size_t end) {
  int depth = 1;
  for (size_t index = start + 1; index < end; ++index) {
    if (commands[index].kind == PaintCommandKind::kPushLayer) {
      ++depth;
    } else if (commands[index].kind == PaintCommandKind::kPopLayer) {
      --depth;
      if (depth == 0) {
        return index;
      }
    }
  }
  return end;
}

void RenderRange(wy_context* ctx, const std::vector<PaintCommand>& commands, size_t begin,
                 size_t end, Surface& surface, std::vector<Clip> clips) {
  for (size_t index = begin; index < end; ++index) {
    const PaintCommand& command = commands[index];
    switch (command.kind) {
      case PaintCommandKind::kPushClipRect:
      case PaintCommandKind::kPushClipPath:
        clips.push_back(BuildClip(command.clip));
        break;
      case PaintCommandKind::kPopClip:
        if (!clips.empty()) {
          clips.pop_back();
        }
        break;
      case PaintCommandKind::kRect:
        DrawRect(surface, command.rect, clips);
        break;
      case PaintCommandKind::kPath:
        DrawPath(surface, command.path, clips);
        break;
      case PaintCommandKind::kImage:
        DrawImage(ctx, surface, command.image, clips);
        break;
      case PaintCommandKind::kText:
        DrawText(ctx, surface, command.text, clips);
        break;
      case PaintCommandKind::kView3D: {
        const float det =
            std::fabs(command.view3d.state.transform.m[0] * command.view3d.state.transform.m[3] -
                      command.view3d.state.transform.m[1] * command.view3d.state.transform.m[2]);
        const float scale = std::max(0.01f, std::sqrt(det));
        PaintView3D scaled = command.view3d;
        scaled.rect.w *= scale;
        scaled.rect.h *= scale;
        Image image;
        if (RenderView3DImage(ctx, scaled, &image)) {
          DrawCpuImage(surface, image, command.view3d.rect, command.view3d.state, clips);
        }
        break;
      }
      case PaintCommandKind::kPushLayer: {
        const size_t match = FindLayerEnd(commands, index, end);
        Image layer;
        layer.width = static_cast<uint32_t>(surface.width);
        layer.height = static_cast<uint32_t>(surface.height);
        layer.stride = layer.width * 4;
        layer.rgba.assign(static_cast<size_t>(layer.stride) * layer.height, 0);
        Surface layer_surface{layer.rgba.data(), surface.width, surface.height, surface.stride};
        RenderRange(ctx, commands, index + 1, match, layer_surface, clips);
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
        index = match;
        break;
      }
      case PaintCommandKind::kPopLayer:
        break;
    }
  }
}

}  // namespace software

}  // namespace wenyi
