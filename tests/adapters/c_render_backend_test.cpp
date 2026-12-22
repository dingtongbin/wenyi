// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/*
 * Reference contract test for the v2 C render backend tier.
 *
 * The accelerated backend here is a contract fake: it consumes the public
 * display list and records it, but it does not create a GPU device. A real
 * accelerated C backend remains not-wired and must not be inferred from this
 * test. The fake proves that a third-party backend can render (software tier)
 * and present (accelerated tier) without private headers, and that an
 * accelerated backend never receives a software pixel target.
 */
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_backend.h"

namespace {

constexpr uint32_t kFeatureBits =
    WY_RENDER_CAP_2D | WY_RENDER_CAP_PATH_FILL | WY_RENDER_CAP_PATH_STROKE |
    WY_RENDER_CAP_GRADIENT | WY_RENDER_CAP_CLIP | WY_RENDER_CAP_LAYER | WY_RENDER_CAP_BLUR |
    WY_RENDER_CAP_SHADOW | WY_RENDER_CAP_IMAGE | WY_RENDER_CAP_TEXT | WY_RENDER_CAP_VIEW3D;

enum CommandBit : uint32_t {
  kRect = 1u << WY_BACKEND_COMMAND_RECT,
  kPath = 1u << WY_BACKEND_COMMAND_PATH,
  kImage = 1u << WY_BACKEND_COMMAND_IMAGE,
  kText = 1u << WY_BACKEND_COMMAND_TEXT,
  kPushClipRect = 1u << WY_BACKEND_COMMAND_PUSH_CLIP_RECT,
  kPushClipPath = 1u << WY_BACKEND_COMMAND_PUSH_CLIP_PATH,
  kPopClip = 1u << WY_BACKEND_COMMAND_POP_CLIP,
  kPushLayer = 1u << WY_BACKEND_COMMAND_PUSH_LAYER,
  kPopLayer = 1u << WY_BACKEND_COMMAND_POP_LAYER,
  kView3D = 1u << WY_BACKEND_COMMAND_VIEW3D,
};

constexpr uint32_t kAllCommandKinds = kRect | kPath | kImage | kText | kPushClipRect |
                                      kPushClipPath | kPopClip | kPushLayer | kPopLayer;

struct BackendState {
  int create_calls = 0;
  int destroy_calls = 0;
  int software_calls = 0;
  int attach_calls = 0;
  int detach_calls = 0;
  int present_calls = 0;
  uint32_t observed_kinds = 0;
  int failures = 0;
  int texture_queries = 0;
  int font_queries = 0;
  int mesh_queries = 0;
  int material_queries = 0;
  void* last_window = nullptr;
};

BackendState g_software;
BackendState g_accelerated;

bool Check(bool condition, const char* label) {
  if (!condition) {
    std::fprintf(stderr, "c render backend check failed: %s\n", label);
  }
  return condition;
}

void* SoftwareCreate(const wy_backend_config* config) {
  if (config == nullptr || config->struct_size < sizeof(*config) ||
      config->renderer != WY_RENDERER_SOFTWARE) {
    ++g_software.failures;
  }
  ++g_software.create_calls;
  return &g_software;
}

void SoftwareDestroy(void* handle) {
  if (handle != &g_software) {
    ++g_software.failures;
  }
  ++g_software.destroy_calls;
}

int SoftwareRender(void* handle, const wy_backend_frame* frame) {
  ++g_software.software_calls;
  if (handle != &g_software || frame == nullptr || frame->struct_size < sizeof(*frame) ||
      frame->abi_version != WY_VERSION_PACKED || frame->kind != WY_BACKEND_FRAME_SOFTWARE ||
      frame->pixels == nullptr || frame->stride < static_cast<uint32_t>(frame->width) * 4 ||
      frame->commands != nullptr || frame->resources != nullptr || frame->width <= 0 ||
      frame->height <= 0) {
    ++g_software.failures;
    return 1;
  }
  auto* pixels = static_cast<uint8_t*>(frame->pixels);
  for (int32_t y = 0; y < frame->height; ++y) {
    for (int32_t x = 0; x < frame->width; ++x) {
      uint8_t* pixel = pixels + static_cast<size_t>(y) * frame->stride + static_cast<size_t>(x) * 4;
      pixel[0] = 17;
      pixel[1] = 34;
      pixel[2] = 51;
      pixel[3] = 255;
    }
  }
  return 0;
}

void* AcceleratedCreate(const wy_backend_config* config) {
  if (config == nullptr || config->struct_size < sizeof(*config) ||
      config->renderer != WY_RENDERER_GPU) {
    ++g_accelerated.failures;
  }
  ++g_accelerated.create_calls;
  return &g_accelerated;
}

void AcceleratedDestroy(void* handle) {
  if (handle != &g_accelerated) {
    ++g_accelerated.failures;
  }
  ++g_accelerated.destroy_calls;
}

int AcceleratedAttach(void* handle, const wy_backend_surface* surface) {
  ++g_accelerated.attach_calls;
  if (handle != &g_accelerated || surface == nullptr || surface->struct_size < sizeof(*surface) ||
      surface->native_window == nullptr || surface->width <= 0 || surface->height <= 0 ||
      surface->present_mode < WY_PRESENT_MODE_DEFAULT ||
      surface->present_mode > WY_PRESENT_MODE_IMMEDIATE || surface->max_frames_in_flight < 1 ||
      surface->max_frames_in_flight > 3) {
    ++g_accelerated.failures;
    return 1;
  }
  g_accelerated.last_window = surface->native_window;
  return 0;
}

void AcceleratedDetach(void* handle, void* native_window) {
  ++g_accelerated.detach_calls;
  if (handle != &g_accelerated || native_window != g_accelerated.last_window) {
    ++g_accelerated.failures;
  }
}

int AcceleratedPresent(void* handle, const wy_backend_frame* frame,
                       const wy_backend_surface* surface) {
  ++g_accelerated.present_calls;
  if (handle != &g_accelerated || frame == nullptr || surface == nullptr ||
      frame->struct_size < sizeof(*frame) || frame->abi_version != WY_VERSION_PACKED ||
      frame->kind != WY_BACKEND_FRAME_ACCELERATED || frame->pixels != nullptr ||
      frame->commands == nullptr || frame->command_count == 0 || frame->resources == nullptr ||
      frame->resources->struct_size < sizeof(*frame->resources) ||
      frame->resources->user == nullptr || surface->native_window != g_accelerated.last_window ||
      surface->max_frames_in_flight < 1 || surface->max_frames_in_flight > 3) {
    ++g_accelerated.failures;
    return 1;
  }

  const wy_backend_resources* resources = frame->resources;
  for (uint32_t index = 0; index < frame->command_count; ++index) {
    const wy_backend_command& command = frame->commands[index];
    if (command.kind < 0 || command.kind > WY_BACKEND_COMMAND_VIEW3D) {
      ++g_accelerated.failures;
      continue;
    }
    g_accelerated.observed_kinds |= 1u << command.kind;
    switch (command.kind) {
      case WY_BACKEND_COMMAND_PATH: {
        if (command.path.verb_count == 0 || command.path.verbs == nullptr) {
          ++g_accelerated.failures;
        }
        if (command.path.use_gradient &&
            (command.path.gradient.stops == nullptr || command.path.gradient.stop_count < 2)) {
          ++g_accelerated.failures;
        }
        if (command.path.stroke && command.path.dash_count > 0 && command.path.dash == nullptr) {
          ++g_accelerated.failures;
        }
        break;
      }
      case WY_BACKEND_COMMAND_PUSH_CLIP_PATH:
        if (command.clip.verb_count == 0 || command.clip.verbs == nullptr) {
          ++g_accelerated.failures;
        }
        break;
      case WY_BACKEND_COMMAND_IMAGE: {
        wy_backend_texture_info info = {};
        ++g_accelerated.texture_queries;
        if (resources->texture == nullptr ||
            resources->texture(resources->user, command.image.texture, &info) != 0 ||
            info.struct_size < sizeof(info) || info.pixels == nullptr || info.width == 0 ||
            info.height == 0 || info.stride < info.width * 4) {
          ++g_accelerated.failures;
        }
        break;
      }
      case WY_BACKEND_COMMAND_TEXT: {
        wy_backend_font_info info = {};
        ++g_accelerated.font_queries;
        if (resources->font == nullptr ||
            resources->font(resources->user, command.text.style.font, &info) != 0 ||
            info.struct_size < sizeof(info) || info.data == nullptr || info.size == 0 ||
            command.text.text == nullptr || command.text.text_len == 0) {
          ++g_accelerated.failures;
        }
        break;
      }
      case WY_BACKEND_COMMAND_VIEW3D: {
        if (command.view3d.instance_count == 0 || command.view3d.instances == nullptr) {
          ++g_accelerated.failures;
          break;
        }
        for (uint32_t instance_index = 0; instance_index < command.view3d.instance_count;
             ++instance_index) {
          const wy_backend_instance& instance = command.view3d.instances[instance_index];
          wy_backend_mesh_info mesh = {};
          wy_backend_material_info material = {};
          ++g_accelerated.mesh_queries;
          ++g_accelerated.material_queries;
          if (resources->mesh == nullptr ||
              resources->mesh(resources->user, instance.mesh, &mesh) != 0 ||
              mesh.vertex_count == 0 || mesh.vertices == nullptr ||
              resources->material == nullptr ||
              resources->material(resources->user, instance.material, &material) != 0 ||
              material.struct_size < sizeof(material)) {
            ++g_accelerated.failures;
          }
        }
        break;
      }
      default:
        break;
    }
  }
  return g_accelerated.failures == 0 ? 0 : 1;
}

wy_render_backend_adapter MakeSoftwareAdapter() {
  wy_render_backend_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "fake-c-software";
  adapter.capabilities = WY_BACKEND_CAPABILITY_SOFTWARE | WY_RENDER_CAP_2D;
  adapter.create = &SoftwareCreate;
  adapter.destroy = &SoftwareDestroy;
  adapter.render_software = &SoftwareRender;
  return adapter;
}

wy_render_backend_adapter MakeAcceleratedAdapter() {
  wy_render_backend_adapter adapter = {};
  adapter.struct_size = sizeof(adapter);
  adapter.abi_version = WY_VERSION_PACKED;
  adapter.id = "fake-c-accelerated";
  adapter.capabilities = WY_BACKEND_CAPABILITY_ACCELERATED | kFeatureBits | WY_RENDER_CAP_PRESENT;
  adapter.create = &AcceleratedCreate;
  adapter.destroy = &AcceleratedDestroy;
  adapter.attach_surface = &AcceleratedAttach;
  adapter.detach_surface = &AcceleratedDetach;
  adapter.present = &AcceleratedPresent;
  return adapter;
}

void TestRegistrationValidation(bool* ok) {
  wy_render_backend_adapter software = MakeSoftwareAdapter();
  wy_render_backend_adapter accelerated = MakeAcceleratedAdapter();
  *ok = Check(wy_register_render_backend_adapter(&software) == WY_OK, "register software") && *ok;
  *ok = Check(wy_register_render_backend_adapter(&accelerated) == WY_OK, "register accelerated") &&
        *ok;
  *ok = Check(wy_register_render_backend_adapter(&software) == WY_ERR_INVALID_STATE,
              "duplicate id") &&
        *ok;

  wy_render_backend_adapter missing_software = MakeSoftwareAdapter();
  missing_software.id = "missing-software-render";
  missing_software.render_software = nullptr;
  *ok = Check(wy_register_render_backend_adapter(&missing_software) == WY_ERR_INVALID_ARGUMENT,
              "software tier requires render_software") &&
        *ok;

  wy_render_backend_adapter missing_present = MakeAcceleratedAdapter();
  missing_present.id = "missing-present";
  missing_present.present = nullptr;
  *ok = Check(wy_register_render_backend_adapter(&missing_present) == WY_ERR_INVALID_ARGUMENT,
              "accelerated tier requires present") &&
        *ok;

  wy_render_backend_adapter missing_attach = MakeAcceleratedAdapter();
  missing_attach.id = "missing-attach";
  missing_attach.attach_surface = nullptr;
  *ok = Check(wy_register_render_backend_adapter(&missing_attach) == WY_ERR_INVALID_ARGUMENT,
              "accelerated tier requires attach") &&
        *ok;

  wy_render_backend_adapter missing_detach = MakeAcceleratedAdapter();
  missing_detach.id = "missing-detach";
  missing_detach.detach_surface = nullptr;
  *ok = Check(wy_register_render_backend_adapter(&missing_detach) == WY_ERR_INVALID_ARGUMENT,
              "accelerated tier requires detach") &&
        *ok;

  wy_render_backend_adapter no_tier = MakeSoftwareAdapter();
  no_tier.id = "no-tier";
  no_tier.capabilities = WY_RENDER_CAP_2D;
  *ok = Check(wy_register_render_backend_adapter(&no_tier) == WY_ERR_INVALID_ARGUMENT,
              "adapter requires a tier") &&
        *ok;

  wy_render_backend_adapter software_present = MakeSoftwareAdapter();
  software_present.id = "software-present";
  software_present.capabilities |= WY_RENDER_CAP_PRESENT;
  *ok = Check(wy_register_render_backend_adapter(&software_present) == WY_ERR_INVALID_ARGUMENT,
              "software tier cannot advertise present") &&
        *ok;

  wy_render_backend_adapter bad_abi = MakeSoftwareAdapter();
  bad_abi.id = "bad-abi";
  bad_abi.abi_version = 1;
  *ok = Check(wy_register_render_backend_adapter(&bad_abi) == WY_ERR_UNSUPPORTED,
              "abi version mismatch") &&
        *ok;

  wy_render_backend_adapter truncated = MakeSoftwareAdapter();
  truncated.id = "truncated";
  truncated.struct_size = 8;
  *ok = Check(wy_register_render_backend_adapter(&truncated) == WY_ERR_INVALID_ARGUMENT,
              "truncated adapter") &&
        *ok;

  wy_render_backend_adapter missing_id = MakeSoftwareAdapter();
  missing_id.id = nullptr;
  *ok = Check(wy_register_render_backend_adapter(&missing_id) == WY_ERR_INVALID_ARGUMENT,
              "missing id") &&
        *ok;
}

void BuildScene(wy_context* ctx) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 12, 16, 255};
  root_style.overflow_x = WY_OVERFLOW_HIDDEN;
  root_style.overflow_y = WY_OVERFLOW_HIDDEN;
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.width.value = 64.0f;
  box_style.height.value = 32.0f;
  box_style.background = wy_color{40, 90, 180, 255};
  box_style.opacity = 0.5f;
  wy_box_create(ctx, wy_context_root(ctx), &box_style);

  wy_canvas_desc canvas_desc = {};
  wy_canvas_desc_init(&canvas_desc, sizeof(canvas_desc));
  canvas_desc.style.position = WY_POSITION_ABSOLUTE;
  canvas_desc.style.left.kind = WY_LENGTH_PX;
  canvas_desc.style.top.kind = WY_LENGTH_PX;
  canvas_desc.style.width.kind = WY_LENGTH_PX;
  canvas_desc.style.height.kind = WY_LENGTH_PX;
  canvas_desc.style.width.value = 128.0f;
  canvas_desc.style.height.value = 96.0f;
  const wy_node canvas_node = wy_canvas_create(ctx, wy_context_root(ctx), &canvas_desc);
  wy_canvas* canvas = wy_canvas_begin(ctx, canvas_node);
  if (canvas == nullptr) {
    return;
  }

  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, 4.0f, 4.0f);
  wy_canvas_line_to(canvas, 40.0f, 4.0f);
  wy_canvas_line_to(canvas, 20.0f, 36.0f);
  wy_canvas_close(canvas);
  wy_canvas_fill(canvas, wy_color{240, 160, 40, 255}, WY_FILL_NONZERO);

  wy_gradient_stop stops[2] = {{0.0f, wy_color{255, 80, 40, 255}},
                               {1.0f, wy_color{40, 80, 255, 255}}};
  wy_gradient gradient = {};
  gradient.struct_size = sizeof(gradient);
  gradient.type = WY_GRADIENT_LINEAR;
  gradient.spread = WY_GRADIENT_PAD;
  gradient.start = wy_point{0.0f, 0.0f};
  gradient.end = wy_point{48.0f, 40.0f};
  gradient.stops = stops;
  gradient.stop_count = 2;
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{48.0f, 4.0f, 48.0f, 40.0f}, 4.0f, 4.0f);
  wy_canvas_fill_gradient(canvas, &gradient, WY_FILL_NONZERO);

  const float dash[2] = {3.0f, 2.0f};
  wy_stroke stroke = {};
  stroke.struct_size = sizeof(stroke);
  stroke.width = 3.0f;
  stroke.color = wy_color{220, 240, 255, 255};
  stroke.cap = WY_CAP_ROUND;
  stroke.join = WY_JOIN_ROUND;
  stroke.dash = dash;
  stroke.dash_count = 2;
  wy_canvas_begin_path(canvas);
  wy_canvas_move_to(canvas, 6.0f, 56.0f);
  wy_canvas_line_to(canvas, 64.0f, 56.0f);
  wy_canvas_stroke(canvas, &stroke);

  wy_canvas_save(canvas);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{8.0f, 64.0f, 48.0f, 24.0f}, 0.0f, 0.0f);
  wy_canvas_clip(canvas, WY_FILL_NONZERO);
  wy_canvas_begin_path(canvas);
  wy_canvas_rect(canvas, wy_rect{0.0f, 60.0f, 96.0f, 32.0f}, 0.0f, 0.0f);
  wy_canvas_fill(canvas, wy_color{80, 220, 180, 255}, WY_FILL_NONZERO);
  wy_canvas_restore(canvas);

  const uint8_t checker[16] = {255, 255, 255, 255, 20,  20,  20,  255,
                               20,  20,  20,  255, 255, 255, 255, 255};
  wy_texture_desc texture_desc = {};
  wy_texture_desc_init(&texture_desc);
  texture_desc.pixels = checker;
  texture_desc.width = 2;
  texture_desc.height = 2;
  const wy_texture texture = wy_texture_create(ctx, &texture_desc);
  wy_canvas_draw_image(canvas, texture, wy_rect{64.0f, 64.0f, 40.0f, 24.0f}, wy_rect{},
                       wy_color{255, 255, 255, 255}, WY_IMAGE_NEAREST);

  wy_text_style text_style = {};
  wy_text_style_init(&text_style);
  text_style.size = 14.0f;
  text_style.color = wy_color{245, 245, 250, 255};
  wy_canvas_draw_text(canvas, "backend", 7, wy_point{4.0f, 92.0f}, &text_style);
  wy_canvas_end(canvas);

  wy_text_style node_text_style = {};
  wy_text_style_init(&node_text_style);
  node_text_style.size = 12.0f;
  wy_text_create(ctx, wy_context_root(ctx), "text", 4, &node_text_style);
}

