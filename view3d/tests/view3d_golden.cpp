// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// Deterministic headless software golden for View3D type 26 and the wy3d_
// resource tier: a real mesh/material/instance scene rendered through the
// existing PaintView3D software path with pixel assertions.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_3d.h"
#include "wenyi/wenyi_components.h"

namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 240;

struct Raster {
  std::vector<uint8_t> pixels;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
};

struct RenderResult {
  Raster raster;
  std::string tree;
  wy_color clear = {};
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

void MakeCube(std::vector<wy_vertex>* vertices, std::vector<uint32_t>* indices) {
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
      vertex.position[0] = face.points[corner][0] * 0.65f;
      vertex.position[1] = face.points[corner][1] * 0.65f;
      vertex.position[2] = face.points[corner][2] * 0.65f;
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
}

void MakeTriangle(std::vector<wy_vertex>* vertices, std::vector<uint32_t>* indices) {
  const wy_vertex verts[3] = {
      {{0.0f, 0.35f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 0.0f}},
      {{-0.35f, -0.3f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
      {{0.35f, -0.3f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
  };
  vertices->assign(verts, verts + 3);
  indices->assign({0, 1, 2});
}

RenderResult RenderView3DGolden() {
  RenderResult result;
  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    return result;
  }
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{6, 8, 12, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_style view_style = {};
  wy_style_init(&view_style, sizeof(view_style));
  view_style.position = WY_POSITION_ABSOLUTE;
  view_style.left.kind = WY_LENGTH_PX;
  view_style.left.value = 0.0f;
  view_style.top.kind = WY_LENGTH_PX;
  view_style.top.value = 0.0f;
  view_style.width.kind = WY_LENGTH_PX;
  view_style.width.value = static_cast<float>(kWidth);
  view_style.height.kind = WY_LENGTH_PX;
  view_style.height.value = static_cast<float>(kHeight);
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_VIEW3D;
  desc.parent = wy_context_root(ctx);
  desc.style = &view_style;
  wy_component view = 0;
  if (wy_component_create(ctx, &desc, &view) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  result.clear = wy_color{10, 34, 68, 255};
  (void)wy_component_set_color(ctx, view, WY_PROP_CLEAR_COLOR, result.clear);
  (void)wy_component_set_i64(ctx, view, WY_PROP_MSAA, 4);
  wy_camera camera = {};
  wy3d_camera_init(&camera);
  camera.position[0] = 0.0f;
  camera.position[1] = 0.25f;
  camera.position[2] = 3.2f;
  camera.target[0] = 0.0f;
  camera.target[1] = 0.0f;
  camera.target[2] = 0.0f;
  camera.fov_y_degrees = 42.0f;
  (void)wy_component_view3d_set_camera(ctx, view, &camera);

  std::vector<wy_vertex> cube_vertices;
  std::vector<uint32_t> cube_indices;
  MakeCube(&cube_vertices, &cube_indices);
  wy_mesh_desc cube_desc = {};
  wy3d_mesh_desc_init(&cube_desc);
  cube_desc.vertices = cube_vertices.data();
  cube_desc.vertex_count = static_cast<uint32_t>(cube_vertices.size());
  cube_desc.indices = cube_indices.data();
  cube_desc.index_count = static_cast<uint32_t>(cube_indices.size());
  wy_mesh cube_mesh = 0;
  if (wy3d_mesh_create(ctx, &cube_desc, &cube_mesh) != WY_OK) {
    wy_context_destroy(ctx);
    return result;
  }
  wy_material_desc cube_material_desc = {};
  wy3d_material_desc_init(&cube_material_desc);
  cube_material_desc.model = WY_MATERIAL_LAMBERT;
  cube_material_desc.base_color = wy_color{235, 128, 48, 255};
  cube_material_desc.cull_backfaces = 0;
  wy_material cube_material = 0;
  if (wy3d_material_create(ctx, &cube_material_desc, &cube_material) != WY_OK) {
    wy3d_mesh_destroy(ctx, cube_mesh);
    wy_context_destroy(ctx);
    return result;
  }
  wy_instance_desc cube_instance_desc = {};
  wy3d_instance_desc_init(&cube_instance_desc);
  cube_instance_desc.mesh = cube_mesh;
  cube_instance_desc.material = cube_material;
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      cube_instance_desc.transform[column * 4 + row] =
          MatrixElement(32.0f, -20.0f, column, row) * 1.25f;
    }
  }
  cube_instance_desc.transform[12] = -0.45f;
  cube_instance_desc.transform[13] = -0.05f;
  cube_instance_desc.transform[15] = 1.0f;
  wy_instance cube_instance = 0;
  if (wy3d_instance_create(ctx, &cube_instance_desc, &cube_instance) != WY_OK) {
    wy3d_material_destroy(ctx, cube_material);
    wy3d_mesh_destroy(ctx, cube_mesh);
    wy_context_destroy(ctx);
    return result;
  }
  (void)wy_component_view3d_add_instance(ctx, view, cube_instance);

  std::vector<wy_vertex> triangle_vertices;
  std::vector<uint32_t> triangle_indices;
  MakeTriangle(&triangle_vertices, &triangle_indices);
  wy_mesh_desc triangle_desc = {};
  wy3d_mesh_desc_init(&triangle_desc);
  triangle_desc.vertices = triangle_vertices.data();
  triangle_desc.vertex_count = static_cast<uint32_t>(triangle_vertices.size());
  triangle_desc.indices = triangle_indices.data();
  triangle_desc.index_count = static_cast<uint32_t>(triangle_indices.size());
  wy_mesh triangle_mesh = 0;
  wy_material triangle_material = 0;
  wy_instance triangle_instance = 0;
  if (wy3d_mesh_create(ctx, &triangle_desc, &triangle_mesh) == WY_OK) {
    wy_material_desc triangle_material_desc = {};
    wy3d_material_desc_init(&triangle_material_desc);
    triangle_material_desc.model = WY_MATERIAL_UNLIT;
    triangle_material_desc.base_color = wy_color{60, 220, 170, 255};
    triangle_material_desc.cull_backfaces = 0;
    if (wy3d_material_create(ctx, &triangle_material_desc, &triangle_material) == WY_OK) {
      wy_instance_desc triangle_instance_desc = {};
      wy3d_instance_desc_init(&triangle_instance_desc);
      triangle_instance_desc.mesh = triangle_mesh;
      triangle_instance_desc.material = triangle_material;
      triangle_instance_desc.transform[12] = 0.75f;
      triangle_instance_desc.transform[13] = 0.45f;
      triangle_instance_desc.transform[14] = 0.5f;
      if (wy3d_instance_create(ctx, &triangle_instance_desc, &triangle_instance) == WY_OK) {
        (void)wy_component_view3d_add_instance(ctx, view, triangle_instance);
      }
    }
  }

  (void)wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_buffer* tree = nullptr;
  if (wy_context_dump_tree(ctx, &tree) == WY_OK && tree != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(tree, &size);
    if (data != nullptr && size != 0) {
      result.tree.assign(data, size);
    }
    wy_buffer_release(tree);
  }
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) == WY_OK && image != nullptr) {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    const uint8_t* pixels = wy_image_data(image, &width, &height, &stride);
    if (pixels != nullptr && width > 0 && height > 0) {
      result.raster.width = width;
      result.raster.height = height;
      result.raster.stride = stride;
      result.raster.pixels.assign(pixels, pixels + static_cast<size_t>(stride) * height);
    }
    wy_image_release(image);
  }
  if (triangle_instance != 0) {
    (void)wy3d_instance_destroy(ctx, triangle_instance);
  }
  if (triangle_material != 0) {
    (void)wy3d_material_destroy(ctx, triangle_material);
  }
  if (triangle_mesh != 0) {
    (void)wy3d_mesh_destroy(ctx, triangle_mesh);
  }
  (void)wy3d_instance_destroy(ctx, cube_instance);
  (void)wy3d_material_destroy(ctx, cube_material);
  (void)wy3d_mesh_destroy(ctx, cube_mesh);
  wy_context_destroy(ctx);
  return result;
}

bool SaveRaster(const char* path, const Raster& raster) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) {
    return false;
  }
  file.write(reinterpret_cast<const char*>(raster.pixels.data()),
             static_cast<std::streamsize>(raster.pixels.size()));
  return file.good();
}

