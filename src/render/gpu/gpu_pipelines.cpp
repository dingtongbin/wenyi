// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_internal.h"

#include <cstddef>
#include <cstring>

#include "gpu2d_shaders.h"
#include "gpu2d_shaders_dxil.h"
#include "gpu_tile.h"

namespace wenyi::gpu {
namespace {

enum class ShaderKind : uint8_t {
  kVertex = 0,
  kRectVertex,
  kQuad,
  kGlyph,
  kRect,
  kRectUnclipped,
  kPath,
  kLayer,
  kRecolor,
  kBlur,
  kComposite,
  kOutput,
  kBlit,
  kTile,
};

SDL_GPUShader** ShaderSlot(GpuState& state, ShaderKind kind) {
  switch (kind) {
    case ShaderKind::kVertex:
      return &state.vertex_shader;
    case ShaderKind::kRectVertex:
      return &state.rect_vertex_shader;
    case ShaderKind::kQuad:
      return &state.quad_shader;
    case ShaderKind::kGlyph:
      return &state.glyph_shader;
    case ShaderKind::kRect:
      return &state.rect_shader;
    case ShaderKind::kRectUnclipped:
      return &state.rect_unclipped_shader;
    case ShaderKind::kPath:
      return &state.path_shader;
    case ShaderKind::kLayer:
      return &state.layer_shader;
    case ShaderKind::kRecolor:
      return &state.recolor_shader;
    case ShaderKind::kBlur:
      return &state.blur_shader;
    case ShaderKind::kComposite:
      return &state.composite_shader;
    case ShaderKind::kOutput:
      return &state.output_shader;
    case ShaderKind::kBlit:
      return &state.blit_shader;
    case ShaderKind::kTile:
      return &state.tile_shader;
  }
  return nullptr;
}

SDL_GPUShader* EnsureShader(GpuState& state, ShaderKind kind) {
  SDL_GPUShader** slot = ShaderSlot(state, kind);
  if (slot == nullptr) {
    return nullptr;
  }
  if (*slot != nullptr) {
    return *slot;
  }
  const bool dxil = state.driver == GpuDriver::kD3D12;
  const auto make = [&](const unsigned char* spirv, unsigned long long spirv_size,
                        const unsigned char* dxil_code, unsigned long long dxil_size,
                        SDL_GPUShaderStage stage, uint32_t samplers, uint32_t storage_buffers,
                        uint32_t uniform_buffers) {
    return CreateShader(state, dxil ? dxil_code : spirv, dxil ? dxil_size : spirv_size, stage,
                        samplers, storage_buffers, uniform_buffers, state.shader_format);
  };
  switch (kind) {
    case ShaderKind::kVertex:
      *slot = make(gpu_shaders::kGpu2dVertex, gpu_shaders::kGpu2dVertex_size,
                   gpu_shaders::kGpu2dVertexDxil, gpu_shaders::kGpu2dVertexDxil_size,
                   SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0);
      break;
    case ShaderKind::kRectVertex:
      *slot = make(gpu_shaders::kGpu2dRectVertex, gpu_shaders::kGpu2dRectVertex_size,
                   gpu_shaders::kGpu2dRectVertexDxil, gpu_shaders::kGpu2dRectVertexDxil_size,
                   SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 1);
      break;
    case ShaderKind::kQuad:
      *slot =
          make(gpu_shaders::kGpu2dQuad, gpu_shaders::kGpu2dQuad_size, gpu_shaders::kGpu2dQuadDxil,
               gpu_shaders::kGpu2dQuadDxil_size, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 0);
      break;
    case ShaderKind::kGlyph:
      *slot = make(gpu_shaders::kGpu2dGlyph, gpu_shaders::kGpu2dGlyph_size,
                   gpu_shaders::kGpu2dGlyphDxil, gpu_shaders::kGpu2dGlyphDxil_size,
                   SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 0);
      break;
    case ShaderKind::kRect:
      *slot =
          make(gpu_shaders::kGpu2dRect, gpu_shaders::kGpu2dRect_size, gpu_shaders::kGpu2dRectDxil,
               gpu_shaders::kGpu2dRectDxil_size, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
      break;
    case ShaderKind::kRectUnclipped:
      *slot = make(gpu_shaders::kGpu2dRectUnclipped, gpu_shaders::kGpu2dRectUnclipped_size,
                   gpu_shaders::kGpu2dRectUnclippedDxil, gpu_shaders::kGpu2dRectUnclippedDxil_size,
                   SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, 0);
      break;
    case ShaderKind::kPath:
      *slot =
          make(gpu_shaders::kGpu2dPath, gpu_shaders::kGpu2dPath_size, gpu_shaders::kGpu2dPathDxil,
               gpu_shaders::kGpu2dPathDxil_size, SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1, 1);
      break;
    case ShaderKind::kLayer:
      *slot = make(gpu_shaders::kGpu2dLayer, gpu_shaders::kGpu2dLayer_size,
                   gpu_shaders::kGpu2dLayerDxil, gpu_shaders::kGpu2dLayerDxil_size,
                   SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
      break;
    case ShaderKind::kRecolor:
      *slot = make(gpu_shaders::kGpu2dRecolor, gpu_shaders::kGpu2dRecolor_size,
                   gpu_shaders::kGpu2dRecolorDxil, gpu_shaders::kGpu2dRecolorDxil_size,
                   SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
      break;
    case ShaderKind::kBlur:
      *slot =
          make(gpu_shaders::kGpu2dBlur, gpu_shaders::kGpu2dBlur_size, gpu_shaders::kGpu2dBlurDxil,
               gpu_shaders::kGpu2dBlurDxil_size, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
      break;
    case ShaderKind::kComposite:
      *slot = make(gpu_shaders::kGpu2dComposite, gpu_shaders::kGpu2dComposite_size,
                   gpu_shaders::kGpu2dCompositeDxil, gpu_shaders::kGpu2dCompositeDxil_size,
                   SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 0);
      break;
    case ShaderKind::kOutput:
      *slot = make(gpu_shaders::kGpu2dOutput, gpu_shaders::kGpu2dOutput_size,
                   gpu_shaders::kGpu2dOutputDxil, gpu_shaders::kGpu2dOutputDxil_size,
                   SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1);
      break;
    case ShaderKind::kBlit:
      *slot =
          make(gpu_shaders::kGpu2dBlit, gpu_shaders::kGpu2dBlit_size, gpu_shaders::kGpu2dBlitDxil,
               gpu_shaders::kGpu2dBlitDxil_size, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
      break;
    case ShaderKind::kTile:
      *slot =
          make(gpu_shaders::kGpu2dTile, gpu_shaders::kGpu2dTile_size, gpu_shaders::kGpu2dTileDxil,
               gpu_shaders::kGpu2dTileDxil_size, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1);
      break;
  }
  return *slot;
}

SDL_GPUGraphicsPipeline** PipelineSlot(GpuState& state, PipelineKind kind) {
  switch (kind) {
    case PipelineKind::kQuad:
      return &state.quad_pipeline;
    case PipelineKind::kGlyph:
      return &state.glyph_pipeline;
    case PipelineKind::kRect:
      return &state.rect_pipeline;
    case PipelineKind::kRectUnclipped:
      return &state.rect_unclipped_pipeline;
    case PipelineKind::kPath:
      return &state.path_pipeline;
    case PipelineKind::kPathMask:
      return &state.path_mask_pipeline;
    case PipelineKind::kLayer:
      return &state.layer_pipeline;
    case PipelineKind::kRecolor:
      return &state.recolor_pipeline;
    case PipelineKind::kBlur:
      return &state.blur_pipeline;
    case PipelineKind::kComposite:
      return &state.composite_pipeline;
    case PipelineKind::kClear:
      return &state.clear_pipeline;
  }
  return nullptr;
}

}  // namespace

SDL_GPUShader* CreateShader(GpuState& state, const unsigned char* code,
                            unsigned long long code_size, SDL_GPUShaderStage stage,
                            uint32_t samplers, uint32_t storage_buffers, uint32_t uniform_buffers,
                            SDL_GPUShaderFormat format) {
  SDL_GPUShaderCreateInfo info = {};
  info.code = code;
  info.code_size = static_cast<size_t>(code_size);
  info.entrypoint = "main";
  info.format = format;
  info.stage = stage;
  info.num_samplers = samplers;
  info.num_storage_buffers = storage_buffers;
  info.num_uniform_buffers = uniform_buffers;
  return SDL_CreateGPUShader(state.device, &info);
}

SDL_GPUGraphicsPipeline* CreatePipeline(GpuState& state, SDL_GPUShader* vertex,
                                        SDL_GPUShader* fragment, SDL_GPUTextureFormat format,
                                        bool blend, bool vertex_input) {
  SDL_GPUGraphicsPipelineCreateInfo info = {};
  SDL_GPUVertexBufferDescription buffer = {};
  buffer.slot = 0;
  buffer.pitch = sizeof(Vertex);
  buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
  SDL_GPUVertexAttribute attributes[6] = {};
  attributes[0].location = 0;
  attributes[0].buffer_slot = 0;
  attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[0].offset = offsetof(Vertex, x);
  attributes[1].location = 1;
  attributes[1].buffer_slot = 0;
  attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[1].offset = offsetof(Vertex, u);
  attributes[2].location = 2;
  attributes[2].buffer_slot = 0;
  attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
  attributes[2].offset = offsetof(Vertex, r);
  attributes[3].location = 3;
  attributes[3].buffer_slot = 0;
  attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[3].offset = offsetof(Vertex, lx);
  attributes[4].location = 4;
  attributes[4].buffer_slot = 0;
  attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[4].offset = offsetof(Vertex, su);
  attributes[5].location = 5;
  attributes[5].buffer_slot = 0;
  attributes[5].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[5].offset = offsetof(Vertex, cu);
  info.vertex_shader = vertex;
  info.fragment_shader = fragment;
  if (vertex_input) {
    info.vertex_input_state.vertex_buffer_descriptions = &buffer;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = 6;
  }
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
  info.target_info.color_target_descriptions = nullptr;
  SDL_GPUColorTargetDescription target = {};
  target.format = format;
  if (blend) {
    target.blend_state.enable_blend = true;
    target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    target.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G |
                                          SDL_GPU_COLORCOMPONENT_B | SDL_GPU_COLORCOMPONENT_A;
  }
  info.target_info.color_target_descriptions = &target;
  info.target_info.num_color_targets = 1;
  return SDL_CreateGPUGraphicsPipeline(state.device, &info);
}

SDL_GPUGraphicsPipeline* EnsurePipeline(GpuState& state, PipelineKind kind) {
  SDL_GPUGraphicsPipeline** slot = PipelineSlot(state, kind);
  if (slot == nullptr) {
    return nullptr;
  }
  if (*slot != nullptr) {
    return *slot;
  }
  const auto shader = [&](ShaderKind shader_kind) { return EnsureShader(state, shader_kind); };
  SDL_GPUShader* vertex = nullptr;
  SDL_GPUShader* fragment = nullptr;
  SDL_GPUTextureFormat format = state.target_format;
  bool blend = true;
  bool vertex_input = true;
  switch (kind) {
    case PipelineKind::kQuad:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kQuad);
      break;
    case PipelineKind::kGlyph:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kGlyph);
      break;
    case PipelineKind::kRect:
      vertex = shader(ShaderKind::kRectVertex);
      fragment = shader(ShaderKind::kRect);
      vertex_input = false;
      break;
    case PipelineKind::kRectUnclipped:
      vertex = shader(ShaderKind::kRectVertex);
      fragment = shader(ShaderKind::kRectUnclipped);
      vertex_input = false;
      break;
    case PipelineKind::kPath:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kPath);
      break;
    case PipelineKind::kPathMask:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kPath);
      format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
      blend = false;
      break;
    case PipelineKind::kLayer:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kLayer);
      break;
    case PipelineKind::kRecolor:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kRecolor);
      blend = false;
      break;
    case PipelineKind::kBlur:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kBlur);
      blend = false;
      break;
    case PipelineKind::kComposite:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kComposite);
      blend = false;
      break;
    case PipelineKind::kClear:
      vertex = shader(ShaderKind::kVertex);
      fragment = shader(ShaderKind::kQuad);
      blend = false;
      break;
  }
  if (vertex == nullptr || fragment == nullptr) {
    return nullptr;
  }
  SDL_GPUGraphicsPipeline* pipeline =
      CreatePipeline(state, vertex, fragment, format, blend, vertex_input);
  if (pipeline == nullptr) {
    return nullptr;
  }
  *slot = pipeline;
  return pipeline;
}

