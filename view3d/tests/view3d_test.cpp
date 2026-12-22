// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Deterministic View3D type 26 and wy3d_ resource tier tests through the
// public C ABI only.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_3d.h"
#include "wenyi/wenyi_components.h"
#include "wenyi/wenyi_diagnostics.h"

namespace {

#if defined(__GNUC__) || defined(__clang__)
#define WY_TEST_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define WY_TEST_NOINLINE __declspec(noinline)
#else
#define WY_TEST_NOINLINE
#endif

WY_TEST_NOINLINE void InitView3dThroughPointer(wy_view3d_desc* desc, uint32_t bytes) {
  wy3d_view3d_desc_init(desc, bytes);
}

wy_context* MakeContext(int width = 320, int height = 240) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = width;
  config.height = height;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

wy_component CreateView3D(wy_context* ctx, wy_component parent, const wy_style* style = nullptr) {
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_VIEW3D;
  desc.parent = parent;
  desc.style = style;
  wy_component component = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
  return component;
}

wy_style PixelStyle(float x, float y, float width, float height) {
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = width;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = height;
  return style;
}

wy_value GetValue(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  WY_TEST_CHECK_EQ(wy_component_get(ctx, component, prop, &value), WY_OK);
  return value;
}

int64_t GetI64(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_I64));
  return value.i64;
}

bool GetBool(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_BOOL));
  return value.u64 != 0;
}

double GetF64(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_F64));
  return value.f64;
}

wy_color GetColor(wy_context* ctx, wy_component component, uint32_t prop) {
  const wy_value value = GetValue(ctx, component, prop);
  WY_TEST_CHECK_EQ(value.kind, static_cast<uint32_t>(WY_VALUE_COLOR));
  return value.color;
}

wy_rect QueryRect(wy_context* ctx, wy_component component, uint32_t query) {
  wy_rect rect = {};
  const wy_status status = wy_component_query(
      ctx, component, query, nullptr, 0,
      [](void* user, const wy_query_item* item) -> wy_status {
        if (user != nullptr && item != nullptr && item->value.kind == WY_VALUE_RECT) {
          *static_cast<wy_rect*>(user) = item->value.rect;
        }
        return WY_QUERY_STOP;
      },
      &rect);
  WY_TEST_CHECK_EQ(status, WY_OK);
  return rect;
}

void MakeCubeMesh(wy_mesh_desc* desc, std::vector<wy_vertex>* vertices,
                  std::vector<uint32_t>* indices) {
  vertices->clear();
  indices->clear();
  struct Face {
    float normal[3];
    float points[4][3];
  };
  const Face faces[6] = {
      {{0, 0, 1}, {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}}},
      {{0, 0, -1}, {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}}},
      {{1, 0, 0}, {{1, -1, 1}, {1, -1, -1}, {1, 1, -1}, {1, 1, 1}}},
      {{-1, 0, 0}, {{-1, -1, -1}, {-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}}},
      {{0, 1, 0}, {{-1, 1, 1}, {1, 1, 1}, {1, 1, -1}, {-1, 1, -1}}},
      {{0, -1, 0}, {{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}}},
  };
  const float uvs[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
  for (const Face& face : faces) {
    const uint32_t base = static_cast<uint32_t>(vertices->size());
    for (int corner = 0; corner < 4; ++corner) {
      wy_vertex vertex = {};
      vertex.position[0] = face.points[corner][0] * 0.6f;
      vertex.position[1] = face.points[corner][1] * 0.6f;
      vertex.position[2] = face.points[corner][2] * 0.6f;
      vertex.normal[0] = face.normal[0];
      vertex.normal[1] = face.normal[1];
      vertex.normal[2] = face.normal[2];
      vertex.uv[0] = uvs[corner][0];
      vertex.uv[1] = uvs[corner][1];
      vertices->push_back(vertex);
    }
    const uint32_t quad[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
    indices->insert(indices->end(), quad, quad + 6);
  }
  wy3d_mesh_desc_init(desc);
  desc->vertices = vertices->data();
  desc->vertex_count = static_cast<uint32_t>(vertices->size());
  desc->indices = indices->data();
  desc->index_count = static_cast<uint32_t>(indices->size());
}

struct Scene {
  wy_context* ctx = nullptr;
  wy_component view = 0;
  wy_mesh mesh = 0;
  wy_material material = 0;
  wy_instance instance = 0;
  wy_component_view3d_pick* dummy = nullptr;
};

float MatrixElement(float rotation_y_degrees, float rotation_x_degrees, int column, int row) {
  constexpr float kPi = 3.14159265358979323846f;
  const float cy = std::cos(rotation_y_degrees * kPi / 180.0f);
  const float sy = std::sin(rotation_y_degrees * kPi / 180.0f);
  const float cx = std::cos(rotation_x_degrees * kPi / 180.0f);
  const float sx = std::sin(rotation_x_degrees * kPi / 180.0f);
  const float ry[16] = {cy, 0, -sy, 0, 0, 1, 0, 0, sy, 0, cy, 0, 0, 0, 0, 1};
  const float rx[16] = {1, 0, 0, 0, 0, cx, sx, 0, 0, -sx, cx, 0, 0, 0, 0, 1};
  float result = 0.0f;
  for (int k = 0; k < 4; ++k) {
    result += ry[k * 4 + row] * rx[column * 4 + k];
  }
  return result;
}

void BuildScene(Scene* scene, wy_style* view_style, bool lambert) {
  scene->ctx = MakeContext();
  WY_TEST_CHECK(scene->ctx != nullptr);
  if (scene->ctx == nullptr) {
    return;
  }
  scene->view = CreateView3D(scene->ctx, wy_context_root(scene->ctx), view_style);
  WY_TEST_CHECK(scene->view != 0);

  std::vector<wy_vertex> vertices;
  std::vector<uint32_t> indices;
  wy_mesh_desc mesh_desc = {};
  MakeCubeMesh(&mesh_desc, &vertices, &indices);
  WY_TEST_CHECK_EQ(wy3d_mesh_create(scene->ctx, &mesh_desc, &scene->mesh), WY_OK);
  WY_TEST_CHECK(scene->mesh != 0);

  wy_material_desc material_desc = {};
  wy3d_material_desc_init(&material_desc);
  material_desc.model = lambert ? WY_MATERIAL_LAMBERT : WY_MATERIAL_UNLIT;
  material_desc.base_color = lambert ? wy_color{230, 120, 40, 255} : wy_color{40, 190, 120, 255};
  material_desc.cull_backfaces = 0;
  WY_TEST_CHECK_EQ(wy3d_material_create(scene->ctx, &material_desc, &scene->material), WY_OK);
  WY_TEST_CHECK(scene->material != 0);

  wy_instance_desc instance_desc = {};
  wy3d_instance_desc_init(&instance_desc);
  instance_desc.mesh = scene->mesh;
  instance_desc.material = scene->material;
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      instance_desc.transform[column * 4 + row] = MatrixElement(28.0f, -18.0f, column, row);
    }
  }
  WY_TEST_CHECK_EQ(wy3d_instance_create(scene->ctx, &instance_desc, &scene->instance), WY_OK);
  WY_TEST_CHECK(scene->instance != 0);
  WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(scene->ctx, scene->view, scene->instance),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_color(scene->ctx, scene->view, WY_PROP_VIEW3D_CLEAR_COLOR,
                                          wy_color{10, 30, 60, 255}) == WY_OK,
                   true);
}

