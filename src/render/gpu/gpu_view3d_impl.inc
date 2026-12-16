// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Included by gpu_executor.cpp so the View3D implementation stays in the
// existing renderer translation unit without a build-system source addition.
namespace wenyi::gpu {
namespace {

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

Vec3 Sub(Vec3 a, Vec3 b) { return Vec3{a.x - b.x, a.y - b.y, a.z - b.z}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) {
  return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 Normalize(Vec3 value) {
  const float length = std::sqrt(Dot(value, value));
  if (length <= 0.000001f) {
    return Vec3{0.0f, 0.0f, 0.0f};
  }
  return Vec3{value.x / length, value.y / length, value.z / length};
}

// Column-major 4x4 multiply, matching the shader's mat4 * vec4 convention.
void Multiply4x4(const float a[16], const float b[16], float out[16]) {
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      float value = 0.0f;
      for (int k = 0; k < 4; ++k) {
        value += a[k * 4 + row] * b[column * 4 + k];
      }
      out[column * 4 + row] = value;
    }
  }
}

// Builds the same right-handed look-at matrix as the software reference.
void BuildViewMatrix(const wy_camera& camera, float out[16]) {
  const Vec3 eye{camera.position[0], camera.position[1], camera.position[2]};
  const Vec3 target{camera.target[0], camera.target[1], camera.target[2]};
  const Vec3 up{camera.up[0], camera.up[1], camera.up[2]};
  const Vec3 forward = Normalize(Sub(target, eye));
  Vec3 right = Normalize(Cross(forward, up));
  if (Dot(right, right) < 0.000001f) {
    right = Vec3{1.0f, 0.0f, 0.0f};
  }
  const Vec3 corrected_up = Cross(right, forward);
  std::memset(out, 0, sizeof(float) * 16);
  out[0] = right.x;
  out[4] = right.y;
  out[8] = right.z;
  out[12] = -Dot(right, eye);
  out[1] = corrected_up.x;
  out[5] = corrected_up.y;
  out[9] = corrected_up.z;
  out[13] = -Dot(corrected_up, eye);
  out[2] = -forward.x;
  out[6] = -forward.y;
  out[10] = -forward.z;
  out[14] = Dot(forward, eye);
  out[15] = 1.0f;
}

// SDL3 GPU clip space uses z in [0, 1] with 0 at the near plane. The software
// reference uses [-1, 1]; both normalize to [0, 1] for diagnostic comparison.
void BuildProjectionMatrix(const wy_camera& camera, float aspect, float out[16]) {
  constexpr float kPi = 3.14159265358979323846f;
  const float near_z = camera.near_z;
  const float far_z = camera.far_z;
  std::memset(out, 0, sizeof(float) * 16);
  if (camera.projection == WY_PROJECTION_ORTHOGRAPHIC) {
    const float half_h = std::max(0.0001f, camera.ortho_height) * 0.5f;
    const float half_w = half_h * std::max(0.0001f, aspect);
    out[0] = 1.0f / half_w;
    out[5] = 1.0f / half_h;
    out[10] = 1.0f / (near_z - far_z);
    out[14] = near_z / (near_z - far_z);
    out[15] = 1.0f;
    return;
  }
  const float f = 1.0f / std::tan(camera.fov_y_degrees * kPi / 360.0f);
  out[0] = f / std::max(0.0001f, aspect);
  out[5] = f;
  out[10] = far_z / (near_z - far_z);
  out[11] = -1.0f;
  out[14] = far_z * near_z / (near_z - far_z);
}

void WriteFloat(uint8_t* data, size_t index, float value) {
  std::memcpy(data + index * sizeof(float), &value, sizeof(float));
}

void WriteUint(uint8_t* data, size_t index, uint32_t value) {
  std::memcpy(data + index * sizeof(uint32_t), &value, sizeof(uint32_t));
}

void PackView3DUniform(const float mvp[16], const float model[16], const wy_color& base,
                       const float light[3], uint32_t instance_id, bool lambert, bool has_texture,
                       View3DDraw* draw) {
  std::memcpy(draw->vertex_uniform.data(), mvp, sizeof(float) * 16);
  std::memcpy(draw->vertex_uniform.data() + 64, model, sizeof(float) * 16);
  WriteFloat(draw->vertex_uniform.data(), 32, base.r / 255.0f);
  WriteFloat(draw->vertex_uniform.data(), 33, base.g / 255.0f);
  WriteFloat(draw->vertex_uniform.data(), 34, base.b / 255.0f);
  WriteFloat(draw->vertex_uniform.data(), 35, base.a / 255.0f);
  WriteFloat(draw->vertex_uniform.data(), 36, light[0]);
  WriteFloat(draw->vertex_uniform.data(), 37, light[1]);
  WriteFloat(draw->vertex_uniform.data(), 38, light[2]);
  WriteFloat(draw->vertex_uniform.data(), 39, 0.0f);
  WriteUint(draw->vertex_uniform.data(), 40, instance_id);
  WriteUint(draw->vertex_uniform.data(), 41, 0u);
  WriteUint(draw->vertex_uniform.data(), 42, 0u);
  WriteUint(draw->vertex_uniform.data(), 43, 0u);
  draw->vertex_uniform_size = 176;
  WriteFloat(draw->fragment_uniform.data(), 0, lambert ? 1.0f : 0.0f);
  WriteFloat(draw->fragment_uniform.data(), 1, has_texture ? 1.0f : 0.0f);
  WriteFloat(draw->fragment_uniform.data(), 2, 0.0f);
  WriteFloat(draw->fragment_uniform.data(), 3, 0.0f);
  draw->fragment_uniform_size = 16;
}

SDL_GPUSampleCount ToSampleCount(uint32_t samples) {
  return samples >= 4 ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_1;
}

SDL_GPUTexture* CreateTargetTexture(GpuState& state, uint32_t width, uint32_t height,
                                    SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage,
                                    SDL_GPUSampleCount samples) {
  SDL_GPUTextureCreateInfo info = {};
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = format;
  info.usage = usage;
  info.width = width;
  info.height = height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  info.sample_count = samples;
  return SDL_CreateGPUTexture(state.device, &info);
}

SDL_GPUShader* CreateView3DShader(GpuState& state, const unsigned char* code,
                                  unsigned long long code_size, SDL_GPUShaderStage stage,
                                  uint32_t samplers) {
  SDL_GPUShaderCreateInfo info = {};
  info.code = code;
  info.code_size = static_cast<size_t>(code_size);
  info.entrypoint = "main";
  info.format = state.shader_format;
  info.stage = stage;
  info.num_samplers = samplers;
  info.num_storage_buffers = 0;
  info.num_uniform_buffers = 1;
  return SDL_CreateGPUShader(state.device, &info);
}

SDL_GPUGraphicsPipeline* CreateView3DPipeline(GpuState& state, SDL_GPUSampleCount samples,
                                              bool cull_backfaces) {
  SDL_GPUVertexBufferDescription buffer = {};
  buffer.slot = 0;
  buffer.pitch = sizeof(View3DVertex);
  buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
  SDL_GPUVertexAttribute attributes[3] = {};
  attributes[0].location = 0;
  attributes[0].buffer_slot = 0;
  attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
  attributes[0].offset = offsetof(View3DVertex, px);
  attributes[1].location = 1;
  attributes[1].buffer_slot = 0;
  attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
  attributes[1].offset = offsetof(View3DVertex, nx);
  attributes[2].location = 2;
  attributes[2].buffer_slot = 0;
  attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[2].offset = offsetof(View3DVertex, u);

  SDL_GPUColorTargetDescription targets[2] = {};
  targets[0].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  targets[1].format = SDL_GPU_TEXTUREFORMAT_R32_UINT;

  SDL_GPUGraphicsPipelineCreateInfo info = {};
  info.vertex_shader = state.view3d_vertex_shader;
  info.fragment_shader = state.view3d_fragment_shader;
  info.vertex_input_state.vertex_buffer_descriptions = &buffer;
  info.vertex_input_state.num_vertex_buffers = 1;
  info.vertex_input_state.vertex_attributes = attributes;
  info.vertex_input_state.num_vertex_attributes = 3;
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = cull_backfaces ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.multisample_state.sample_count = samples;
  info.depth_stencil_state.enable_depth_test = true;
  info.depth_stencil_state.enable_depth_write = true;
  info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
  info.target_info.color_target_descriptions = targets;
  info.target_info.num_color_targets = 2;
  info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
  info.target_info.has_depth_stencil_target = true;
  return SDL_CreateGPUGraphicsPipeline(state.device, &info);
}

SDL_GPUTransferBuffer* CreateUploadTransfer(GpuState& state, uint32_t size) {
  SDL_GPUTransferBufferCreateInfo info = {};
  info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  info.size = size;
  return SDL_CreateGPUTransferBuffer(state.device, &info);
}

void ReleaseTextureLocal(GpuState& state, SDL_GPUTexture** texture) {
  if (*texture != nullptr) {
    SDL_ReleaseGPUTexture(state.device, *texture);
    *texture = nullptr;
  }
}

bool EnsureView3DShadersInternal(GpuState& state) {
  const bool dxil = state.driver == GpuDriver::kD3D12;
  if (state.view3d_vertex_shader == nullptr) {
    state.view3d_vertex_shader = CreateView3DShader(
        state, dxil ? gpu_shaders::kGpu3dVertexDxil : gpu_shaders::kGpu3dVertex,
        dxil ? gpu_shaders::kGpu3dVertexDxil_size : gpu_shaders::kGpu3dVertex_size,
        SDL_GPU_SHADERSTAGE_VERTEX, 0);
  }
  if (state.view3d_fragment_shader == nullptr) {
    state.view3d_fragment_shader = CreateView3DShader(
        state, dxil ? gpu_shaders::kGpu3dFragmentDxil : gpu_shaders::kGpu3dFragment,
        dxil ? gpu_shaders::kGpu3dFragmentDxil_size : gpu_shaders::kGpu3dFragment_size,
        SDL_GPU_SHADERSTAGE_FRAGMENT, 4);
  }
  return state.view3d_vertex_shader != nullptr && state.view3d_fragment_shader != nullptr;
}

SDL_GPUGraphicsPipeline* EnsureView3DPipelineInternal(GpuState& state, SDL_GPUSampleCount samples,
                                                      bool cull_backfaces) {
  SDL_GPUGraphicsPipeline** slot = nullptr;
  if (samples == SDL_GPU_SAMPLECOUNT_4) {
    slot = cull_backfaces ? &state.view3d_cull_msaa_pipeline : &state.view3d_nocull_msaa_pipeline;
  } else {
    slot = cull_backfaces ? &state.view3d_cull_pipeline : &state.view3d_nocull_pipeline;
  }
  if (*slot != nullptr) {
    return *slot;
  }
  if (!EnsureView3DShadersInternal(state)) {
    return nullptr;
  }
  *slot = CreateView3DPipeline(state, samples, cull_backfaces);
  return *slot;
}

}  // namespace

