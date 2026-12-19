// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec2 v_local;
layout(location = 3) in vec2 v_screen_uv;
layout(location = 4) in vec2 v_clip_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_texture;
layout(set = 2, binding = 1) uniform sampler2D u_gradient;
layout(set = 2, binding = 2) uniform sampler2D u_clip;
layout(set = 2, binding = 3) uniform sampler2D u_dst;

struct Primitive {
  vec4 a; // ax, ay, kind (0=segment,1=circle,2=triangle), half/radius
  vec4 b; // bx, by, cx, cy (triangle)
};

layout(set = 2, binding = 4) readonly buffer SegmentBuffer {
  Primitive segments[];
} u_segments;

layout(set = 3, binding = 0) uniform PathU {
  vec4 gradient_start_end; // start.xy, end.xy
  vec4 gradient_info;      // radius, angle, type, spread
  vec4 meta;               // first_segment, segment_count, flags, opacity
  vec4 tile;               // owned tile x0, y0, x1, y1 (local space)
  vec4 inv;                // inverse affine 2x2: m00, m01, m10, m11
  vec4 inv_offset;         // inverse affine target offset; z = conformal AA scale
} u;

float Spread(float value) {
  int spread = int(u.gradient_info.w);
  if (spread == 1) {
    return value - floor(value);
  }
  if (spread == 2) {
    float wrapped = abs(value - floor(value));
    return wrapped <= 0.5 ? wrapped * 2.0 : (1.0 - wrapped) * 2.0;
  }
  return clamp(value, 0.0, 1.0);
}

vec4 SampleGradient(vec2 p) {
  if (u.gradient_info.z < -0.5) {
    return v_color;
  }
  float t = 0.0;
  int type = int(u.gradient_info.z);
  if (type == 1) {
    vec2 delta = p - u.gradient_start_end.xy;
    t = length(delta) / max(u.gradient_info.x, 0.00001);
  } else if (type == 2) {
    vec2 delta = p - u.gradient_start_end.xy;
    const float kPi = 3.14159265358979323846;
    t = (atan(delta.y, delta.x) - u.gradient_info.y) / (2.0 * kPi);
    t -= floor(t);
  } else {
    vec2 delta = u.gradient_start_end.zw - u.gradient_start_end.xy;
    float length_sq = dot(delta, delta);
    t = length_sq <= 0.000001
            ? 0.0
            : dot(p - u.gradient_start_end.xy, delta) / length_sq;
  }
  t = Spread(t);
  return texture(u_gradient, vec2(t, 0.5));
}

float EdgeDistance(vec2 p, vec2 a, vec2 b) {
  vec2 ab = b - a;
  float length_sq = dot(ab, ab);
  if (length_sq <= 0.0000001) {
    return length(p - a);
  }
  float t = clamp(dot(p - a, ab) / length_sq, 0.0, 1.0);
  return length(p - (a + ab * t));
}

// Butt-ended segment rectangle. The stroke body is a rectangle, not a capsule;
// round/square caps and joins are separate primitives.
float SegmentBoxDistance(vec2 p, vec2 a, vec2 b, float half_width) {
  vec2 ab = b - a;
  float len = length(ab);
  if (len <= 0.000001) {
    return length(p - a) - half_width;
  }
  vec2 dir = ab / len;
  vec2 n = vec2(-dir.y, dir.x);
  float along = dot(p - a, dir);
  float across = abs(dot(p - a, n));
  vec2 q = vec2(abs(along - len * 0.5) - len * 0.5, across - half_width);
  return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0);
}

float CircleDistance(vec2 p, vec2 c, float radius) {
  return length(p - c) - radius;
}

float TriangleDistance(vec2 p, vec2 a, vec2 b, vec2 c) {
  float d = min(min(EdgeDistance(p, a, b), EdgeDistance(p, b, c)), EdgeDistance(p, c, a));
  float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
  float e0 = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
  float e1 = (c.x - b.x) * (p.y - b.y) - (c.y - b.y) * (p.x - b.x);
  float e2 = (a.x - c.x) * (p.y - c.y) - (a.y - c.y) * (p.x - c.x);
  bool inside = (area >= 0.0 && e0 >= 0.0 && e1 >= 0.0 && e2 >= 0.0) ||
                (area <= 0.0 && e0 <= 0.0 && e1 <= 0.0 && e2 <= 0.0);
  return inside ? -d : d;
}

// Coordinates outside a bounded clip target's content rectangle are clipped;
// clamp-to-edge sampling must not leak the mask edge.
float SampleClip(vec2 uv) {
  if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) {
    return 0.0;
  }
  return texture(u_clip, uv).r;
}

