// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_renderer.h"

#include "render/software/software_command_sequence.h"
#include "render/software/software_internal.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace wenyi {
namespace software {

void RenderRange(wy_context* ctx, const std::vector<PaintCommand>& commands, size_t begin,
                 size_t end, Surface& surface, std::vector<Clip> clips) {
  DirectSequence sequence{commands};
  RenderSequence(ctx, sequence, begin, end, surface, std::move(clips), 0.0f, 0.0f);
}

void RenderIndexedCommands(wy_context* ctx, const std::vector<PaintCommand>& commands,
                           const std::vector<uint32_t>& indices, Surface& surface,
                           std::vector<Clip> clips, float translate_x, float translate_y) {
  RenderIndexedCommands(ctx, commands, indices.data(), indices.size(), surface, std::move(clips),
                        translate_x, translate_y);
}

void RenderIndexedCommands(wy_context* ctx, const std::vector<PaintCommand>& commands,
                           const uint32_t* indices, size_t index_count, Surface& surface,
                           std::vector<Clip> clips, float translate_x, float translate_y) {
  IndexedSequence sequence{commands, indices};
  RenderSequence(ctx, sequence, 0, index_count, surface, std::move(clips), translate_x,
                 translate_y);
}

}  // namespace software

}  // namespace wenyi