bool InitializeView3D(GpuState& state) {
  if (!EnsureView3DShadersInternal(state)) {
    ReleaseView3D(state);
    return false;
  }
  if (EnsureView3DPipelineInternal(state, SDL_GPU_SAMPLECOUNT_1, true) == nullptr ||
      EnsureView3DPipelineInternal(state, SDL_GPU_SAMPLECOUNT_1, false) == nullptr ||
      EnsureView3DPipelineInternal(state, SDL_GPU_SAMPLECOUNT_4, true) == nullptr ||
      EnsureView3DPipelineInternal(state, SDL_GPU_SAMPLECOUNT_4, false) == nullptr) {
    ReleaseView3D(state);
    return false;
  }
  return true;
}

void ReleaseView3D(GpuState& state) {
  auto release_pipeline = [&](SDL_GPUGraphicsPipeline** pipeline) {
    if (*pipeline != nullptr) {
      SDL_ReleaseGPUGraphicsPipeline(state.device, *pipeline);
      *pipeline = nullptr;
    }
  };
  release_pipeline(&state.view3d_cull_pipeline);
  release_pipeline(&state.view3d_nocull_pipeline);
  release_pipeline(&state.view3d_cull_msaa_pipeline);
  release_pipeline(&state.view3d_nocull_msaa_pipeline);
  auto release_shader = [&](SDL_GPUShader** shader) {
    if (*shader != nullptr) {
      SDL_ReleaseGPUShader(state.device, *shader);
      *shader = nullptr;
    }
  };
  release_shader(&state.view3d_vertex_shader);
  release_shader(&state.view3d_fragment_shader);
}

