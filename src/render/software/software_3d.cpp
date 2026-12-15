// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace wenyi::software {

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

struct Vec4 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  float w = 0.0f;
};

struct Mat4 {
  float m[16] = {};
};

Vec3 Add(Vec3 a, Vec3 b) { return Vec3{a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) { return Vec3{a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Scale(Vec3 a, float s) { return Vec3{a.x * s, a.y * s, a.z * s}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) {
  return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 Normalize(Vec3 v) {
  const float length = std::sqrt(Dot(v, v));
  if (length <= 0.000001f) {
    return Vec3{0.0f, 0.0f, 0.0f};
  }
  return Scale(v, 1.0f / length);
}

Mat4 IdentityMatrix() {
  Mat4 result;
  result.m[0] = 1.0f;
  result.m[5] = 1.0f;
  result.m[10] = 1.0f;
  result.m[15] = 1.0f;
  return result;
}

Mat4 MultiplyMatrix(const Mat4& a, const Mat4& b) {
  Mat4 result;
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      float value = 0.0f;
      for (int k = 0; k < 4; ++k) {
        value += a.m[k * 4 + row] * b.m[column * 4 + k];
      }
      result.m[column * 4 + row] = value;
    }
  }
  return result;
}

Vec4 TransformPoint(const Mat4& matrix, Vec3 point) {
  return Vec4{
      matrix.m[0] * point.x + matrix.m[4] * point.y + matrix.m[8] * point.z + matrix.m[12],
      matrix.m[1] * point.x + matrix.m[5] * point.y + matrix.m[9] * point.z + matrix.m[13],
      matrix.m[2] * point.x + matrix.m[6] * point.y + matrix.m[10] * point.z + matrix.m[14],
      matrix.m[3] * point.x + matrix.m[7] * point.y + matrix.m[11] * point.z + matrix.m[15]};
}

Vec3 TransformDirection(const Mat4& matrix, Vec3 direction) {
  return Vec3{matrix.m[0] * direction.x + matrix.m[4] * direction.y + matrix.m[8] * direction.z,
              matrix.m[1] * direction.x + matrix.m[5] * direction.y + matrix.m[9] * direction.z,
              matrix.m[2] * direction.x + matrix.m[6] * direction.y + matrix.m[10] * direction.z};
}

Mat4 LookAt(Vec3 eye, Vec3 target, Vec3 up) {
  const Vec3 forward = Normalize(Sub(target, eye));
  Vec3 right = Normalize(Cross(forward, up));
  if (Dot(right, right) < 0.000001f) {
    right = Vec3{1.0f, 0.0f, 0.0f};
  }
  const Vec3 corrected_up = Cross(right, forward);
  Mat4 result = IdentityMatrix();
  result.m[0] = right.x;
  result.m[4] = right.y;
  result.m[8] = right.z;
  result.m[12] = -Dot(right, eye);
  result.m[1] = corrected_up.x;
  result.m[5] = corrected_up.y;
  result.m[9] = corrected_up.z;
  result.m[13] = -Dot(corrected_up, eye);
  result.m[2] = -forward.x;
  result.m[6] = -forward.y;
  result.m[10] = -forward.z;
  result.m[14] = Dot(forward, eye);
  return result;
}

// Projects into the OpenGL-style clip space used by the software rasterizer:
// normalized device depth is in [-1, 1] with -1 at the near plane. The GPU
// backend uses the SDL3 [0, 1] convention; diagnostics convert both to [0, 1].
Mat4 Perspective(float fov_y_degrees, float aspect, float near_z, float far_z) {
  constexpr float kPi = 3.14159265358979323846f;
  const float f = 1.0f / std::tan(fov_y_degrees * kPi / 360.0f);
  Mat4 result;
  result.m[0] = f / std::max(0.0001f, aspect);
  result.m[5] = f;
  result.m[10] = (far_z + near_z) / (near_z - far_z);
  result.m[11] = -1.0f;
  result.m[14] = (2.0f * far_z * near_z) / (near_z - far_z);
  return result;
}

Mat4 Orthographic(float height, float aspect, float near_z, float far_z) {
  const float half_h = std::max(0.0001f, height) * 0.5f;
  const float half_w = half_h * aspect;
  Mat4 result = IdentityMatrix();
  result.m[0] = 1.0f / half_w;
  result.m[5] = 1.0f / half_h;
  result.m[10] = -2.0f / (far_z - near_z);
  result.m[14] = -(far_z + near_z) / (far_z - near_z);
  return result;
}

float Edge(float ax, float ay, float bx, float by, float px, float py) {
  return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

Color MultiplyColor(Color a, Color b) { return Color{a.r * b.r, a.g * b.g, a.b * b.b, a.a * b.a}; }

Color SampleTexture3D(const TextureResource& texture, float u, float v) {
  if (texture.width == 0 || texture.height == 0 || texture.rgba.empty()) {
    return Color{1.0f, 1.0f, 1.0f, 1.0f};
  }
  const float wrapped_u = u - std::floor(u);
  const float wrapped_v = v - std::floor(v);
  const int x = std::clamp(static_cast<int>(wrapped_u * static_cast<float>(texture.width)), 0,
                           static_cast<int>(texture.width) - 1);
  const int y = std::clamp(static_cast<int>(wrapped_v * static_cast<float>(texture.height)), 0,
                           static_cast<int>(texture.height) - 1);
  const uint8_t* pixel = texture.rgba.data() + static_cast<size_t>(y) * texture.stride + x * 4;
  return Color{pixel[0] / 255.0f, pixel[1] / 255.0f, pixel[2] / 255.0f, pixel[3] / 255.0f};
}

void RenderView3DCore(wy_context* ctx, const PaintView3D& view, int width, int height,
                      uint8_t* color, int stride, int sample_axis,
                      std::vector<float>* diagnostic_depth, std::vector<uint32_t>* diagnostic_ids) {
  std::vector<float> depth(static_cast<size_t>(width) * height,
                           std::numeric_limits<float>::infinity());
  Surface local{color, width, height, stride};
  Clear(local, FromWyColor(view.clear_color));
  if (diagnostic_depth != nullptr) {
    diagnostic_depth->assign(static_cast<size_t>(width) * height, 1.0f);
  }
  if (diagnostic_ids != nullptr) {
    diagnostic_ids->assign(static_cast<size_t>(width) * height, 0u);
  }

  const wy_camera& camera = view.camera;
  const Vec3 eye{camera.position[0], camera.position[1], camera.position[2]};
  const Vec3 center{camera.target[0], camera.target[1], camera.target[2]};
  const Vec3 up{camera.up[0], camera.up[1], camera.up[2]};
  const Mat4 view_matrix = LookAt(eye, center, up);
  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  const Mat4 projection =
      camera.projection == WY_PROJECTION_ORTHOGRAPHIC
          ? Orthographic(camera.ortho_height, aspect, camera.near_z, camera.far_z)
          : Perspective(camera.fov_y_degrees, aspect, camera.near_z, camera.far_z);

  const int samples = std::max(1, sample_axis);
  for (size_t instance_index = 0; instance_index < view.instances.size(); ++instance_index) {
    const PaintInstance& instance = view.instances[instance_index];
    const uint32_t instance_id = static_cast<uint32_t>(instance_index + 1);
    const MeshResource* mesh = ctx->meshes.Get(instance.mesh);
    const MaterialResource* material = ctx->materials.Get(instance.material);
    if (mesh == nullptr || material == nullptr || mesh->indices.size() < 3) {
      continue;
    }
    Mat4 model = IdentityMatrix();
    std::memcpy(model.m, instance.transform, sizeof(model.m));
    const Mat4 mvp = MultiplyMatrix(projection, MultiplyMatrix(view_matrix, model));
    const Color base = FromWyColor(material->base_color);
    const Vec3 light = Normalize(Vec3{0.45f, 0.8f, 0.35f});
    const TextureResource* material_texture =
        material->base_texture == 0 ? nullptr : ctx->textures.Get(material->base_texture);

    for (size_t index = 0; index + 2 < mesh->indices.size(); index += 3) {
      const wy_vertex& a = mesh->vertices[mesh->indices[index]];
      const wy_vertex& b = mesh->vertices[mesh->indices[index + 1]];
      const wy_vertex& c = mesh->vertices[mesh->indices[index + 2]];
      const Vec4 ca = TransformPoint(mvp, Vec3{a.position[0], a.position[1], a.position[2]});
      const Vec4 cb = TransformPoint(mvp, Vec3{b.position[0], b.position[1], b.position[2]});
      const Vec4 cc = TransformPoint(mvp, Vec3{c.position[0], c.position[1], c.position[2]});
      if (ca.w <= 0.0001f || cb.w <= 0.0001f || cc.w <= 0.0001f) {
        continue;
      }

      float ax = (ca.x / ca.w * 0.5f + 0.5f) * static_cast<float>(width);
      float ay = (1.0f - (ca.y / ca.w * 0.5f + 0.5f)) * static_cast<float>(height);
      float bx = (cb.x / cb.w * 0.5f + 0.5f) * static_cast<float>(width);
      float by = (1.0f - (cb.y / cb.w * 0.5f + 0.5f)) * static_cast<float>(height);
      float cx = (cc.x / cc.w * 0.5f + 0.5f) * static_cast<float>(width);
      float cy = (1.0f - (cc.y / cc.w * 0.5f + 0.5f)) * static_cast<float>(height);
      float az = ca.z / ca.w;
      float bz = cb.z / cb.w;
      float cz = cc.z / cc.w;

      float area = Edge(ax, ay, bx, by, cx, cy);
      if (std::fabs(area) <= 0.000001f) {
        continue;
      }
      if (area < 0.0f) {
        if (material->cull_backfaces) {
          continue;
        }
        std::swap(bx, cx);
        std::swap(by, cy);
        std::swap(bz, cz);
        area = -area;
      }

      const Vec3 normal_a =
          Normalize(TransformDirection(model, Vec3{a.normal[0], a.normal[1], a.normal[2]}));
      const Vec3 normal_b =
          Normalize(TransformDirection(model, Vec3{b.normal[0], b.normal[1], b.normal[2]}));
      const Vec3 normal_c =
          Normalize(TransformDirection(model, Vec3{c.normal[0], c.normal[1], c.normal[2]}));

      const int min_x = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}))));
      const int max_x = std::min(width - 1, static_cast<int>(std::ceil(std::max({ax, bx, cx}))));
      const int min_y = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}))));
      const int max_y = std::min(height - 1, static_cast<int>(std::ceil(std::max({ay, by, cy}))));

      for (int py = min_y; py <= max_y; ++py) {
        for (int px = min_x; px <= max_x; ++px) {
          const size_t offset = static_cast<size_t>(py) * width + px;
          int covered = 0;
          float best_z = std::numeric_limits<float>::infinity();
          Color best_color = base;
          for (int sy = 0; sy < samples; ++sy) {
            const float sample_y = static_cast<float>(py) +
                                   (static_cast<float>(sy) + 0.5f) / static_cast<float>(samples);
            for (int sx = 0; sx < samples; ++sx) {
              const float sample_x = static_cast<float>(px) +
                                     (static_cast<float>(sx) + 0.5f) / static_cast<float>(samples);
              const float w0 = Edge(bx, by, cx, cy, sample_x, sample_y) / area;
              const float w1 = Edge(cx, cy, ax, ay, sample_x, sample_y) / area;
              const float w2 = 1.0f - w0 - w1;
              if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                continue;
              }
              const float z = w0 * az + w1 * bz + w2 * cz;
              if (z >= depth[offset]) {
                continue;
              }
              ++covered;
              if (z < best_z) {
                best_z = z;
                const Vec3 normal = Normalize(
                    Add(Add(Scale(normal_a, w0), Scale(normal_b, w1)), Scale(normal_c, w2)));
                Color pixel_color = base;
                if (material_texture != nullptr) {
                  const float u = w0 * a.uv[0] + w1 * b.uv[0] + w2 * c.uv[0];
                  const float v = w0 * a.uv[1] + w1 * b.uv[1] + w2 * c.uv[1];
                  pixel_color =
                      MultiplyColor(pixel_color, SampleTexture3D(*material_texture, u, v));
                }
                if (material->model == WY_MATERIAL_LAMBERT) {
                  const float diffuse = std::max(0.0f, Dot(normal, light));
                  const float shade = 0.22f + 0.78f * diffuse;
                  pixel_color.r *= shade;
                  pixel_color.g *= shade;
                  pixel_color.b *= shade;
                }
                pixel_color.a = 1.0f;
                best_color = pixel_color;
              }
            }
          }
          if (covered == 0) {
            continue;
          }
          depth[offset] = best_z;
          if (diagnostic_depth != nullptr) {
            (*diagnostic_depth)[offset] = best_z * 0.5f + 0.5f;
          }
          if (diagnostic_ids != nullptr) {
            (*diagnostic_ids)[offset] = instance_id;
          }
          best_color.a =
              std::min(1.0f, static_cast<float>(covered) / static_cast<float>(samples * samples));
          BlendPixel(local, px, py, best_color, 1.0f, WY_BLEND_SRC_OVER);
        }
      }
    }
  }
}