SDL_GPUGraphicsPipeline* EnsureOutputPipeline(GpuState& state) {
  if (state.output_pipeline != nullptr) {
    return state.output_pipeline;
  }
  if (state.output_mode == 0) {
    return nullptr;
  }
  SDL_GPUShader* vertex = EnsureShader(state, ShaderKind::kVertex);
  SDL_GPUShader* fragment = EnsureShader(state, ShaderKind::kOutput);
  if (vertex == nullptr || fragment == nullptr) {
    return nullptr;
  }
  state.output_pipeline = CreatePipeline(state, vertex, fragment, state.swapchain_format, false);
  return state.output_pipeline;
}

SDL_GPUGraphicsPipeline* EnsureBlitPipeline(GpuState& state) {
  if (state.blit_pipeline != nullptr) {
    return state.blit_pipeline;
  }
  SDL_GPUShader* vertex = EnsureShader(state, ShaderKind::kVertex);
  SDL_GPUShader* fragment = EnsureShader(state, ShaderKind::kBlit);
  if (vertex == nullptr || fragment == nullptr) {
    return nullptr;
  }
  state.blit_pipeline = CreatePipeline(state, vertex, fragment, state.target_format, false);
  return state.blit_pipeline;
}

SDL_GPUGraphicsPipeline* EnsureTilePipeline(GpuState& state) {
  if (state.tile_pipeline != nullptr) {
    return state.tile_pipeline;
  }
  SDL_GPUShader* vertex = EnsureShader(state, ShaderKind::kVertex);
  SDL_GPUShader* fragment = EnsureShader(state, ShaderKind::kTile);
  if (vertex == nullptr || fragment == nullptr) {
    return nullptr;
  }
  state.tile_pipeline = CreatePipeline(state, vertex, fragment, state.target_format, false);
  return state.tile_pipeline;
}