void TestSoftwareTier(bool* ok) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 48;
  config.height = 32;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  config.backend_id = "fake-c-software";
  config.allow_software_fallback = 0;
  wy_context* ctx = nullptr;
  *ok = Check(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr,
              "create software context") &&
        *ok;
  if (ctx == nullptr) {
    return;
  }

  wy_info info = {};
  info.struct_size = sizeof(info);
  *ok = Check(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK, "software info") && *ok;
  *ok = Check(info.renderer == WY_RENDERER_SOFTWARE, "software renderer") && *ok;
  *ok = Check(std::strcmp(info.backend_id, "fake-c-software") == 0, "software backend id") && *ok;
  *ok = Check((info.capabilities & WY_RENDER_CAP_2D) != 0, "software 2d capability") && *ok;

  *ok = Check(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, "software commit") && *ok;
  wy_image* image = nullptr;
  *ok = Check(wy_context_capture(ctx, &image) == WY_OK && image != nullptr, "software capture") &&
        *ok;
  *ok = Check(g_software.software_calls == 1, "render_software called") && *ok;
  if (image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    *ok = Check(pixels != nullptr && width == 48 && height == 32, "software image size") && *ok;
    *ok = Check(pixels == nullptr || (pixels[0] == 17 && pixels[1] == 34 && pixels[2] == 51),
                "software pixel write") &&
          *ok;
    wy_image_release(image);
  }

  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1234));
  desc.width = 48;
  desc.height = 32;
  wy_surface* surface = nullptr;
  *ok =
      Check(wy_surface_create_ex(ctx, &desc, &surface) == WY_ERR_UNSUPPORTED && surface == nullptr,
            "software surface rejected") &&
      *ok;
  *ok = Check(g_software.attach_calls == 0 && g_software.present_calls == 0,
              "software tier did not get a surface path") &&
        *ok;

  wy_context_destroy(ctx);
  *ok = Check(g_software.destroy_calls == 1, "software backend destroyed") && *ok;
  *ok = Check(g_software.failures == 0, "software callback contract") && *ok;
}