bool LoadRaster(const char* path, Raster* out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }
  file.seekg(0, std::ios::end);
  const std::streamoff size = file.tellg();
  file.seekg(0, std::ios::beg);
  if (size <= 0) {
    return false;
  }
  out->width = kWidth;
  out->height = kHeight;
  out->stride = kWidth * 4;
  out->pixels.resize(static_cast<size_t>(size));
  file.read(reinterpret_cast<char*>(out->pixels.data()), size);
  return file.good() || file.eof();
}

}  // namespace

int main(int argc, char** argv) {
  const RenderResult first = RenderView3DGolden();
  const RenderResult second = RenderView3DGolden();
  if (first.raster.pixels.empty() || second.raster.pixels.empty()) {
    std::fprintf(stderr, "view3d golden render failed\n");
    return 1;
  }
  if (first.raster.width != static_cast<uint32_t>(kWidth) ||
      first.raster.height != static_cast<uint32_t>(kHeight) ||
      first.raster.stride != static_cast<uint32_t>(kWidth * 4) ||
      first.raster.pixels != second.raster.pixels || first.tree != second.tree) {
    std::fprintf(stderr, "view3d golden render is not deterministic\n");
    return 1;
  }
  if (first.tree.find("\"kind\":\"view3d\"") == std::string::npos ||
      first.tree.find("\"view3d_instances\":2") == std::string::npos) {
    std::fprintf(stderr, "view3d golden tree dump is missing the View3D scene\n");
    return 1;
  }
  auto pixel = [&](int x, int y, const uint8_t** out) {
    *out = first.raster.pixels.data() + static_cast<size_t>(y) * first.raster.stride +
           static_cast<size_t>(x) * 4;
  };
  const uint8_t* corner = nullptr;
  pixel(3, 3, &corner);
  if (corner[0] != first.clear.r || corner[1] != first.clear.g || corner[2] != first.clear.b) {
    std::fprintf(stderr, "view3d golden clear color mismatch at corner\n");
    return 1;
  }
  const uint8_t* center = nullptr;
  pixel(kWidth / 2, kHeight / 2, &center);
  const int max_clear_difference =
      std::max({std::abs(static_cast<int>(center[0]) - first.clear.r),
                std::abs(static_cast<int>(center[1]) - first.clear.g),
                std::abs(static_cast<int>(center[2]) - first.clear.b)});
  if (max_clear_difference < 25) {
    std::fprintf(stderr, "view3d golden center pixel did not render the mesh\n");
    return 1;
  }
  int covered = 0;
  for (int y = 0; y < kHeight; ++y) {
    for (int x = 0; x < kWidth; ++x) {
      const uint8_t* p = nullptr;
      pixel(x, y, &p);
      if (p[0] != first.clear.r || p[1] != first.clear.g || p[2] != first.clear.b) {
        ++covered;
      }
    }
  }
  if (covered < 4000) {
    std::fprintf(stderr, "view3d golden rendered too few mesh pixels: %d\n", covered);
    return 1;
  }
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <baseline.rgba> [--update]\n", argv[0]);
    return 2;
  }
  const bool update = argc > 2 && std::strcmp(argv[2], "--update") == 0;
  if (update) {
    std::filesystem::path target(argv[1]);
    if (target.has_parent_path()) {
      std::filesystem::create_directories(target.parent_path());
    }
    if (!SaveRaster(argv[1], first.raster)) {
      std::fprintf(stderr, "failed to write view3d golden baseline %s\n", argv[1]);
      return 1;
    }
    std::printf("view3d golden baseline updated: %s\n", argv[1]);
    return 0;
  }
  Raster baseline;
  if (!LoadRaster(argv[1], &baseline) || baseline.pixels.size() != first.raster.pixels.size()) {
    std::fprintf(stderr, "committed view3d golden baseline missing or malformed: %s\n", argv[1]);
    return 1;
  }
  uint64_t total = 0;
  int maximum = 0;
  uint64_t large = 0;
  for (size_t index = 0; index < first.raster.pixels.size(); ++index) {
    const int diff = std::abs(static_cast<int>(first.raster.pixels[index]) -
                              static_cast<int>(baseline.pixels[index]));
    total += static_cast<uint64_t>(diff);
    maximum = std::max(maximum, diff);
    if (diff > 8) {
      ++large;
    }
  }
  const double mean = static_cast<double>(total) / static_cast<double>(first.raster.pixels.size());
  const double mismatch =
      static_cast<double>(large) / static_cast<double>(first.raster.pixels.size());
  if (maximum > 8 || large > static_cast<uint64_t>(first.raster.pixels.size() / 1000)) {
    std::filesystem::create_directories("build/acceptance/D3-001");
    SaveRaster("build/acceptance/D3-001/view3d_frame.rgba", first.raster);
    SaveRaster("build/acceptance/D3-001/view3d_baseline.rgba", baseline);
    std::ofstream diff("build/acceptance/D3-001/diff.json");
    diff << "{\"max\":" << maximum << ",\"mean\":" << mean << ",\"mismatch_gt8\":" << mismatch
         << "}\n";
    std::fprintf(stderr, "view3d golden mismatch: max=%d mean=%.6f mismatch_gt8=%.6f\n", maximum,
                 mean, mismatch);
    return 1;
  }
  std::printf("view3d golden ok: max=%d mean=%.6f covered=%d size=%ux%u tree=%zu bytes\n", maximum,
              mean, covered, first.raster.width, first.raster.height, first.tree.size());
  return 0;
}