void RenderView3D(wy_context* ctx, const PaintView3D& view, Surface& target) {
  const wy_rect rect = view.rect;
  const int x0 = std::max(0, static_cast<int>(std::floor(rect.x)));
  const int y0 = std::max(0, static_cast<int>(std::floor(rect.y)));
  const int x1 = std::min(target.width, static_cast<int>(std::ceil(rect.x + rect.w)));
  const int y1 = std::min(target.height, static_cast<int>(std::ceil(rect.y + rect.h)));
  const int width = x1 - x0;
  const int height = y1 - y0;
  if (width <= 0 || height <= 0) {
    return;
  }

  std::vector<uint8_t> color(static_cast<size_t>(width) * height * 4);
  const int sample_axis = view.msaa <= 1 ? 1 : 4;
  RenderView3DCore(ctx, view, width, height, color.data(), width * 4, sample_axis, nullptr,
                   nullptr);

  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const uint8_t* src = color.data() + static_cast<size_t>(y) * width * 4 + x * 4;
      BlendPixel(target, x0 + x, y0 + y,
                 Color{src[0] / 255.0f, src[1] / 255.0f, src[2] / 255.0f, src[3] / 255.0f}, 1.0f,
                 WY_BLEND_SRC_OVER);
    }
  }
}

bool RenderView3DImage(wy_context* ctx, const PaintView3D& view, Image* out) {
  constexpr int kMaxViewDimension = 8192;
  const int width = std::max(0, static_cast<int>(std::ceil(view.rect.w)));
  const int height = std::max(0, static_cast<int>(std::ceil(view.rect.h)));
  if (width == 0 || height == 0 || width > kMaxViewDimension || height > kMaxViewDimension) {
    return false;
  }
  out->width = static_cast<uint32_t>(width);
  out->height = static_cast<uint32_t>(height);
  out->stride = out->width * 4;
  out->rgba.assign(static_cast<size_t>(out->stride) * out->height, 0);
  Surface surface{out->rgba.data(), width, height, static_cast<int>(out->stride)};
  PaintView3D local = view;
  local.rect = wy_rect{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)};
  RenderView3D(ctx, local, surface);
  return true;
}