bool PrewarmCommon2DPipelines(GpuState& state) {
  if (state.device == nullptr) {
    return false;
  }
  // Prewarm only the base 2D pipelines an ordinary UI frame can touch: boxes
  // (clipped and unclipped rect batches), text glyphs and images. Core path /
  // clip-mask pipelines are the most expensive to compile and stay lazy along
  // with the effects (layer, recolor, blur, composite), HDR output, scaled tile
  // and View3D resources. The D3D12 1:1 SDR present uses the blit pipeline while
  // Vulkan uses a texture copy, so only D3D12 needs that present shader warm.
  const PipelineKind common[] = {
      PipelineKind::kRectUnclipped,
      PipelineKind::kRect,
      PipelineKind::kQuad,
      PipelineKind::kGlyph,
  };
  for (PipelineKind kind : common) {
    if (EnsurePipeline(state, kind) == nullptr) {
      return false;
    }
  }
  if (state.driver == GpuDriver::kD3D12 && EnsureBlitPipeline(state) == nullptr) {
    return false;
  }
  return true;
}

SDL_GPUTexture* CreateTexture(GpuState& state, uint32_t width, uint32_t height,
                              SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage) {
  SDL_GPUTextureCreateInfo info = {};
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = format;
  info.usage = usage;
  info.width = width;
  info.height = height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  info.sample_count = SDL_GPU_SAMPLECOUNT_1;
  return SDL_CreateGPUTexture(state.device, &info);
}