void DestroyScene(Scene* scene) {
  if (scene->ctx != nullptr) {
    WY_TEST_CHECK_EQ(wy3d_instance_destroy(scene->ctx, scene->instance), WY_OK);
    WY_TEST_CHECK_EQ(wy3d_material_destroy(scene->ctx, scene->material), WY_OK);
    WY_TEST_CHECK_EQ(wy3d_mesh_destroy(scene->ctx, scene->mesh), WY_OK);
    wy_context_destroy(scene->ctx);
  }
  *scene = Scene{};
}

void TestResourceLifecycle() {
  WY_TEST_CHECK_EQ(wy3d_version(), static_cast<uint32_t>(WY3D_VERSION_PACKED));
  const uint64_t caps = wy3d_capabilities();
  WY_TEST_CHECK((caps & WY3D_CAPABILITY_MESH) != 0);
  WY_TEST_CHECK((caps & WY3D_CAPABILITY_MATERIAL) != 0);
  WY_TEST_CHECK((caps & WY3D_CAPABILITY_TEXTURE) != 0);
  WY_TEST_CHECK((caps & WY3D_CAPABILITY_INSTANCE) != 0);
  WY_TEST_CHECK((caps & WY3D_CAPABILITY_VIEW3D_COMPONENT) != 0);
  WY_TEST_CHECK((caps & WY3D_CAPABILITY_CAMERA) != 0);
  WY_TEST_CHECK((caps & WY3D_CAPABILITY_RAY_PICK) != 0);

  wy_camera camera = {};
  wy3d_camera_init(&camera);
  WY_TEST_CHECK_EQ(camera.struct_size, sizeof(camera));
  WY_TEST_CHECK_EQ(camera.projection, WY_PROJECTION_PERSPECTIVE);
  WY_TEST_CHECK(camera.position[2] > 0.0f);
  WY_TEST_CHECK(std::fabs(camera.fov_y_degrees - 45.0f) < 1e-6f);
  wy_view3d_desc view_desc = {};
  wy3d_view3d_desc_init(&view_desc, sizeof(view_desc));
  WY_TEST_CHECK_EQ(view_desc.struct_size, sizeof(view_desc));
  WY_TEST_CHECK_EQ(view_desc.msaa, 4);
  WY_TEST_CHECK_EQ(view_desc.depth, 1);
  WY_TEST_CHECK(std::fabs(view_desc.render_scale - 1.0f) < 1e-6f);

  /* Current-size objects ignore pre-existing struct_size/bytes (#102). */
  for (uint32_t polluted : {0u, 344u, 360u, 376u, 0xABABABABu}) {
    wy_view3d_desc current = {};
    std::memset(&current, 0x5A, sizeof(current));
    current.struct_size = polluted;
    reinterpret_cast<unsigned char*>(&current)[390] = 0x5A;
    wy3d_view3d_desc_init(&current, sizeof(current));
    WY_TEST_CHECK_EQ(current.struct_size, sizeof(wy_view3d_desc));
    WY_TEST_CHECK_EQ(current.style.struct_size, sizeof(wy_style));
    WY_TEST_CHECK_EQ(current.style.display, WY_DISPLAY_BLOCK);
    WY_TEST_CHECK_EQ(current.camera.struct_size, sizeof(wy_camera));
    WY_TEST_CHECK(std::fabs(current.camera.fov_y_degrees - 45.0f) < 1e-6f);
    WY_TEST_CHECK_EQ(current.msaa, 4);
    WY_TEST_CHECK_EQ(current.depth, 1);
    WY_TEST_CHECK_EQ(current.continuous, 0);
    WY_TEST_CHECK(std::fabs(current.render_scale - 1.0f) < 1e-6f);
  }
  {
    alignas(wy_view3d_desc) unsigned char storage[sizeof(wy_view3d_desc) + 32];
    std::memset(storage, 0xAB, sizeof(storage));
    const uint32_t polluted = 344u;
    std::memcpy(storage, &polluted, sizeof(polluted));
    storage[390] = 0x5A;
    wy3d_view3d_desc_init(reinterpret_cast<wy_view3d_desc*>(storage), sizeof(wy_view3d_desc));
    uint32_t written_size = 0;
    std::memcpy(&written_size, storage, sizeof(written_size));
    WY_TEST_CHECK_EQ(written_size, sizeof(wy_view3d_desc));
    WY_TEST_CHECK_EQ(reinterpret_cast<const wy_style*>(storage + 4)->struct_size, 320u);
    WY_TEST_CHECK_EQ(storage[388], static_cast<unsigned char>(4));
    WY_TEST_CHECK_EQ(storage[389], static_cast<unsigned char>(1));
    WY_TEST_CHECK_EQ(storage[390], static_cast<unsigned char>(0));
    for (size_t index = sizeof(wy_view3d_desc); index < sizeof(storage); ++index) {
      WY_TEST_CHECK_EQ(storage[index], static_cast<unsigned char>(0xAB));
    }
  }

  /* Heap/pointer-helper current 396-byte layout with unknown object size (#101). */
  for (int fill = 0; fill < 2; ++fill) {
    auto* heap = static_cast<wy_view3d_desc*>(std::malloc(sizeof(wy_view3d_desc) + 32));
    WY_TEST_CHECK(heap != nullptr);
    if (heap == nullptr) {
      return;
    }
    auto* raw = reinterpret_cast<unsigned char*>(heap);
    std::memset(raw, fill == 0 ? 0 : 0xAB, sizeof(wy_view3d_desc) + 32);
    if (fill == 0) {
      std::memset(raw, 0, sizeof(wy_view3d_desc));
    }
    std::memset(raw + sizeof(wy_view3d_desc), 0xAB, 32);
    InitView3dThroughPointer(heap, sizeof(wy_view3d_desc));
    WY_TEST_CHECK_EQ(heap->struct_size, sizeof(wy_view3d_desc));
    WY_TEST_CHECK_EQ(heap->style.struct_size, sizeof(wy_style));
    WY_TEST_CHECK_EQ(heap->camera.struct_size, sizeof(wy_camera));
    WY_TEST_CHECK_EQ(heap->msaa, 4);
    WY_TEST_CHECK_EQ(heap->depth, 1);
    WY_TEST_CHECK_EQ(heap->continuous, 0);
    WY_TEST_CHECK(std::fabs(heap->render_scale - 1.0f) < 1e-6f);
    for (size_t index = sizeof(wy_view3d_desc); index < sizeof(wy_view3d_desc) + 32u; ++index) {
      WY_TEST_CHECK_EQ(raw[index], static_cast<unsigned char>(0xAB));
    }
    std::free(heap);
  }

  /* Legacy 344/360/376-byte descriptors stay bounded and initialize at their
   * historical offsets without touching trailing canaries (#91/#102). */
  for (uint32_t declared : {344u, 360u, 376u, static_cast<uint32_t>(sizeof(wy_view3d_desc))}) {
    alignas(wy_view3d_desc) unsigned char storage[sizeof(wy_view3d_desc) + 32];
    std::memset(storage, 0xAB, sizeof(storage));
    std::memcpy(storage, &declared, sizeof(declared));
    auto* legacy = reinterpret_cast<wy_view3d_desc*>(storage);
    wy3d_view3d_desc_init_for_size(legacy, declared);
    uint32_t written_size = 0;
    std::memcpy(&written_size, storage, sizeof(written_size));
    WY_TEST_CHECK_EQ(written_size, declared);
    for (size_t index = declared; index < sizeof(storage); ++index) {
      WY_TEST_CHECK_EQ(storage[index], static_cast<unsigned char>(0xAB));
    }
    const uint32_t style_size = declared - 76u;
    const auto* style = reinterpret_cast<const wy_style*>(storage + 4);
    WY_TEST_CHECK_EQ(style->struct_size, style_size);
    WY_TEST_CHECK_EQ(style->display, WY_DISPLAY_BLOCK);
    WY_TEST_CHECK(style->opacity == 1.0f);
    WY_TEST_CHECK(std::signbit(style->gap));
    const auto* camera = reinterpret_cast<const wy_camera*>(storage + 4 + style_size);
    WY_TEST_CHECK_EQ(camera->struct_size, sizeof(wy_camera));
    WY_TEST_CHECK_EQ(camera->projection, WY_PROJECTION_PERSPECTIVE);
    WY_TEST_CHECK(std::fabs(camera->position[2] - 3.0f) < 1e-6f);
    WY_TEST_CHECK(std::fabs(camera->fov_y_degrees - 45.0f) < 1e-6f);
    WY_TEST_CHECK_EQ(storage[declared - 8], static_cast<unsigned char>(4));
    WY_TEST_CHECK_EQ(storage[declared - 7], static_cast<unsigned char>(1));
    WY_TEST_CHECK_EQ(storage[declared - 6], static_cast<unsigned char>(0));
    float render_scale = 0.0f;
    std::memcpy(&render_scale, storage + declared - 4, sizeof(render_scale));
    WY_TEST_CHECK(std::fabs(render_scale - 1.0f) < 1e-6f);
  }

  /* Legacy direct macro and pointer-helper calls stay bounded at historical
   * sizes on all toolchains (#105). */
  for (uint32_t declared : {344u, 360u, 376u}) {
    alignas(wy_view3d_desc) unsigned char storage[sizeof(wy_view3d_desc) + 32];
    std::memset(storage, 0xAB, sizeof(storage));
    wy3d_view3d_desc_init(reinterpret_cast<wy_view3d_desc*>(storage), declared);
    uint32_t written_size = 0;
    std::memcpy(&written_size, storage, sizeof(written_size));
    WY_TEST_CHECK_EQ(written_size, declared);
    for (size_t index = declared; index < sizeof(storage); ++index) {
      WY_TEST_CHECK_EQ(storage[index], static_cast<unsigned char>(0xAB));
    }
    alignas(wy_view3d_desc) unsigned char helper_storage[sizeof(wy_view3d_desc) + 32];
    std::memset(helper_storage, 0xAB, sizeof(helper_storage));
    InitView3dThroughPointer(reinterpret_cast<wy_view3d_desc*>(helper_storage), declared);
    std::memcpy(&written_size, helper_storage, sizeof(written_size));
    WY_TEST_CHECK_EQ(written_size, declared);
    for (size_t index = declared; index < sizeof(helper_storage); ++index) {
      WY_TEST_CHECK_EQ(helper_storage[index], static_cast<unsigned char>(0xAB));
    }
  }

  /* Unseeded legacy 376-byte buffers must not rely on struct_size or write
   * past byte 376 (#96). */
  void (*desc_init_symbol)(wy_view3d_desc*) = &wy3d_view3d_desc_init;
  for (int fill = 0; fill < 2; ++fill) {
    alignas(wy_view3d_desc) unsigned char storage[376 + 32];
    std::memset(storage, fill == 0 ? 0 : 0xAB, sizeof(storage));
    if (fill == 0) {
      std::memset(storage, 0, 376);
    }
    desc_init_symbol(reinterpret_cast<wy_view3d_desc*>(storage));
    uint32_t written_size = 0;
    std::memcpy(&written_size, storage, sizeof(written_size));
    WY_TEST_CHECK_EQ(written_size, 376u);
    for (size_t index = 376; index < sizeof(storage); ++index) {
      WY_TEST_CHECK_EQ(storage[index], static_cast<unsigned char>(fill == 0 ? 0 : 0xAB));
    }
    const auto* style = reinterpret_cast<const wy_style*>(storage + 4);
    WY_TEST_CHECK_EQ(style->struct_size, 300u);
    const auto* camera = reinterpret_cast<const wy_camera*>(storage + 304);
    WY_TEST_CHECK_EQ(camera->struct_size, sizeof(wy_camera));
    WY_TEST_CHECK(std::fabs(camera->fov_y_degrees - 45.0f) < 1e-6f);
    WY_TEST_CHECK_EQ(storage[368], static_cast<unsigned char>(4));
    WY_TEST_CHECK_EQ(storage[369], static_cast<unsigned char>(1));
  }
  {
    alignas(wy_view3d_desc) unsigned char storage[376 + 32];
    std::memset(storage, 0xAB, sizeof(storage));
    wy3d_view3d_desc_init(reinterpret_cast<wy_view3d_desc*>(storage), 376u);
    uint32_t written_size = 0;
    std::memcpy(&written_size, storage, sizeof(written_size));
    WY_TEST_CHECK_EQ(written_size, 376u);
    for (size_t index = 376; index < sizeof(storage); ++index) {
      WY_TEST_CHECK_EQ(storage[index], static_cast<unsigned char>(0xAB));
    }
    WY_TEST_CHECK_EQ(reinterpret_cast<const wy_style*>(storage + 4)->struct_size, 300u);
  }

  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }

  wy_vertex triangle_vertices[3] = {};
  triangle_vertices[0].position[0] = -1.0f;
  triangle_vertices[0].position[1] = -1.0f;
  triangle_vertices[1].position[0] = 1.0f;
  triangle_vertices[1].position[1] = -1.0f;
  triangle_vertices[2].position[1] = 1.0f;
  triangle_vertices[0].normal[2] = 1.0f;
  triangle_vertices[1].normal[2] = 1.0f;
  triangle_vertices[2].normal[2] = 1.0f;
  const uint32_t triangle_indices[3] = {0, 1, 2};

  wy_mesh_desc mesh_desc = {};
  wy3d_mesh_desc_init(&mesh_desc);
  mesh_desc.vertices = triangle_vertices;
  mesh_desc.vertex_count = 3;
  mesh_desc.indices = triangle_indices;
  mesh_desc.index_count = 3;

  wy_mesh bad_mesh = 7;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(nullptr, &mesh_desc, &bad_mesh), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(bad_mesh, 0u);
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, nullptr, &bad_mesh), WY_ERR_INVALID_ARGUMENT);
  wy_mesh_desc invalid_mesh = mesh_desc;
  invalid_mesh.vertices = nullptr;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &invalid_mesh, &bad_mesh), WY_ERR_INVALID_ARGUMENT);
  invalid_mesh = mesh_desc;
  invalid_mesh.index_count = 2;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &invalid_mesh, &bad_mesh), WY_ERR_INVALID_ARGUMENT);
  invalid_mesh = mesh_desc;
  invalid_mesh.indices = nullptr;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &invalid_mesh, &bad_mesh), WY_ERR_INVALID_ARGUMENT);
  const uint32_t out_of_range_indices[3] = {0, 1, 3};
  invalid_mesh = mesh_desc;
  invalid_mesh.indices = out_of_range_indices;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &invalid_mesh, &bad_mesh), WY_ERR_INVALID_ARGUMENT);
  wy_vertex non_finite_vertices[3] = {triangle_vertices[0], triangle_vertices[1],
                                      triangle_vertices[2]};
  non_finite_vertices[1].position[0] = NAN;
  invalid_mesh = mesh_desc;
  invalid_mesh.vertices = non_finite_vertices;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &invalid_mesh, &bad_mesh), WY_ERR_INVALID_ARGUMENT);
  invalid_mesh = mesh_desc;
  invalid_mesh.struct_size = sizeof(wy_mesh_desc) - 1;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &invalid_mesh, &bad_mesh), WY_ERR_INVALID_ARGUMENT);

  wy_mesh mesh = 0;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &mesh_desc, &mesh), WY_OK);
  WY_TEST_CHECK(mesh != 0);
  WY_TEST_CHECK_EQ(wy3d_mesh_validate(ctx, mesh), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_mesh_validate(ctx, 0), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy3d_mesh_validate(nullptr, mesh), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy3d_mesh_destroy(ctx, mesh), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_mesh_validate(ctx, mesh), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy3d_mesh_destroy(ctx, mesh), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy3d_mesh_destroy(ctx, 0), WY_ERR_INVALID_HANDLE);

  wy_material_desc material_desc = {};
  wy3d_material_desc_init(&material_desc);
  material_desc.base_color = wy_color{200, 80, 60, 255};
  wy_material bad_material = 0;
  wy_material_desc invalid_material = material_desc;
  invalid_material.model = 9;
  WY_TEST_CHECK_EQ(wy3d_material_create(ctx, &invalid_material, &bad_material),
                   WY_ERR_INVALID_ARGUMENT);
  invalid_material = material_desc;
  invalid_material.cull_backfaces = 2;
  WY_TEST_CHECK_EQ(wy3d_material_create(ctx, &invalid_material, &bad_material),
                   WY_ERR_INVALID_ARGUMENT);
  invalid_material = material_desc;
  invalid_material.base_texture = 0xDEADBEEFULL;
  WY_TEST_CHECK_EQ(wy3d_material_create(ctx, &invalid_material, &bad_material),
                   WY_ERR_INVALID_HANDLE);
  wy_material material = 0;
  WY_TEST_CHECK_EQ(wy3d_material_create(ctx, &material_desc, &material), WY_OK);
  WY_TEST_CHECK(material != 0);
  WY_TEST_CHECK_EQ(wy3d_material_validate(ctx, material), WY_OK);

  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &mesh_desc, &mesh), WY_OK);
  wy_instance_desc instance_desc = {};
  wy3d_instance_desc_init(&instance_desc);
  instance_desc.mesh = mesh;
  instance_desc.material = material;
  wy_instance bad_instance = 0;
  wy_instance_desc invalid_instance = instance_desc;
  invalid_instance.mesh = 0xDEADBEEFULL;
  WY_TEST_CHECK_EQ(wy3d_instance_create(ctx, &invalid_instance, &bad_instance),
                   WY_ERR_INVALID_HANDLE);
  invalid_instance = instance_desc;
  invalid_instance.material = 0xDEADBEEFULL;
  WY_TEST_CHECK_EQ(wy3d_instance_create(ctx, &invalid_instance, &bad_instance),
                   WY_ERR_INVALID_HANDLE);
  invalid_instance = instance_desc;
  invalid_instance.transform[0] = INFINITY;
  WY_TEST_CHECK_EQ(wy3d_instance_create(ctx, &invalid_instance, &bad_instance),
                   WY_ERR_INVALID_ARGUMENT);
  wy_instance instance = 0;
  WY_TEST_CHECK_EQ(wy3d_instance_create(ctx, &instance_desc, &instance), WY_OK);
  WY_TEST_CHECK(instance != 0);
  WY_TEST_CHECK_EQ(wy3d_instance_validate(ctx, instance), WY_OK);
  float transform[16] = {};
  WY_TEST_CHECK_EQ(wy3d_instance_get_transform(ctx, instance, transform), WY_OK);
  WY_TEST_CHECK(std::fabs(transform[0] - 1.0f) < 1e-6f);
  WY_TEST_CHECK(std::fabs(transform[5] - 1.0f) < 1e-6f);
  WY_TEST_CHECK(std::fabs(transform[10] - 1.0f) < 1e-6f);
  WY_TEST_CHECK(std::fabs(transform[15] - 1.0f) < 1e-6f);
  for (int index = 0; index < 16; ++index) {
    transform[index] =
        index == 0 ? 2.0f
                   : (index == 5 ? 2.0f : (index == 10 ? 2.0f : (index == 15 ? 1.0f : 0.0f)));
  }
  WY_TEST_CHECK_EQ(wy3d_instance_set_transform(ctx, instance, transform), WY_OK);
  float readback[16] = {};
  WY_TEST_CHECK_EQ(wy3d_instance_get_transform(ctx, instance, readback), WY_OK);
  WY_TEST_CHECK(std::fabs(readback[0] - 2.0f) < 1e-6f);
  transform[0] = NAN;
  WY_TEST_CHECK_EQ(wy3d_instance_set_transform(ctx, instance, transform), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy3d_instance_set_transform(ctx, 0x123456789ULL, transform),
                   WY_ERR_INVALID_HANDLE);

  WY_TEST_CHECK_EQ(wy3d_instance_destroy(ctx, instance), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_instance_validate(ctx, instance), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy3d_instance_destroy(ctx, instance), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy3d_instance_create(ctx, &instance_desc, &bad_instance), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_instance_destroy(ctx, bad_instance), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_material_destroy(ctx, material), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_material_validate(ctx, material), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy3d_material_destroy(ctx, material), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy3d_mesh_destroy(ctx, mesh), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_mesh_validate(ctx, mesh), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy3d_mesh_destroy(ctx, mesh), WY_ERR_INVALID_HANDLE);
  wy_context_destroy(ctx);
}