void TestAcceleratedTier(bool* ok) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 128;
  config.height = 96;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.backend_id = "fake-c-accelerated";
  config.allow_software_fallback = 0;
  wy_context* ctx = nullptr;
  *ok = Check(wy_context_create_ex(&config, &ctx) == WY_OK && ctx != nullptr,
              "create accelerated context") &&
        *ok;
  if (ctx == nullptr) {
    return;
  }

  wy_info info = {};
  info.struct_size = sizeof(info);
  *ok = Check(wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK, "accelerated info") && *ok;
  *ok = Check(info.renderer == WY_RENDERER_GPU, "accelerated renderer") && *ok;
  *ok = Check(std::strcmp(info.backend_id, "fake-c-accelerated") == 0, "accelerated backend id") &&
        *ok;
  *ok = Check((info.capabilities & WY_RENDER_CAP_2D) != 0, "accelerated 2d capability") && *ok;
  *ok = Check((info.capabilities & WY_RENDER_CAP_PRESENT) != 0, "accelerated present capability") &&
        *ok;

  BuildScene(ctx);
  *ok = Check(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, "accelerated commit") && *ok;

  wy_image* image = nullptr;
  const wy_status capture_status = wy_context_capture(ctx, &image);
  *ok = Check(capture_status == WY_ERR_UNSUPPORTED && image == nullptr,
              "accelerated capture does not submit a software frame") &&
        *ok;
  *ok = Check(g_accelerated.software_calls == 0, "accelerated never used software callback") && *ok;

  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = reinterpret_cast<void*>(static_cast<uintptr_t>(0x5678));
  desc.width = 128;
  desc.height = 96;
  desc.present_mode = WY_PRESENT_MODE_VSYNC;
  wy_surface* surface = nullptr;
  *ok = Check(wy_surface_create_ex(ctx, &desc, &surface) == WY_OK && surface != nullptr,
              "accelerated surface create") &&
        *ok;
  *ok = Check(g_accelerated.attach_calls == 1, "accelerated attach called") && *ok;

  *ok = Check(wy_present(ctx, surface) == WY_OK, "accelerated present") && *ok;
  *ok = Check(g_accelerated.present_calls == 1, "present callback") && *ok;
  *ok = Check(g_accelerated.software_calls == 0, "present used display list") && *ok;
  *ok = Check((g_accelerated.observed_kinds & kAllCommandKinds) == kAllCommandKinds,
              "display list covers all 2d command kinds") &&
        *ok;
  *ok = Check(g_accelerated.texture_queries > 0, "image resource callback") && *ok;
  *ok = Check(g_accelerated.font_queries >= 2, "text resource callback") && *ok;

  wy_surface_destroy(surface);
  *ok = Check(g_accelerated.detach_calls == 1, "accelerated detach called") && *ok;
  wy_context_destroy(ctx);
  *ok = Check(g_accelerated.destroy_calls == 1, "accelerated backend destroyed") && *ok;
  *ok = Check(g_accelerated.failures == 0, "accelerated callback contract") && *ok;
}

}  // namespace

int main() {
  bool ok = true;
  ok = Check(WY_VERSION_PACKED == (1u << 8u), "unified ABI 0.1.0") && ok;
  TestRegistrationValidation(&ok);
  TestSoftwareTier(&ok);
  TestAcceleratedTier(&ok);
  if (ok) {
    std::printf("c render backend v2: software, accelerated, capabilities and lifecycle ok\n");
    return 0;
  }
  return 1;
}