bool CreateView3DTargets(GpuState& state, const View3DSet& set, Target* target) {
  if (target == nullptr || set.width == 0 || set.height == 0) {
    return false;
  }
  const SDL_GPUSampleCount samples = ToSampleCount(set.sample_count);
  // SDL forbids SAMPLER usage on a multisample texture; MSAA color resolves
  // into the single-sample texture below instead.
  const SDL_GPUTextureUsageFlags color_usage =
      samples == SDL_GPU_SAMPLECOUNT_1
          ? (SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)
          : SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  target->texture = CreateTargetTexture(state, set.width, set.height,
                                        SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, color_usage, samples);
  target->depth_texture =
      CreateTargetTexture(state, set.width, set.height, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                          SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, samples);
  target->id_texture =
      CreateTargetTexture(state, set.width, set.height, SDL_GPU_TEXTUREFORMAT_R32_UINT,
                          SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, samples);
  if (target->texture == nullptr || target->depth_texture == nullptr ||
      target->id_texture == nullptr) {
    ReleaseTextureLocal(state, &target->id_texture);
    ReleaseTextureLocal(state, &target->depth_texture);
    ReleaseTextureLocal(state, &target->texture);
    return false;
  }
  if (samples != SDL_GPU_SAMPLECOUNT_1) {
    target->resolve_texture = CreateTargetTexture(
        state, set.width, set.height, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER, SDL_GPU_SAMPLECOUNT_1);
    if (target->resolve_texture == nullptr) {
      ReleaseTextureLocal(state, &target->id_texture);
      ReleaseTextureLocal(state, &target->depth_texture);
      ReleaseTextureLocal(state, &target->texture);
      return false;
    }
  }
  target->mask = false;
  target->needs_clear = true;
  target->pass_width = set.width;
  target->pass_height = set.height;
  target->pass_sample_count = set.sample_count >= 4 ? 4u : 1u;
  return true;
}