void main() {
  int first = int(u.meta.x);
  int count = int(u.meta.y);
  int flags = int(u.meta.z);
  bool even_odd = (flags & 1) != 0;
  bool stroke = (flags & 2) != 0;
  bool mask_mode = (flags & 4) != 0;
  bool antialias = (flags & 8) != 0;
  bool capsule_stroke = (flags & 128) != 0;
  // Reconstruct path-local coordinates from the rasterized fragment position.
  // Different tile quads would otherwise interpolate v_local with different
  // rounding and produce isolated 1-LSB coverage differences.
  vec2 p = (flags & 32) != 0
               ? vec2(dot(u.inv.xy, gl_FragCoord.xy), dot(u.inv.zw, gl_FragCoord.xy)) +
                     u.inv_offset.xy
               : v_local;
  float min_distance = 1.0e20;
  float winding = 0.0;
  float crossings = 0.0;
  float stroke_distance = 1.0e20;
  if (capsule_stroke) {
    // Round-join/cap strokes are the exact dilation of the centerline
    // polyline: min centerline distance minus half width is a true union
    // signed distance without internal segment-end seams.
    for (int i = 0; i < count; ++i) {
      Primitive prim = u_segments.segments[first + i];
      if (int(prim.a.z) == 0) {
        stroke_distance =
            min(stroke_distance, EdgeDistance(p, prim.a.xy, prim.b.xy) - prim.a.w);
      }
    }
  } else {
    for (int i = 0; i < count; ++i) {
      Primitive prim = u_segments.segments[first + i];
      if (stroke) {
        int kind = int(prim.a.z);
        if (kind == 1) {
          stroke_distance = min(stroke_distance, CircleDistance(p, prim.a.xy, prim.a.w));
        } else if (kind == 2) {
          stroke_distance = min(stroke_distance,
                                TriangleDistance(p, prim.a.xy, prim.b.xy, prim.b.zw));
        } else {
          stroke_distance =
              min(stroke_distance, SegmentBoxDistance(p, prim.a.xy, prim.b.xy, prim.a.w));
        }
      } else {
        vec2 a = prim.a.xy;
        vec2 b = prim.b.xy;
        // Fill tiles encode the winding contributed by segments outside the
        // tile as synthetic vertical crossings at the tile's right edge. They
        // affect winding/parity only and must never contribute to the edge
        // distance (a.z == 0 marks a real contour edge).
        if (prim.a.z < 0.5) {
          min_distance = min(min_distance, EdgeDistance(p, a, b));
        }
        if ((a.y <= p.y) != (b.y <= p.y)) {
          float x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
          if (x > p.x) {
            winding += b.y > a.y ? 1.0 : -1.0;
            crossings += 1.0;
          }
        }
      }
    }
  }
  float signed_distance = 0.0;
  if (stroke) {
    signed_distance = stroke_distance;
  } else {
    bool inside = even_odd ? mod(crossings, 2.0) > 0.5 : abs(winding) > 0.5;
    signed_distance = inside ? -min_distance : min_distance;
  }
  float coverage = 0.0;
  if (antialias) {
    if ((flags & 64) != 0) {
      // Every primitive distance is a Euclidean local SDF (unit gradient) and
      // the conformal transform maps one local unit to `inv_offset.z` device
      // pixels, so the pixel footprint along the edge normal is exact and
      // independent of neighbouring fragments. This avoids derivative
      // instability across thin curved strokes and diagonal L1 over-blur.
      coverage = clamp(0.5 - signed_distance * u.inv_offset.z, 0.0, 1.0);
    } else {
      // Non-conformal transforms keep the Euclidean derivative magnitude
      // instead of fwidth's L1 sum, matching the physical pixel footprint in
      // every direction.
      float width =
          max(length(vec2(dFdx(signed_distance), dFdy(signed_distance))), 0.0001);
      coverage = clamp(0.5 - signed_distance / width, 0.0, 1.0);
    }
  } else {
    coverage = signed_distance <= 0.0 ? 1.0 : 0.0;
  }
  // Tiled draws overlap by the AA guard band so fwidth() sees a complete
  // neighbourhood across the tile edge. Ownership is exactly one rectangle
  // (the left/bottom edge is inclusive, right/top exclusive) and the test runs
  // after coverage so helper invocations still compute the derivative input.
  if ((flags & 16) != 0) {
    if (p.x < u.tile.x || p.y < u.tile.y || p.x >= u.tile.z || p.y >= u.tile.w) {
      discard;
    }
  }
  if (coverage <= 0.0) {
    discard;
  }
  float clip = SampleClip(v_clip_uv);
  if (mask_mode) {
    o_color = vec4(coverage * clip, 0.0, 0.0, 1.0);
    return;
  }
  vec4 color = SampleGradient(p);
  float alpha = color.a * coverage * u.meta.w * clip;
  o_color = vec4(color.rgb * alpha, alpha);
}