bool EnsureGpuSamplers(GpuState& state) {
  if (state.device == nullptr) {
    return false;
  }
  if (state.sampler_linear == nullptr) {
    SDL_GPUSamplerCreateInfo sampler_info = {};
    sampler_info.min_filter = SDL_GPU_FILTER_LINEAR;
    sampler_info.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.min_lod = 0.0f;
    sampler_info.max_lod = 0.0f;
    state.sampler_linear = SDL_CreateGPUSampler(state.device, &sampler_info);
  }
  if (state.sampler_nearest == nullptr) {
    SDL_GPUSamplerCreateInfo sampler_info = {};
    sampler_info.min_filter = SDL_GPU_FILTER_NEAREST;
    sampler_info.mag_filter = SDL_GPU_FILTER_NEAREST;
    sampler_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_info.min_lod = 0.0f;
    sampler_info.max_lod = 0.0f;
    state.sampler_nearest = SDL_CreateGPUSampler(state.device, &sampler_info);
  }
  return state.sampler_linear != nullptr && state.sampler_nearest != nullptr;
}

void ReleasePipelines(GpuState& state) {
  auto release = [&](SDL_GPUGraphicsPipeline** pipeline) {
    if (pipeline != nullptr && *pipeline != nullptr) {
      SDL_ReleaseGPUGraphicsPipeline(state.device, *pipeline);
      *pipeline = nullptr;
    }
  };
  release(&state.quad_pipeline);
  release(&state.glyph_pipeline);
  release(&state.rect_pipeline);
  release(&state.rect_unclipped_pipeline);
  release(&state.path_pipeline);
  release(&state.path_mask_pipeline);
  release(&state.layer_pipeline);
  release(&state.recolor_pipeline);
  release(&state.blur_pipeline);
  release(&state.composite_pipeline);
  release(&state.clear_pipeline);
  release(&state.output_pipeline);
  release(&state.blit_pipeline);
  release(&state.tile_pipeline);
}