// Deterministic software reference used by the GPU 3D acceptance test. It
// renders a single center sample per pixel so depth and instance ids are
// unambiguous and can be compared with the GPU depth/ID targets.
bool RenderView3DDiagnosticSoftware(wy_context* ctx, const PaintView3D& view, View3DTargets* out) {
  if (ctx == nullptr || out == nullptr) {
    return false;
  }
  constexpr int kMaxViewDimension = 8192;
  const int width = std::max(0, static_cast<int>(std::ceil(view.rect.w)));
  const int height = std::max(0, static_cast<int>(std::ceil(view.rect.h)));
  if (width == 0 || height == 0 || width > kMaxViewDimension || height > kMaxViewDimension) {
    return false;
  }
  out->width = static_cast<uint32_t>(width);
  out->height = static_cast<uint32_t>(height);
  out->color.assign(static_cast<size_t>(width) * height * 4, 0);
  RenderView3DCore(ctx, view, width, height, out->color.data(), width * 4, 1, &out->depth,
                   &out->ids);
  return true;
}

}  // namespace wenyi::software

namespace wenyi {

bool RenderView3DDiagnosticSoftware(wy_context* ctx, const PaintView3D& view, View3DTargets* out) {
  return software::RenderView3DDiagnosticSoftware(ctx, view, out);
}

}  // namespace wenyi