void TestType26ContractAndProperties() {
  wy_context* ctx = MakeContext(320, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  WY_TEST_CHECK_EQ(wy_abi_supports(WY_FEATURE_3D), 1);
  const wy_component root = wy_context_root(ctx);
  const wy_style style = PixelStyle(20.0f, 30.0f, 240.0f, 150.0f);
  const wy_component view = CreateView3D(ctx, root, &style);
  WY_TEST_CHECK(view != 0);

  wy_component_info info = {};
  info.struct_size = WY_COMPONENT_INFO_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_component_get_info(ctx, view, &info), WY_OK);
  WY_TEST_CHECK_EQ(info.type_id, static_cast<uint32_t>(WY_TYPE_VIEW3D));
  WY_TEST_CHECK_EQ(info.type_id, 26u);
  WY_TEST_CHECK_EQ(info.node_kind, static_cast<uint32_t>(WY_NODE_BOX));

  wy_metadata meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, WY_TYPE_VIEW3D, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.id, 26u);
  WY_TEST_CHECK(std::string(meta.name.data, meta.name.len) == "View3D");
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) == 0);
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_PROPERTY, WY_TYPE_VIEW3D, WY_PROP_MSAA, &meta),
                   WY_OK);
  WY_TEST_CHECK_EQ(meta.id, static_cast<uint32_t>(WY_PROP_MSAA));
  WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_I64));
  WY_TEST_CHECK_EQ(meta.min_i64, 1);
  WY_TEST_CHECK_EQ(meta.max_i64, 4);
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(
      wy_registry_get(WY_REGISTRY_EVENT, WY_TYPE_VIEW3D, WY_COMPONENT_EVENT_PICKED, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_3D));
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_RESOURCE_3D, 0, 1, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) == 0);
  meta = {};
  meta.struct_size = WY_METADATA_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_RESOURCE_3D, 0, 6, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) != 0);

  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MSAA), 4);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_DEPTH), true);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_CONTINUOUS), false);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_PICKING), true);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 0);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_RENDER_SCALE) - 1.0) < 1e-6);
  wy_color clear = GetColor(ctx, view, WY_PROP_CLEAR_COLOR);
  WY_TEST_CHECK_EQ(clear.a, 0u);

  wy_camera camera = {};
  wy_component_view3d_get_camera(ctx, view, &camera);
  WY_TEST_CHECK_EQ(camera.projection, WY_PROJECTION_PERSPECTIVE);
  WY_TEST_CHECK(std::fabs(camera.position[2] - 3.0f) < 1e-6f);
  camera.position[2] = 5.0f;
  camera.target[0] = 0.25f;
  WY_TEST_CHECK_EQ(wy_component_view3d_set_camera(ctx, view, &camera), WY_OK);
  wy_camera read_camera = {};
  WY_TEST_CHECK_EQ(wy_component_view3d_get_camera(ctx, view, &read_camera), WY_OK);
  WY_TEST_CHECK(std::fabs(read_camera.position[2] - 5.0f) < 1e-6f);
  WY_TEST_CHECK(std::fabs(read_camera.target[0] - 0.25f) < 1e-6f);
  wy_camera bad_camera = camera;
  bad_camera.fov_y_degrees = 0.0f;
  wy_value bad_camera_value =
      wy_value_opaque(WY_VIEW3D_VALUE_TYPE_CAMERA, &bad_camera, sizeof(bad_camera));
  WY_TEST_CHECK_EQ(wy_component_set(ctx, view, WY_PROP_CAMERA, &bad_camera_value),
                   WY_ERR_INVALID_ARGUMENT);

  WY_TEST_CHECK_EQ(
      wy_component_set_color(ctx, view, WY_PROP_CLEAR_COLOR, wy_color{12, 34, 56, 255}), WY_OK);
  clear = GetColor(ctx, view, WY_PROP_CLEAR_COLOR);
  WY_TEST_CHECK_EQ(clear.r, 12u);
  WY_TEST_CHECK_EQ(clear.g, 34u);
  WY_TEST_CHECK_EQ(clear.b, 56u);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, view, WY_PROP_MSAA, 2), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, view, WY_PROP_MSAA, 1), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MSAA), 1);
  WY_TEST_CHECK_EQ(wy_component_set_i64(ctx, view, WY_PROP_MSAA, 4), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_DEPTH, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_DEPTH), false);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_DEPTH, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_RENDER_SCALE, 0.0),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_RENDER_SCALE, NAN),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_component_set_f64(ctx, view, WY_PROP_RENDER_SCALE, 1.5), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_RENDER_SCALE) - 1.5) < 1e-9);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_PICKING, 0), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_PICKING), false);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_PICKING, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_CAMERA), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_view3d_get_camera(ctx, view, &read_camera), WY_OK);
  WY_TEST_CHECK(std::fabs(read_camera.position[2] - 3.0f) < 1e-6f);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_CLEAR_COLOR), WY_OK);
  WY_TEST_CHECK_EQ(GetColor(ctx, view, WY_PROP_CLEAR_COLOR).a, 0u);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_MSAA), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_MSAA), 4);
  WY_TEST_CHECK_EQ(wy_component_reset(ctx, view, WY_PROP_RENDER_SCALE), WY_OK);
  WY_TEST_CHECK(std::fabs(GetF64(ctx, view, WY_PROP_RENDER_SCALE) - 1.0) < 1e-9);

  wy_a11y_info a11y = {};
  a11y.struct_size = sizeof(a11y);
  WY_TEST_CHECK_EQ(wy_component_get_a11y(ctx, view, &a11y), WY_OK);
  WY_TEST_CHECK_EQ(a11y.role, WY_A11Y_ROLE_GENERIC);
  WY_TEST_CHECK((a11y.flags & WY_A11Y_FOCUSABLE) != 0);
  WY_TEST_CHECK(a11y.name != nullptr && std::string(a11y.name) == "View3D");
  WY_TEST_CHECK(a11y.description != nullptr &&
                std::string(a11y.description).find("3D viewport") != std::string::npos);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_FOCUSED), true);

  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  const wy_rect layout = wy_node_get_layout(ctx, view);
  WY_TEST_CHECK(std::fabs(layout.x - 20.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(layout.y - 30.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(layout.w - 240.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(layout.h - 150.0f) < 0.01f);
  const wy_rect bounds = QueryRect(ctx, view, WY_QUERY_VIEW_BOUNDS);
  WY_TEST_CHECK(std::fabs(bounds.x - layout.x) < 0.01f);
  WY_TEST_CHECK(std::fabs(bounds.w - layout.w) < 0.01f);
  WY_TEST_CHECK(wy_context_hit_test(ctx, layout.x + 10.0f, layout.y + 10.0f) != 0);
  uint64_t caps = 0;
  WY_TEST_CHECK_EQ(wy_component_view3d_get_caps(ctx, view, &caps), WY_OK);
  WY_TEST_CHECK((caps & WY_VIEW3D_CAP_VIEW3D_COMPONENT) != 0);
  WY_TEST_CHECK((caps & WY_VIEW3D_CAP_RAY_PICK) != 0);
  WY_TEST_CHECK((caps & WY_VIEW3D_CAP_TRANSFORM_ANIMATION) == 0);
  WY_TEST_CHECK((caps & WY_VIEW3D_CAP_PBR_MATERIAL) == 0);

  wy_buffer* tree = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_tree(ctx, &tree), WY_OK);
  if (tree != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(tree, &size);
    const std::string dump = data == nullptr ? std::string() : std::string(data, size);
    WY_TEST_CHECK(dump.find("\"kind\":\"view3d\"") != std::string::npos);
    WY_TEST_CHECK(dump.find("\"view3d_instances\":0") != std::string::npos);
    wy_buffer_release(tree);
  }
  wy_buffer* snapshot = nullptr;
  WY_TEST_CHECK_EQ(wy_context_snapshot_json(ctx, WY_DIAG_CORE_SCENE, 0, &snapshot), WY_OK);
  if (snapshot != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(snapshot, &size);
    const std::string json = data == nullptr ? std::string() : std::string(data, size);
    WY_TEST_CHECK(json.find("\"type_id\":26") != std::string::npos ||
                  json.find("\"type_id\": 26") != std::string::npos);
    WY_TEST_CHECK(json.find("View3D") != std::string::npos);
    wy_buffer_release(snapshot);
  }

  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, view), WY_OK);
  wy_context_destroy(ctx);
}