bool BuildView3D(GpuState& state, wy_context* ctx, const PaintView3D& view, uint32_t width,
                 uint32_t height, uint32_t sample_count, View3DSet* out) {
  if (ctx == nullptr || out == nullptr || width == 0 || height == 0) {
    return false;
  }
  out->width = width;
  out->height = height;
  out->sample_count = sample_count;
  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  float view_matrix[16] = {};
  float projection[16] = {};
  BuildViewMatrix(view.camera, view_matrix);
  BuildProjectionMatrix(view.camera, aspect, projection);
  const float light[3] = {0.45f, 0.8f, 0.35f};

  for (size_t instance_index = 0; instance_index < view.instances.size(); ++instance_index) {
    const PaintInstance& instance = view.instances[instance_index];
    const MeshResource* mesh = ctx->meshes.Get(instance.mesh);
    const MaterialResource* material = ctx->materials.Get(instance.material);
    if (mesh == nullptr || material == nullptr || mesh->indices.size() < 3) {
      continue;
    }
    const uint32_t first = static_cast<uint32_t>(out->vertices.size());
    for (size_t index = 0; index + 2 < mesh->indices.size(); index += 3) {
      const wy_vertex* triangle[3] = {&mesh->vertices[mesh->indices[index]],
                                      &mesh->vertices[mesh->indices[index + 1]],
                                      &mesh->vertices[mesh->indices[index + 2]]};
      for (const wy_vertex* vertex : triangle) {
        out->vertices.push_back(View3DVertex{
            vertex->position[0], vertex->position[1], vertex->position[2], vertex->normal[0],
            vertex->normal[1], vertex->normal[2], vertex->uv[0], vertex->uv[1]});
      }
    }
    const uint32_t count = static_cast<uint32_t>(out->vertices.size()) - first;
    if (count == 0) {
      continue;
    }
    float model[16] = {};
    std::memcpy(model, instance.transform, sizeof(model));
    float view_model[16] = {};
    float mvp[16] = {};
    Multiply4x4(view_matrix, model, view_model);
    Multiply4x4(projection, view_model, mvp);
    const bool has_texture =
        material->base_texture != 0 && ctx->textures.Get(material->base_texture) != nullptr;
    View3DDraw draw;
    draw.first_vertex = first;
    draw.vertex_count = count;
    draw.source_texture = has_texture ? material->base_texture : 0;
    draw.texture = state.white;
    draw.sampler = state.sampler_nearest;
    draw.cull_backfaces = material->cull_backfaces;
    PackView3DUniform(mvp, model, material->base_color, light,
                      static_cast<uint32_t>(instance_index + 1),
                      material->model == WY_MATERIAL_LAMBERT, has_texture, &draw);
    out->draws.push_back(draw);
  }

  if (out->draws.empty()) {
    return true;
  }
  out->vertex_bytes = static_cast<uint32_t>(out->vertices.size() * sizeof(View3DVertex));
  SDL_GPUBufferCreateInfo buffer_info = {};
  buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
  buffer_info.size = out->vertex_bytes;
  out->vertex_buffer = SDL_CreateGPUBuffer(state.device, &buffer_info);
  if (out->vertex_buffer == nullptr) {
    return false;
  }
  out->vertex_transfer = CreateUploadTransfer(state, out->vertex_bytes);
  if (out->vertex_transfer == nullptr) {
    return false;
  }
  void* mapped = SDL_MapGPUTransferBuffer(state.device, out->vertex_transfer, false);
  if (mapped == nullptr) {
    return false;
  }
  std::memcpy(mapped, out->vertices.data(), out->vertex_bytes);
  SDL_UnmapGPUTransferBuffer(state.device, out->vertex_transfer);
  return true;
}