bool SetOutputFormat(GpuState& state, SDL_GPUTextureFormat swapchain_format, int output_mode) {
  if (state.device == nullptr) {
    return false;
  }
  const SDL_GPUTextureFormat working_format =
      output_mode == 0 ? swapchain_format : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  if (state.target_format == working_format && state.swapchain_format == swapchain_format &&
      state.output_mode == output_mode && state.output_hdr == (output_mode == 1)) {
    return true;
  }
  ReleasePipelines(state);
  ++state.output_format_generation;
  state.retained_snapshot = nullptr;
  state.target_format = working_format;
  state.swapchain_format = swapchain_format;
  state.output_mode = output_mode;
  state.output_hdr = output_mode == 1;
  if (state.frame_target.texture != nullptr) {
    SDL_ReleaseGPUTexture(state.device, state.frame_target.texture);
    state.frame_target.texture = nullptr;
  }
  ReleaseTileCache(state);
  ReleaseTransientPools(state);
  ReleaseLayerCache(state);
  state.frame_width = 0;
  state.frame_height = 0;
  state.frame_valid = false;
  state.frame_analysis.clear();
  state.cached_image.rgba.clear();
  if (!PrewarmCommon2DPipelines(state)) {
    return false;
  }
  return true;
}

}  // namespace wenyi::gpu