void TestInstancesEventsAndPick() {
  wy_style style = PixelStyle(0.0f, 0.0f, 320.0f, 240.0f);
  Scene scene;
  BuildScene(&scene, &style, false);
  if (scene.ctx == nullptr) {
    return;
  }
  wy_context* ctx = scene.ctx;
  const wy_component view = scene.view;

  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_FOCUS, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 1);
  wy_value instance_value = GetValue(ctx, view, WY_PROP_INSTANCE);
  WY_TEST_CHECK_EQ(instance_value.kind, static_cast<uint32_t>(WY_VALUE_HANDLE));
  WY_TEST_CHECK_EQ(instance_value.handle, scene.instance);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 1);

  struct EventCapture {
    int camera = 0;
    int transform = 0;
    int picked = 0;
    wy_instance last_instance = 0;
    int32_t last_index = -100;
  } capture;
  wy_subscription camera_sub = 0;
  wy_subscription transform_sub = 0;
  wy_subscription picked_sub = 0;
  auto on_event = [](void* user, const wy_component_event* event) -> int32_t {
    auto* state = static_cast<EventCapture*>(user);
    if (event->event_id == WY_COMPONENT_EVENT_CAMERA_CHANGED) {
      ++state->camera;
    } else if (event->event_id == WY_COMPONENT_EVENT_TRANSFORM_CHANGED) {
      ++state->transform;
      state->last_instance = event->payload.handle;
    } else if (event->event_id == WY_COMPONENT_EVENT_PICKED) {
      ++state->picked;
      state->last_instance = event->payload.handle;
      state->last_index = event->index;
    }
    return WY_EVENT_CONTINUE;
  };
  WY_TEST_CHECK_EQ(
      wy_component_view3d_on_camera_changed(ctx, view, on_event, &capture, &camera_sub), WY_OK);
  WY_TEST_CHECK_EQ(
      wy_component_view3d_on_transform_changed(ctx, view, on_event, &capture, &transform_sub),
      WY_OK);
  WY_TEST_CHECK_EQ(wy_component_view3d_on_picked(ctx, view, on_event, &capture, &picked_sub),
                   WY_OK);

  wy_camera camera = {};
  wy3d_camera_init(&camera);
  camera.position[2] = 3.0f;
  WY_TEST_CHECK_EQ(wy_component_view3d_set_camera(ctx, view, &camera), WY_OK);
  WY_TEST_CHECK_EQ(capture.camera, 1);

  float transform[16] = {};
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      transform[column * 4 + row] = MatrixElement(28.0f, -18.0f, column, row);
    }
  }
  WY_TEST_CHECK_EQ(wy_component_view3d_set_transform(ctx, view, scene.instance, transform), WY_OK);
  WY_TEST_CHECK_EQ(capture.transform, 1);
  WY_TEST_CHECK_EQ(capture.last_instance, scene.instance);
  WY_TEST_CHECK_EQ(wy_component_view3d_set_transform(ctx, view, 0xDEADBEEFULL, transform),
                   WY_ERR_INVALID_HANDLE);

  WY_TEST_CHECK_EQ(wy_component_view3d_clear_instances(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 0);
  WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(ctx, view, scene.instance), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 1);
  WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(ctx, view, 0xDEADBEEFULL),
                   WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(wy_component_view3d_remove_instance(ctx, view, scene.instance), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 0);
  WY_TEST_CHECK_EQ(wy_component_view3d_remove_instance(ctx, view, 0xDEADBEEFULL),
                   WY_ERR_INVALID_HANDLE);

  wy_value bad_instance = wy_value_handle(0xDEADBEEFULL);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, view, WY_PROP_INSTANCE, &bad_instance),
                   WY_ERR_INVALID_HANDLE);
  wy_value instance_handle = wy_value_handle(scene.instance);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, view, WY_PROP_INSTANCE, &instance_handle), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 1);
  wy_value zero_handle = wy_value_handle(0);
  WY_TEST_CHECK_EQ(wy_component_set(ctx, view, WY_PROP_INSTANCE, &zero_handle), WY_OK);
  WY_TEST_CHECK_EQ(GetI64(ctx, view, WY_PROP_INSTANCE_COUNT), 0);
  WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(ctx, view, scene.instance), WY_OK);

  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  wy_buffer* tree = nullptr;
  WY_TEST_CHECK_EQ(wy_context_dump_tree(ctx, &tree), WY_OK);
  if (tree != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(tree, &size);
    const std::string dump = data == nullptr ? std::string() : std::string(data, size);
    WY_TEST_CHECK(dump.find("\"view3d_instances\":1") != std::string::npos);
    wy_buffer_release(tree);
  }

  wy_component_view3d_pick pick = {};
  WY_TEST_CHECK_EQ(wy_component_view3d_pick_at(ctx, view, 160.0f, 120.0f, &pick), WY_OK);
  WY_TEST_CHECK((pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) != 0);
  WY_TEST_CHECK_EQ(pick.instance, scene.instance);
  WY_TEST_CHECK_EQ(pick.instance_index, 0u);
  WY_TEST_CHECK_EQ(pick.instance_id, 1u);
  WY_TEST_CHECK(pick.depth >= 0.0f && pick.depth <= 1.0f);
  WY_TEST_CHECK(pick.distance > 1.0f && pick.distance < 10.0f);
  WY_TEST_CHECK(pick.struct_size == WY_COMPONENT_VIEW3D_PICK_MIN_SIZE);
  WY_TEST_CHECK_EQ(capture.picked, 0);

  wy_component_view3d_pick miss = {};
  WY_TEST_CHECK_EQ(wy_component_view3d_pick_at(ctx, view, 2.0f, 2.0f, &miss), WY_OK);
  WY_TEST_CHECK((miss.flags & WY_COMPONENT_VIEW3D_PICK_HIT) == 0);
  WY_TEST_CHECK_EQ(miss.instance, 0u);
  WY_TEST_CHECK_EQ(miss.instance_id, 0u);

  wy_value pick_result = wy_value_none();
  const wy_value pick_args[2] = {wy_value_f64(160.0), wy_value_f64(120.0)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_PICK_AT, pick_args, 2, &pick_result),
                   WY_OK);
  WY_TEST_CHECK_EQ(pick_result.kind, static_cast<uint32_t>(WY_VALUE_HANDLE));
  WY_TEST_CHECK_EQ(pick_result.handle, scene.instance);
  WY_TEST_CHECK_EQ(capture.picked, 1);
  WY_TEST_CHECK_EQ(capture.last_instance, scene.instance);
  WY_TEST_CHECK_EQ(capture.last_index, 0);

  // Pointer input picks and focuses through the normal input path.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 160.0f, 120.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_FOCUSED), true);
  WY_TEST_CHECK_EQ(capture.picked, 2);
  WY_TEST_CHECK_EQ(capture.last_instance, scene.instance);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, 160.0f, 120.0f, 1), WY_OK);
  // Mobile touch (button 0) and pen primary events also pick and focus.
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, view, WY_ACTION_BLUR, nullptr, 0, nullptr), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 160.0f, 120.0f, 0,
                                                WY_POINTER_TYPE_TOUCH, 2, 1.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(GetBool(ctx, view, WY_PROP_FOCUSED), true);
  WY_TEST_CHECK_EQ(capture.picked, 3);
  WY_TEST_CHECK_EQ(capture.last_instance, scene.instance);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, 160.0f, 120.0f, 0,
                                                WY_POINTER_TYPE_TOUCH, 2, 0.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, 160.0f, 120.0f, 0,
                                                WY_POINTER_TYPE_PEN, 3, 0.5f),
                   WY_OK);
  WY_TEST_CHECK_EQ(capture.picked, 4);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, 160.0f, 120.0f, 0,
                                                WY_POINTER_TYPE_PEN, 3, 0.0f),
                   WY_OK);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_PICKING, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, 160.0f, 120.0f, 1), WY_OK);
  WY_TEST_CHECK_EQ(capture.picked, 4);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_PICKING, 1), WY_OK);

  // A11y activate picks the center.
  wy_context_a11y_action(ctx, view, WY_A11Y_ACTION_ACTIVATE, 0.0f);
  WY_TEST_CHECK_EQ(capture.picked, 5);

  // Continuous repaint requests frames until disabled.
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, 0), 0u);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_CONTINUOUS, 1), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, 0) != 0, true);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, 0), 0u);
  WY_TEST_CHECK_EQ(wy_component_set_bool(ctx, view, WY_PROP_CONTINUOUS, 0), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_frame(ctx, 0.016), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, 0), 0u);
  WY_TEST_CHECK_EQ(wy_component_view3d_repaint(ctx, view), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, 0) != 0, true);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, camera_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, transform_sub), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, picked_sub), WY_OK);
  DestroyScene(&scene);
}