void DestroyView3D(GpuState& state, View3DSet* set) {
  if (set == nullptr) {
    return;
  }
  if (state.device != nullptr && set->vertex_buffer != nullptr) {
    SDL_ReleaseGPUBuffer(state.device, set->vertex_buffer);
    set->vertex_buffer = nullptr;
  }
  if (state.device != nullptr && set->vertex_transfer != nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, set->vertex_transfer);
    set->vertex_transfer = nullptr;
  }
  set->vertices.clear();
  set->draws.clear();
}

bool ExecuteView3DPass(SDL_GPUCommandBuffer* command, GpuState& state, const Op& op) {
  const View3DSet* set = op.view3d;
  Target* target = op.target;
  if (command == nullptr || set == nullptr || target == nullptr || target->texture == nullptr ||
      target->depth_texture == nullptr || target->id_texture == nullptr) {
    return false;
  }
  if (!EnsureView3DShadersInternal(state)) {
    return false;
  }
  const bool msaa = target->pass_sample_count > 1;
  const SDL_GPUSampleCount samples = msaa ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_1;
  for (const View3DDraw& draw : set->draws) {
    if (EnsureView3DPipelineInternal(state, samples, draw.cull_backfaces) == nullptr) {
      return false;
    }
  }
  if (set->vertex_transfer != nullptr && set->vertex_buffer != nullptr && set->vertex_bytes != 0) {
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
    SDL_GPUTransferBufferLocation source = {};
    source.transfer_buffer = set->vertex_transfer;
    source.offset = 0;
    SDL_GPUBufferRegion destination = {};
    destination.buffer = set->vertex_buffer;
    destination.offset = 0;
    destination.size = set->vertex_bytes;
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
    SDL_EndGPUCopyPass(copy);
  }

  SDL_GPUColorTargetInfo colors[2] = {};
  colors[0].texture = target->texture;
  colors[0].mip_level = 0;
  colors[0].layer_or_depth_plane = 0;
  colors[0].clear_color = target->clear_color;
  colors[0].load_op = SDL_GPU_LOADOP_CLEAR;
  colors[0].store_op =
      target->resolve_texture != nullptr ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE;
  colors[0].resolve_texture = target->resolve_texture;
  colors[0].cycle_resolve_texture = true;
  colors[1].texture = target->id_texture;
  colors[1].mip_level = 0;
  colors[1].layer_or_depth_plane = 0;
  colors[1].clear_color = SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f};
  colors[1].load_op = SDL_GPU_LOADOP_CLEAR;
  colors[1].store_op = SDL_GPU_STOREOP_STORE;

  SDL_GPUDepthStencilTargetInfo depth = {};
  depth.texture = target->depth_texture;
  depth.clear_depth = 1.0f;
  depth.load_op = SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_STORE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.cycle = true;

  SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(command, colors, 2, &depth);
  if (pass == nullptr) {
    return false;
  }
  SDL_GPUViewport viewport = {};
  viewport.x = 0.0f;
  viewport.y = 0.0f;
  viewport.w = static_cast<float>(set->width);
  viewport.h = static_cast<float>(set->height);
  viewport.min_depth = 0.0f;
  viewport.max_depth = 1.0f;
  SDL_SetGPUViewport(pass, &viewport);

  SDL_GPUBufferBinding binding = {};
  binding.buffer = set->vertex_buffer;
  binding.offset = 0;
  SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
  for (const View3DDraw& draw : set->draws) {
    SDL_GPUGraphicsPipeline* pipeline =
        EnsureView3DPipelineInternal(state, samples, draw.cull_backfaces);
    if (pipeline == nullptr) {
      SDL_EndGPURenderPass(pass);
      return false;
    }
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_GPUTextureSamplerBinding samplers[4] = {};
    samplers[0].texture = draw.texture != nullptr ? draw.texture : state.white;
    samplers[0].sampler = draw.sampler != nullptr ? draw.sampler : state.sampler_nearest;
    for (int slot = 1; slot < 4; ++slot) {
      samplers[slot].texture = state.white;
      samplers[slot].sampler = state.sampler_linear;
    }
    SDL_BindGPUFragmentSamplers(pass, 0, samplers, 4);
    if (draw.vertex_uniform_size != 0) {
      SDL_PushGPUVertexUniformData(command, 0, draw.vertex_uniform.data(),
                                   draw.vertex_uniform_size);
    }
    if (draw.fragment_uniform_size != 0) {
      SDL_PushGPUFragmentUniformData(command, 0, draw.fragment_uniform.data(),
                                     draw.fragment_uniform_size);
    }
    SDL_DrawGPUPrimitives(pass, draw.vertex_count, 1, draw.first_vertex, 0);
  }
  SDL_EndGPURenderPass(pass);
  return true;
}

