// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "view3d_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace wenyi::view3d {
namespace {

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
    return Vec3{};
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

Vec3 TransformPosition(const Mat4& matrix, Vec3 point) {
  const Vec4 result = TransformPoint(matrix, point);
  return Vec3{result.x, result.y, result.z};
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

}  // namespace

bool Pick(wy_context* ctx, const View3DState& state, float x, float y,
          wy_component_view3d_pick* out) {
  if (out == nullptr) {
    return false;
  }
  *out = {};
  out->struct_size = WY_COMPONENT_VIEW3D_PICK_MIN_SIZE;
  if (ctx == nullptr || !std::isfinite(x) || !std::isfinite(y)) {
    return false;
  }
  wy_rect rect = {};
  if (!ViewportRect(ctx, state, &rect) || rect.w <= 0.0f || rect.h <= 0.0f) {
    return false;
  }
  if (x < 0.0f || y < 0.0f || x >= rect.w || y >= rect.h) {
    return false;
  }
  const wy_camera& camera = state.desc.camera;
  const Vec3 eye{camera.position[0], camera.position[1], camera.position[2]};
  const Vec3 center{camera.target[0], camera.target[1], camera.target[2]};
  const Vec3 up{camera.up[0], camera.up[1], camera.up[2]};
  const Mat4 view_matrix = LookAt(eye, center, up);
  const float aspect = rect.w / rect.h;
  const Mat4 projection =
      camera.projection == WY_PROJECTION_ORTHOGRAPHIC
          ? Orthographic(camera.ortho_height, aspect, camera.near_z, camera.far_z)
          : Perspective(camera.fov_y_degrees, aspect, camera.near_z, camera.far_z);

  bool any_hit = false;
  float best_depth = std::numeric_limits<float>::infinity();
  uint32_t render_index = 0;
  for (size_t slot = 0; slot < state.instances.size(); ++slot) {
    const InstanceResource* instance = ctx->instances.Get(state.instances[slot]);
    if (instance == nullptr) {
      continue;
    }
    const MeshResource* mesh = ctx->meshes.Get(instance->mesh);
    const MaterialResource* material = ctx->materials.Get(instance->material);
    if (mesh == nullptr || material == nullptr || mesh->indices.size() < 3) {
      continue;
    }
    ++render_index;
    Mat4 model = IdentityMatrix();
    std::memcpy(model.m, instance->transform, sizeof(model.m));
    const Mat4 mvp = MultiplyMatrix(projection, MultiplyMatrix(view_matrix, model));
    for (size_t index = 0; index + 2 < mesh->indices.size(); index += 3) {
      const uint32_t ia = mesh->indices[index];
      const uint32_t ib = mesh->indices[index + 1];
      const uint32_t ic = mesh->indices[index + 2];
      if (ia >= mesh->vertices.size() || ib >= mesh->vertices.size() ||
          ic >= mesh->vertices.size()) {
        continue;
      }
      const wy_vertex& va = mesh->vertices[ia];
      const wy_vertex& vb = mesh->vertices[ib];
      const wy_vertex& vc = mesh->vertices[ic];
      const Vec4 ca = TransformPoint(mvp, Vec3{va.position[0], va.position[1], va.position[2]});
      const Vec4 cb = TransformPoint(mvp, Vec3{vb.position[0], vb.position[1], vb.position[2]});
      const Vec4 cc = TransformPoint(mvp, Vec3{vc.position[0], vc.position[1], vc.position[2]});
      if (ca.w <= 0.0001f || cb.w <= 0.0001f || cc.w <= 0.0001f) {
        continue;
      }
      float ax = (ca.x / ca.w * 0.5f + 0.5f) * rect.w;
      float ay = (1.0f - (ca.y / ca.w * 0.5f + 0.5f)) * rect.h;
      float bx = (cb.x / cb.w * 0.5f + 0.5f) * rect.w;
      float by = (1.0f - (cb.y / cb.w * 0.5f + 0.5f)) * rect.h;
      float cx = (cc.x / cc.w * 0.5f + 0.5f) * rect.w;
      float cy = (1.0f - (cc.y / cc.w * 0.5f + 0.5f)) * rect.h;
      float az = ca.z / ca.w;
      float bz = cb.z / cb.w;
      float cz = cc.z / cc.w;
      Vec3 wa = TransformPosition(model, Vec3{va.position[0], va.position[1], va.position[2]});
      Vec3 wb = TransformPosition(model, Vec3{vb.position[0], vb.position[1], vb.position[2]});
      Vec3 wc = TransformPosition(model, Vec3{vc.position[0], vc.position[1], vc.position[2]});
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
        std::swap(wb, wc);
        area = -area;
      }
      const float w0 = Edge(bx, by, cx, cy, x, y) / area;
      const float w1 = Edge(cx, cy, ax, ay, x, y) / area;
      const float w2 = 1.0f - w0 - w1;
      constexpr float kEdgeTolerance = -0.00001f;
      if (w0 < kEdgeTolerance || w1 < kEdgeTolerance || w2 < kEdgeTolerance) {
        continue;
      }
      const float depth = w0 * az + w1 * bz + w2 * cz;
      if (any_hit && depth >= best_depth) {
        continue;
      }
      any_hit = true;
      best_depth = depth;
      const Vec3 world = Add(Add(Scale(wa, std::max(0.0f, w0)), Scale(wb, std::max(0.0f, w1))),
                             Scale(wc, std::max(0.0f, w2)));
      out->flags = WY_COMPONENT_VIEW3D_PICK_HIT;
      out->instance = state.instances[slot];
      out->instance_index = static_cast<uint64_t>(slot);
      out->instance_id = render_index;
      out->depth = std::clamp(depth * 0.5f + 0.5f, 0.0f, 1.0f);
      out->distance = std::sqrt(Dot(Sub(world, eye), Sub(world, eye)));
      out->hit[0] = world.x;
      out->hit[1] = world.y;
      out->hit[2] = world.z;
    }
  }
  if (!any_hit) {
    out->flags = 0;
    out->instance = 0;
    out->instance_id = 0;
    return false;
  }
  return true;
}

}  // namespace wenyi::view3d