void TestResizeDpiAndLayout() {
  wy_context* ctx = MakeContext(320, 240);
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  wy_style style = {};
  wy_style_init(&style, sizeof(style));
  style.width.kind = WY_LENGTH_PERCENT;
  style.width.value = 100.0f;
  style.height.kind = WY_LENGTH_PERCENT;
  style.height.value = 100.0f;
  const wy_component view = CreateView3D(ctx, wy_context_root(ctx), &style);

  std::vector<wy_vertex> vertices;
  std::vector<uint32_t> indices;
  wy_mesh_desc mesh_desc = {};
  MakeCubeMesh(&mesh_desc, &vertices, &indices);
  wy_mesh mesh = 0;
  wy_material material = 0;
  wy_instance instance = 0;
  WY_TEST_CHECK_EQ(wy3d_mesh_create(ctx, &mesh_desc, &mesh), WY_OK);
  wy_material_desc material_desc = {};
  wy3d_material_desc_init(&material_desc);
  material_desc.cull_backfaces = 0;
  WY_TEST_CHECK_EQ(wy3d_material_create(ctx, &material_desc, &material), WY_OK);
  wy_instance_desc instance_desc = {};
  wy3d_instance_desc_init(&instance_desc);
  instance_desc.mesh = mesh;
  instance_desc.material = material;
  WY_TEST_CHECK_EQ(wy3d_instance_create(ctx, &instance_desc, &instance), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_view3d_add_instance(ctx, view, instance), WY_OK);
  wy_camera camera = {};
  wy3d_camera_init(&camera);
  WY_TEST_CHECK_EQ(wy_component_view3d_set_camera(ctx, view, &camera), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  WY_TEST_CHECK_EQ(std::fabs(wy_node_get_layout(ctx, view).w - 320.0f) < 0.01f, true);
  wy_component_view3d_pick pick = {};
  WY_TEST_CHECK_EQ(wy_component_view3d_pick_at(ctx, view, 160.0f, 120.0f, &pick), WY_OK);
  WY_TEST_CHECK((pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) != 0);

  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 480, 360, 960, 720, 2.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  const wy_rect resized = wy_node_get_layout(ctx, view);
  WY_TEST_CHECK(std::fabs(resized.w - 480.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(resized.h - 360.0f) < 0.01f);
  pick = wy_component_view3d_pick{};
  WY_TEST_CHECK_EQ(wy_component_view3d_pick_at(ctx, view, 240.0f, 180.0f, &pick), WY_OK);
  WY_TEST_CHECK((pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) != 0);

  // DPI-only change keeps layout units and pick mapping stable.
  WY_TEST_CHECK_EQ(wy_context_resize(ctx, 480, 360, 1440, 1080, 3.0f), WY_OK);
  WY_TEST_CHECK_EQ(wy_context_commit(ctx, WY_COMMIT_FORCE) != 0, true);
  const wy_rect dpi = wy_node_get_layout(ctx, view);
  WY_TEST_CHECK(std::fabs(dpi.w - 480.0f) < 0.01f);
  WY_TEST_CHECK(std::fabs(dpi.h - 360.0f) < 0.01f);
  pick = wy_component_view3d_pick{};
  WY_TEST_CHECK_EQ(wy_component_view3d_pick_at(ctx, view, 240.0f, 180.0f, &pick), WY_OK);
  WY_TEST_CHECK((pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) != 0);
  WY_TEST_CHECK(wy_context_hit_test(ctx, 240.0f, 180.0f) != 0);

  WY_TEST_CHECK_EQ(wy3d_instance_destroy(ctx, instance), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_material_destroy(ctx, material), WY_OK);
  WY_TEST_CHECK_EQ(wy3d_mesh_destroy(ctx, mesh), WY_OK);
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestResourceLifecycle();
  TestType26ContractAndProperties();
  TestInstancesEventsAndPick();
  TestResizeDpiAndLayout();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "view3d failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf(
      "view3d ok: resources, type 26, instances, events, picking, resize/DPI, diagnostics\n");
  return 0;
}