bool RenderView3DDiagnosticGpu(wy_context* ctx, const PaintView3D& view, View3DTargets* out) {
  if (ctx == nullptr || out == nullptr) {
    return false;
  }
  constexpr uint32_t kMaxViewDimension = 8192;
  const uint32_t width = static_cast<uint32_t>(std::max(0.0f, std::ceil(view.rect.w)));
  const uint32_t height = static_cast<uint32_t>(std::max(0.0f, std::ceil(view.rect.h)));
  if (width == 0 || height == 0 || width > kMaxViewDimension || height > kMaxViewDimension) {
    return false;
  }

  GpuState& state = State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!PrepareDevice(state, ctx->gpu_driver.c_str()) || !EnsureStaticGpuResources(state)) {
    return false;
  }

  View3DSet set;
  if (!BuildView3D(state, ctx, view, width, height, 1, &set)) {
    DestroyView3D(state, &set);
    return false;
  }

  struct OwnedMaterialTexture {
    SDL_GPUTexture* texture = nullptr;
    SDL_GPUTransferBuffer* transfer = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
  };
  std::vector<OwnedMaterialTexture> textures;
  bool ok = true;
  for (View3DDraw& draw : set.draws) {
    if (draw.source_texture == 0) {
      draw.texture = state.white;
      continue;
    }
    const TextureResource* resource = ctx->textures.Get(draw.source_texture);
    if (resource == nullptr || resource->width == 0 || resource->height == 0 ||
        resource->rgba.empty()) {
      draw.texture = state.white;
      continue;
    }
    OwnedMaterialTexture owned;
    owned.width = resource->width;
    owned.height = resource->height;
    owned.texture = CreateTargetTexture(state, resource->width, resource->height,
                                        SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                        SDL_GPU_TEXTUREUSAGE_SAMPLER, SDL_GPU_SAMPLECOUNT_1);
    owned.transfer = CreateUploadTransfer(
        state,
        static_cast<uint32_t>(static_cast<uint64_t>(resource->width) * resource->height * 4));
    textures.push_back(owned);
    if (owned.texture == nullptr || owned.transfer == nullptr) {
      ok = false;
      break;
    }
    std::vector<uint8_t> tight(static_cast<size_t>(resource->width) * resource->height * 4);
    for (uint32_t y = 0; y < resource->height; ++y) {
      std::memcpy(tight.data() + static_cast<size_t>(y) * resource->width * 4,
                  resource->rgba.data() + static_cast<size_t>(y) * resource->stride,
                  static_cast<size_t>(resource->width) * 4);
    }
    void* mapped = SDL_MapGPUTransferBuffer(state.device, owned.transfer, false);
    if (mapped == nullptr) {
      ok = false;
      break;
    }
    std::memcpy(mapped, tight.data(), tight.size());
    SDL_UnmapGPUTransferBuffer(state.device, owned.transfer);
    draw.texture = owned.texture;
  }

  Target target = {};
  target.clear_color = SDL_FColor{view.clear_color.r / 255.0f, view.clear_color.g / 255.0f,
                                  view.clear_color.b / 255.0f, view.clear_color.a / 255.0f};
  if (ok) {
    ok = CreateView3DTargets(state, set, &target);
  }

  const uint32_t color_bytes = width * height * 4;
  SDL_GPUTransferBuffer* color_download = nullptr;
  SDL_GPUTransferBuffer* depth_download = nullptr;
  SDL_GPUTransferBuffer* id_download = nullptr;
  SDL_GPUCommandBuffer* command = nullptr;
  if (ok) {
    SDL_GPUTransferBufferCreateInfo download_info = {};
    download_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    download_info.size = color_bytes;
    color_download = SDL_CreateGPUTransferBuffer(state.device, &download_info);
    depth_download = SDL_CreateGPUTransferBuffer(state.device, &download_info);
    id_download = SDL_CreateGPUTransferBuffer(state.device, &download_info);
    ok = color_download != nullptr && depth_download != nullptr && id_download != nullptr;
  }
  if (ok) {
    command = SDL_AcquireGPUCommandBuffer(state.device);
    ok = command != nullptr;
  }
  if (ok && !textures.empty()) {
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
    for (const OwnedMaterialTexture& owned : textures) {
      SDL_GPUTextureTransferInfo source = {};
      source.transfer_buffer = owned.transfer;
      source.offset = 0;
      source.pixels_per_row = owned.width;
      source.rows_per_layer = owned.height;
      SDL_GPUTextureRegion destination = {};
      destination.texture = owned.texture;
      destination.w = owned.width;
      destination.h = owned.height;
      destination.d = 1;
      SDL_UploadToGPUTexture(copy, &source, &destination, false);
    }
    SDL_EndGPUCopyPass(copy);
  }
  if (ok) {
    Op op;
    op.kind = OpKind::kView3DPass;
    op.target = &target;
    op.view3d = &set;
    ok = ExecuteView3DPass(command, state, op);
  }
  if (ok) {
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
    SDL_GPUTextureRegion color_region = {};
    color_region.texture = target.texture;
    color_region.w = width;
    color_region.h = height;
    color_region.d = 1;
    SDL_GPUTextureTransferInfo color_target_info = {};
    color_target_info.transfer_buffer = color_download;
    color_target_info.offset = 0;
    color_target_info.pixels_per_row = width;
    color_target_info.rows_per_layer = height;
    SDL_DownloadFromGPUTexture(copy, &color_region, &color_target_info);
    SDL_GPUTextureRegion depth_region = color_region;
    depth_region.texture = target.depth_texture;
    SDL_GPUTextureTransferInfo depth_target_info = color_target_info;
    depth_target_info.transfer_buffer = depth_download;
    SDL_DownloadFromGPUTexture(copy, &depth_region, &depth_target_info);
    SDL_GPUTextureRegion id_region = color_region;
    id_region.texture = target.id_texture;
    SDL_GPUTextureTransferInfo id_target_info = color_target_info;
    id_target_info.transfer_buffer = id_download;
    SDL_DownloadFromGPUTexture(copy, &id_region, &id_target_info);
    SDL_EndGPUCopyPass(copy);
  }
  if (ok) {
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(command);
    command = nullptr;
    if (fence != nullptr) {
      SDL_WaitForGPUFences(state.device, true, &fence, 1);
      SDL_ReleaseGPUFence(state.device, fence);
    } else {
      SDL_WaitForGPUIdle(state.device);
    }
  }
  if (command != nullptr) {
    SDL_CancelGPUCommandBuffer(command);
  }

  if (ok) {
    out->width = width;
    out->height = height;
    out->color.assign(color_bytes, 0);
    out->depth.assign(static_cast<size_t>(width) * height, 1.0f);
    out->ids.assign(static_cast<size_t>(width) * height, 0u);
    const void* color_read = SDL_MapGPUTransferBuffer(state.device, color_download, false);
    const void* depth_read = SDL_MapGPUTransferBuffer(state.device, depth_download, false);
    const void* id_read = SDL_MapGPUTransferBuffer(state.device, id_download, false);
    if (color_read != nullptr) {
      std::memcpy(out->color.data(), color_read, color_bytes);
      SDL_UnmapGPUTransferBuffer(state.device, color_download);
    }
    if (depth_read != nullptr) {
      std::memcpy(out->depth.data(), depth_read, static_cast<size_t>(width) * height * 4);
      SDL_UnmapGPUTransferBuffer(state.device, depth_download);
    }
    if (id_read != nullptr) {
      std::memcpy(out->ids.data(), id_read, static_cast<size_t>(width) * height * 4);
      SDL_UnmapGPUTransferBuffer(state.device, id_download);
    }
    ok = color_read != nullptr && depth_read != nullptr && id_read != nullptr;
  }

  for (OwnedMaterialTexture& owned : textures) {
    ReleaseTextureLocal(state, &owned.texture);
    if (owned.transfer != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, owned.transfer);
      owned.transfer = nullptr;
    }
  }
  ReleaseTextureLocal(state, &target.resolve_texture);
  ReleaseTextureLocal(state, &target.id_texture);
  ReleaseTextureLocal(state, &target.depth_texture);
  ReleaseTextureLocal(state, &target.texture);
  DestroyView3D(state, &set);
  if (color_download != nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, color_download);
  }
  if (depth_download != nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, depth_download);
  }
  if (id_download != nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, id_download);
  }
  return ok;
}

}  // namespace wenyi::gpu
