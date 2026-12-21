// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "e2e_scene.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "wenyi/wenyi_3d.h"
#include "wenyi/wenyi_diagnostics.h"

namespace wenyi_e2e {
namespace {

struct CaptureImage {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t stride = 0;
  std::vector<uint8_t> pixels;

  bool valid() const {
    return width > 0 && height > 0 && stride >= width * 4u &&
           pixels.size() >= static_cast<size_t>(stride) * height;
  }

  wy_color at(int x, int y) const {
    wy_color color = {};
    if (!valid() || x < 0 || y < 0 || static_cast<uint32_t>(x) >= width ||
        static_cast<uint32_t>(y) >= height) {
      return color;
    }
    const size_t offset = static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4u;
    color.r = pixels[offset + 0u];
    color.g = pixels[offset + 1u];
    color.b = pixels[offset + 2u];
    color.a = pixels[offset + 3u];
    return color;
  }

  uint64_t hash() const {
    uint64_t value = 1469598103934665603ULL;
    const size_t size =
        std::min(pixels.size(), static_cast<size_t>(stride) * static_cast<size_t>(height));
    for (size_t index = 0; index < size; ++index) {
      value ^= pixels[index];
      value *= 1099511628211ULL;
    }
    return value;
  }
};

struct FrameScale {
  float logical_width = 1.0f;
  float logical_height = 1.0f;
  uint32_t capture_width = 1;
  uint32_t capture_height = 1;

  int px(float logical_x) const {
    const float ratio = static_cast<float>(capture_width) / std::max(1.0f, logical_width);
    const int value = static_cast<int>(std::lround(logical_x * ratio));
    return std::clamp(value, 0, static_cast<int>(capture_width) - 1);
  }

  int py(float logical_y) const {
    const float ratio = static_cast<float>(capture_height) / std::max(1.0f, logical_height);
    const int value = static_cast<int>(std::lround(logical_y * ratio));
    return std::clamp(value, 0, static_cast<int>(capture_height) - 1);
  }
};

bool ReadI64(wy_context* ctx, wy_component component, uint32_t prop, int64_t* out) {
  if (out == nullptr) {
    return false;
  }
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, component, prop, &value) != WY_OK) {
    return false;
  }
  if (value.kind == WY_VALUE_I64) {
    *out = value.i64;
    return true;
  }
  if (value.kind == WY_VALUE_U64) {
    *out = static_cast<int64_t>(value.u64);
    return true;
  }
  return false;
}

bool ReadBool(wy_context* ctx, wy_component component, uint32_t prop, bool* out) {
  if (out == nullptr) {
    return false;
  }
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, component, prop, &value) != WY_OK ||
      value.kind != static_cast<uint32_t>(WY_VALUE_BOOL)) {
    return false;
  }
  *out = value.u64 != 0;
  return true;
}

std::string ReadString(wy_context* ctx, wy_component component, uint32_t prop) {
  wy_value value = wy_value_zero();
  if (wy_component_get(ctx, component, prop, &value) != WY_OK ||
      value.kind != static_cast<uint32_t>(WY_VALUE_STR)) {
    return std::string();
  }
  if (value.str.data == nullptr || value.str.len == 0) {
    return std::string();
  }
  return std::string(value.str.data, value.str.len);
}

std::string StrToString(wy_str value) {
  if (value.data == nullptr || value.len == 0) {
    return std::string();
  }
  return std::string(value.data, value.len);
}

wy_color KViewClear() { return wy_color{10, 30, 60, 255}; }
wy_color KViewGreen() { return wy_color{40, 190, 120, 255}; }

bool IsReddish(wy_color c) {
  return c.r >= 110 && static_cast<int>(c.r) > static_cast<int>(c.g) + 35 &&
         static_cast<int>(c.r) > static_cast<int>(c.b) + 35;
}

bool IsBluish(wy_color c) {
  return c.b >= 100 && static_cast<int>(c.b) > static_cast<int>(c.r) + 35 &&
         static_cast<int>(c.b) > static_cast<int>(c.g) + 10;
}

bool IsGreenish(wy_color c) {
  return c.g >= 90 && static_cast<int>(c.g) > static_cast<int>(c.r) + 25 &&
         static_cast<int>(c.g) > static_cast<int>(c.b) + 10;
}

bool IsClearBlue(wy_color c) {
  return c.b >= 25 && static_cast<int>(c.b) > static_cast<int>(c.r) + 8 &&
         static_cast<int>(c.b) >= static_cast<int>(c.g) + 5;
}

bool IsDark(wy_color c) {
  return c.r <= 90 && c.g <= 90 && c.b <= 90 && c.a >= 200;
}

void ColorText(wy_color c, char* out, size_t size) {
  std::snprintf(out, size, "(%u,%u,%u,%u)", static_cast<unsigned>(c.r),
                static_cast<unsigned>(c.g), static_cast<unsigned>(c.b),
                static_cast<unsigned>(c.a));
}

bool CaptureFrame(wy_context* ctx, CaptureImage* out) {
  if (ctx == nullptr || out == nullptr) {
    return false;
  }
  *out = CaptureImage{};
  wy_image* image = nullptr;
  if (wy_context_capture(ctx, &image) != WY_OK || image == nullptr) {
    return false;
  }
  const uint8_t* data = wy_image_data(image, &out->width, &out->height, &out->stride);
  const bool ok = data != nullptr && out->width > 0 && out->height > 0;
  if (ok) {
    out->pixels.assign(data, data + static_cast<size_t>(out->stride) * out->height);
  }
  wy_image_release(image);
  return ok && out->valid();
}

FrameScale CurrentScale(wy_context* ctx, const CaptureImage& capture) {
  FrameScale scale;
  wy_scale_info info = {};
  info.struct_size = sizeof(info);
  if (wy_context_get_scale_info(ctx, &info) == WY_OK) {
    scale.logical_width = info.layout_width > 0 ? static_cast<float>(info.layout_width) : 1.0f;
    scale.logical_height = info.layout_height > 0 ? static_cast<float>(info.layout_height) : 1.0f;
  }
  scale.capture_width = capture.width > 0 ? capture.width : 1u;
  scale.capture_height = capture.height > 0 ? capture.height : 1u;
  return scale;
}

wy_style AbsoluteStyle(float x, float y, float w, float h) {
  wy_style style = {};
  wy_style_init(&style);
  style.position = WY_POSITION_ABSOLUTE;
  style.left.kind = WY_LENGTH_PX;
  style.left.value = x;
  style.top.kind = WY_LENGTH_PX;
  style.top.value = y;
  style.width.kind = WY_LENGTH_PX;
  style.width.value = w;
  style.height.kind = WY_LENGTH_PX;
  style.height.value = h;
  return style;
}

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

struct MediaControls {
  float play_x = 18.0f;
  float play_y = 198.0f;
  float mute_x = 46.0f;
  float mute_y = 198.0f;
  float progress_x = 66.0f;
  float progress_y = 198.0f;
  float progress_w = 1.0f;
  float progress_h = 36.0f;
  float bar_y = 180.0f;
  float bar_h = 36.0f;
};

MediaControls ComputeControls(float width, float height) {
  MediaControls controls;
  controls.bar_h = std::min(height, std::max(20.0f, 36.0f));
  controls.bar_y = height - controls.bar_h;
  const float button = std::min(24.0f, std::max(0.0f, controls.bar_h - 8.0f));
  const float button_y = controls.bar_y + (controls.bar_h - button) * 0.5f;
  const float play_x = 6.0f;
  const float mute_x = play_x + button + 4.0f;
  const float time_width = std::min(88.0f, std::max(0.0f, width * 0.3f));
  const float time_x = width - time_width;
  controls.progress_x = mute_x + button + 8.0f;
  controls.progress_w = std::max(0.0f, time_x - 8.0f - controls.progress_x);
  controls.progress_y = controls.bar_y + controls.bar_h * 0.5f;
  controls.progress_h = controls.bar_h;
  controls.play_x = play_x + button * 0.5f;
  controls.play_y = button_y + button * 0.5f;
  controls.mute_x = mute_x + button * 0.5f;
  controls.mute_y = button_y + button * 0.5f;
  return controls;
}

int32_t WY_CALL OnMediaEvent(void* user, const wy_component_event* event) {
  auto* probe = static_cast<ProbeState*>(user);
  if (probe == nullptr || event == nullptr) {
    return WY_EVENT_CONTINUE;
  }
  switch (event->event_id) {
    case WY_COMPONENT_EVENT_MEDIA_STATE_CHANGED:
      ++probe->media_state_events;
      break;
    case WY_COMPONENT_EVENT_MEDIA_METADATA_CHANGED:
      ++probe->media_metadata_events;
      if (event->text.data != nullptr && event->text.len != 0) {
        probe->media_banner.assign(event->text.data, event->text.len);
      }
      break;
    case WY_COMPONENT_EVENT_MEDIA_BACKEND_UNAVAILABLE:
      ++probe->media_backend_unavailable_events;
      probe->media_last_backend_unavailable = event->payload.i64;
      break;
    default:
      break;
  }
  return WY_EVENT_CONTINUE;
}

int32_t WY_CALL OnPickedEvent(void* user, const wy_component_event* event) {
  auto* probe = static_cast<ProbeState*>(user);
  if (probe == nullptr || event == nullptr) {
    return WY_EVENT_CONTINUE;
  }
  if (event->event_id == WY_COMPONENT_EVENT_PICKED) {
    ++probe->picked_events;
    probe->last_picked_instance = event->payload.handle;
  }
  return WY_EVENT_CONTINUE;
}

bool CommitAndPresent(ProbeState* probe, bool present, const char* stage) {
  const wy_frame_id frame = wy_context_commit(probe->ctx, WY_COMMIT_FORCE);
  if (!ProbeCheckDetail(probe, frame != 0, "commit", stage)) {
    return false;
  }
  if (present) {
    const wy_status status = wy_context_present(probe->ctx);
    if (!ProbeCheckDetail(probe, status == WY_OK, "present", stage)) {
      return false;
    }
    ++probe->present_requests;
  }
  return true;
}

bool StepAndPresent(ProbeState* probe, double dt, bool present, const char* stage) {
  const wy_status frame_status = wy_context_frame(probe->ctx, dt);
  if (!ProbeCheckDetail(probe, frame_status == WY_OK, "frame_step", stage)) {
    return false;
  }
  if (present) {
    const wy_status status = wy_context_present(probe->ctx);
    if (!ProbeCheckDetail(probe, status == WY_OK, "present", stage)) {
      return false;
    }
    ++probe->present_requests;
  }
  return true;
}

bool InjectClick(ProbeState* probe, float x, float y, const char* name) {
  const wy_status down =
      wy_context_inject_pointer(probe->ctx, WY_EVENT_POINTER_DOWN, x, y, 1);
  const wy_status up = wy_context_inject_pointer(probe->ctx, WY_EVENT_POINTER_UP, x, y, 1);
  return ProbeCheckDetail(probe, down == WY_OK && up == WY_OK, "inject_click", name);
}

bool InjectTouchClick(ProbeState* probe, float x, float y, const char* name) {
  const wy_status down = wy_context_inject_pointer_ex(
      probe->ctx, WY_EVENT_POINTER_DOWN, x, y, 0, WY_POINTER_TYPE_TOUCH, 2, 1.0f);
  const wy_status up = wy_context_inject_pointer_ex(
      probe->ctx, WY_EVENT_POINTER_UP, x, y, 0, WY_POINTER_TYPE_TOUCH, 2, 0.0f);
  return ProbeCheckDetail(probe, down == WY_OK && up == WY_OK, "inject_touch_click", name);
}

bool InjectKey(ProbeState* probe, int32_t key, int32_t modifiers, const char* name) {
  const wy_status status = wy_context_inject_key(probe->ctx, WY_EVENT_KEY_DOWN, key, modifiers);
  return ProbeCheckDetail(probe, status == WY_OK, "inject_key", name);
}

struct GridStats {
  int total = 0;
  int green = 0;
  int clear_blue = 0;
  int red = 0;
  int blue = 0;
  int dark = 0;
};

GridStats SampleGrid(const CaptureImage& capture, const FrameScale& scale, float left, float top,
                     float width, float height, int columns, int rows) {
  GridStats stats;
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      const float fx = (static_cast<float>(column) + 0.5f) / static_cast<float>(columns);
      const float fy = (static_cast<float>(row) + 0.5f) / static_cast<float>(rows);
      const int x = scale.px(left + width * fx);
      const int y = scale.py(top + height * fy);
      const wy_color color = capture.at(x, y);
      ++stats.total;
      if (IsGreenish(color)) {
        ++stats.green;
      }
      if (IsClearBlue(color)) {
        ++stats.clear_blue;
      }
      if (IsReddish(color)) {
        ++stats.red;
      }
      if (IsBluish(color)) {
        ++stats.blue;
      }
      if (IsDark(color)) {
        ++stats.dark;
      }
    }
  }
  return stats;
}

float VideoAreaHeight(float height) {
  const float bar_h = std::min(height, std::max(20.0f, 36.0f));
  return std::max(1.0f, height - bar_h);
}

bool CaptureAndCheckFrame(ProbeState* probe, const char* tag, const char* out_dir,
                          bool expect_frame_even, bool expect_frame_odd,
                          bool expect_view3d, bool expect_dark) {
  CaptureImage capture;
  const bool captured = CaptureFrame(probe->ctx, &capture);
  if (!ProbeCheckDetail(probe, captured, "capture", tag)) {
    return false;
  }
  const FrameScale scale = CurrentScale(probe->ctx, capture);
  char detail[256];
  const wy_color view_center =
      capture.at(scale.px(probe->view3d_rect.x + probe->view3d_rect.w * 0.5f),
                 scale.py(probe->view3d_rect.y + probe->view3d_rect.h * 0.5f));
  const float video_h = VideoAreaHeight(probe->media_rect.h);
  const wy_color media_center =
      capture.at(scale.px(probe->media_rect.x + probe->media_rect.w * 0.5f),
                 scale.py(probe->media_rect.y + video_h * 0.5f));
  char view_text[32];
  char media_text[32];
  ColorText(view_center, view_text, sizeof(view_text));
  ColorText(media_center, media_text, sizeof(media_text));
  std::snprintf(detail, sizeof(detail),
                "tag=%s capture=%ux%u hash=0x%016llx view3d_center=%s media_center=%s", tag,
                capture.width, capture.height, static_cast<unsigned long long>(capture.hash()),
                view_text, media_text);
  ProbeLog(probe, "capture %s", detail);

  if (expect_view3d) {
    const GridStats view = SampleGrid(capture, scale, probe->view3d_rect.x, probe->view3d_rect.y,
                                      probe->view3d_rect.w, probe->view3d_rect.h, 16, 24);
    std::snprintf(detail, sizeof(detail), "tag=%s green=%d clear=%d total=%d center=%s", tag,
                  view.green, view.clear_blue, view.total, view_text);
    ProbeCheckDetail(probe, view.green >= 8, "view3d_rendered_surface", detail);
    ProbeCheckDetail(probe, view.clear_blue >= 8, "view3d_clear_color", detail);
    ProbeCheckDetail(probe, IsGreenish(view_center), "view3d_center_color", detail);
  }
  if (expect_frame_even || expect_frame_odd || expect_dark) {
    const GridStats video =
        SampleGrid(capture, scale, probe->media_rect.x, probe->media_rect.y, probe->media_rect.w,
                   video_h, 12, 10);
    std::snprintf(detail, sizeof(detail), "tag=%s red=%d blue=%d dark=%d total=%d center=%s", tag,
                  video.red, video.blue, video.dark, video.total, media_text);
    if (expect_frame_even) {
      ProbeCheckDetail(probe, video.red * 5 >= video.total * 3, "media_frame_even_color", detail);
      ProbeCheckDetail(probe, IsReddish(media_center), "media_center_even_color", detail);
    }
    if (expect_frame_odd) {
      ProbeCheckDetail(probe, video.blue * 5 >= video.total * 3, "media_frame_odd_color", detail);
      ProbeCheckDetail(probe, IsBluish(media_center), "media_center_odd_color", detail);
    }
    if (expect_dark) {
      ProbeCheckDetail(probe, video.dark * 5 >= video.total * 3, "media_stopped_background",
                       detail);
      ProbeCheckDetail(probe, IsDark(media_center), "media_center_dark", detail);
    }
  }
  if (out_dir != nullptr && out_dir[0] != '\0') {
    const std::string path = std::string(out_dir) + "/" + tag + ".bmp";
    if (wy_context_capture_bmp(probe->ctx, path.c_str()) == WY_OK) {
      ProbeLog(probe, "capture_bmp %s", path.c_str());
    } else {
      ProbeCheckDetail(probe, false, "capture_bmp", path.c_str());
    }
  }
  return true;
}

}  // namespace

void ProbeSetLog(ProbeState* probe, LogFn fn, void* user) {
  if (probe == nullptr) {
    return;
  }
  probe->log = fn;
  probe->log_user = user;
}

void ProbeLog(ProbeState* probe, const char* fmt, ...) {
  if (probe == nullptr || fmt == nullptr) {
    return;
  }
  char buffer[4096];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);
  if (probe->log != nullptr) {
    probe->log(probe->log_user, buffer);
  } else {
    std::printf("%s\n", buffer);
    std::fflush(stdout);
  }
}

bool ProbeCheckDetail(ProbeState* probe, bool condition, const char* name, const char* detail) {
  if (probe == nullptr) {
    return condition;
  }
  if (condition) {
    ++probe->passed;
  } else {
    ++probe->failed;
  }
  if (detail != nullptr && detail[0] != '\0') {
    ProbeLog(probe, "check %s=%s (%s)", name != nullptr ? name : "?", condition ? "PASS" : "FAIL",
             detail);
  } else {
    ProbeLog(probe, "check %s=%s", name != nullptr ? name : "?", condition ? "PASS" : "FAIL");
  }
  return condition;
}

bool ProbeCheck(ProbeState* probe, bool condition, const char* name) {
  return ProbeCheckDetail(probe, condition, name, nullptr);
}

bool ProbeSetEnv(const char* name, const char* value) {
  if (name == nullptr) {
    return false;
  }
#if defined(_WIN32)
  return _putenv_s(name, value == nullptr ? "" : value) == 0;
#else
  if (value == nullptr) {
    return unsetenv(name) == 0;
  }
  return setenv(name, value, 1) == 0;
#endif
}

bool ProbeUnsetEnv(const char* name) {
#if defined(_WIN32)
  return ProbeSetEnv(name, "");
#else
  return ProbeSetEnv(name, nullptr);
#endif
}

bool ProbeRunUnavailableCoreChecks(ProbeState* probe) {
  if (probe == nullptr || probe->ctx == nullptr) {
    return false;
  }
  const int failed_before = probe->failed;
  ProbeLog(probe, "unavailable_core: begin");
  if (!ProbeCheckDetail(probe,
                        ProbeSetEnv("WENYI_MEDIA_CORE", "wenyi_e2e_missing_media_core_plugin"),
                        "unavailable_env_override", "WENYI_MEDIA_CORE=missing")) {
    return false;
  }
  wy_style style = AbsoluteStyle(0.0f, 0.0f, 160.0f, 120.0f);
  wy_component_desc desc = wy_component_desc_zero();
  desc.type_id = WY_TYPE_MEDIA_VIEW;
  desc.parent = wy_context_root(probe->ctx);
  desc.style = &style;
  wy_component view = 0;
  const wy_status create_status = wy_component_create(probe->ctx, &desc, &view);
  if (!ProbeCheckDetail(probe, create_status == WY_OK && view != 0, "unavailable_create",
                        "type 29 missing core")) {
    ProbeUnsetEnv("WENYI_MEDIA_CORE");
    return false;
  }

  bool available = true;
  ReadBool(probe->ctx, view, WY_PROP_MEDIA_BACKEND_AVAILABLE, &available);
  ProbeCheckDetail(probe, !available, "unavailable_backend_available_false", nullptr);
  int64_t state = -1;
  ReadI64(probe->ctx, view, WY_PROP_MEDIA_STATE, &state);
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_ERROR, "unavailable_state_error", nullptr);
  const std::string error = ReadString(probe->ctx, view, WY_PROP_MEDIA_ERROR);
  ProbeCheckDetail(probe, error.find("media core") != std::string::npos, "unavailable_error_text",
                   error.c_str());
  const std::string backend_name = ReadString(probe->ctx, view, WY_PROP_MEDIA_BACKEND_NAME);
  ProbeCheckDetail(probe, backend_name.empty(), "unavailable_backend_name_empty", nullptr);

  probe->media_backend_unavailable_events = 0;
  probe->media_last_backend_unavailable = 0;
  wy_subscription subscription = 0;
  const wy_status sub_status =
      wy_component_subscribe(probe->ctx, view, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA), 0,
                             &OnMediaEvent, probe, &subscription);
  ProbeCheckDetail(probe, sub_status == WY_OK && subscription != 0, "unavailable_subscribe",
                   nullptr);
  const wy_status source_status =
      wy_component_media_set_source(probe->ctx, view, "test:video", 10);
  ProbeCheckDetail(probe, source_status == WY_OK, "unavailable_set_source_status", nullptr);
  ProbeCheckDetail(probe, probe->media_backend_unavailable_events == 1,
                   "unavailable_event_emitted", nullptr);
  ProbeCheckDetail(probe,
                   probe->media_last_backend_unavailable ==
                       static_cast<int64_t>(WY_ERR_UNSUPPORTED),
                   "unavailable_event_payload", nullptr);
  int64_t state_after = -1;
  ReadI64(probe->ctx, view, WY_PROP_MEDIA_STATE, &state_after);
  ProbeCheckDetail(probe, state_after == WY_MEDIA_STATE_ERROR, "unavailable_source_state_error",
                   nullptr);
  const std::string source_error = ReadString(probe->ctx, view, WY_PROP_MEDIA_ERROR);
  ProbeCheckDetail(probe, !source_error.empty(), "unavailable_source_error_text", nullptr);
  wy_context_clear_error(probe->ctx);
  const wy_status play_status =
      wy_component_invoke(probe->ctx, view, WY_ACTION_MEDIA_PLAY, nullptr, 0, nullptr);
  ProbeCheckDetail(probe, play_status == WY_ERR_UNSUPPORTED, "unavailable_play_unsupported",
                   nullptr);
  wy_component_media_backend backend = {};
  const wy_status backend_status = wy_component_media_get_backend(probe->ctx, view, &backend);
  ProbeCheckDetail(probe,
                   backend_status == WY_OK && backend.available == 0 &&
                       backend.state == WY_MEDIA_STATE_ERROR && backend.error.len != 0,
                   "unavailable_backend_query", nullptr);
  if (subscription != 0) {
    (void)wy_component_unsubscribe(probe->ctx, subscription);
  }
  const wy_status destroy_status = wy_component_destroy(probe->ctx, view);
  ProbeCheckDetail(probe, destroy_status == WY_OK, "unavailable_destroy", nullptr);
  ProbeUnsetEnv("WENYI_MEDIA_CORE");
  ProbeLog(probe, "unavailable_core: done failures=%d", probe->failed - failed_before);
  return probe->failed == failed_before;
}

bool ProbeBuildScene(ProbeState* probe, bool reserve_status_strip) {
  if (probe == nullptr || probe->ctx == nullptr) {
    return false;
  }
  const int failed_before = probe->failed;
  wy_context* ctx = probe->ctx;
  wy_component root = wy_context_root(ctx);

  wy_window_metrics metrics = {};
  metrics.struct_size = sizeof(metrics);
  wy_scale_info scale = {};
  scale.struct_size = sizeof(scale);
  (void)wy_context_get_scale_info(ctx, &scale);
  float width = scale.layout_width > 0 ? static_cast<float>(scale.layout_width) : 800.0f;
  float height = scale.layout_height > 0 ? static_cast<float>(scale.layout_height) : 600.0f;
  if (probe->window != nullptr && wy_window_get_metrics(probe->window, &metrics) == WY_OK &&
      metrics.logical_width > 0 && metrics.logical_height > 0) {
    width = static_cast<float>(metrics.logical_width);
    height = static_cast<float>(metrics.logical_height);
  }

  const float margin = width >= 640.0f ? 16.0f : 12.0f;
  wy_rect view_rect = {};
  wy_rect media_rect = {};
  wy_rect status_rect = {};
  if (width >= 640.0f) {
    const float content_w = width - 3.0f * margin;
    const float view_w = content_w * 0.46f;
    const float view_h = height - 2.0f * margin;
    view_rect = wy_rect{margin, margin, view_w, view_h};
    const float media_x = margin + view_w + margin;
    media_rect = wy_rect{media_x, margin, width - margin - media_x,
                         std::min(240.0f, height - 2.0f * margin)};
  } else {
    // Mobile windows can carry an implicit top/bottom safe-area content inset
    // (status bar/cutout). Reserve enough bottom room for the status strip so
    // the probe layout remains fully visible after the inset is applied.
    const float bottom_reserve = 64.0f;
    const float status_y = height - bottom_reserve - 28.0f;
    const float content_bottom = status_y - margin;
    const float total = content_bottom - margin;
    const float media_h = std::min(240.0f, std::max(140.0f, total * 0.30f));
    const float view_h = total - margin - media_h;
    view_rect = wy_rect{margin, margin, width - 2.0f * margin, view_h};
    media_rect = wy_rect{margin, margin + view_h + margin, width - 2.0f * margin, media_h};
    status_rect = wy_rect{margin, status_y, width - 2.0f * margin, 28.0f};
  }
  probe->view3d_rect = view_rect;
  probe->media_rect = media_rect;
  probe->status_rect = status_rect;
  ProbeLog(probe, "layout viewport=%.2fx%.2f view3d=[%.2f,%.2f,%.2f,%.2f] "
                  "media=[%.2f,%.2f,%.2f,%.2f]",
           static_cast<double>(width), static_cast<double>(height),
           static_cast<double>(view_rect.x), static_cast<double>(view_rect.y),
           static_cast<double>(view_rect.w), static_cast<double>(view_rect.h),
           static_cast<double>(media_rect.x), static_cast<double>(media_rect.y),
           static_cast<double>(media_rect.w), static_cast<double>(media_rect.h));

  wy_style root_style = {};
  wy_style_init(&root_style);
  root_style.width.kind = WY_LENGTH_PERCENT;
  root_style.width.value = 100.0f;
  root_style.height.kind = WY_LENGTH_PERCENT;
  root_style.height.value = 100.0f;
  root_style.background = wy_color{24, 26, 34, 255};
  (void)wy_node_set_style(ctx, root, &root_style);

  wy_style view_style = AbsoluteStyle(view_rect.x, view_rect.y, view_rect.w, view_rect.h);
  wy_component_desc view_desc = wy_component_desc_zero();
  view_desc.type_id = WY_TYPE_VIEW3D;
  view_desc.parent = root;
  view_desc.style = &view_style;
  const wy_status view_status = wy_component_create(ctx, &view_desc, &probe->view3d);
  if (!ProbeCheckDetail(probe, view_status == WY_OK && probe->view3d != 0, "scene_create_view3d",
                        nullptr)) {
    return false;
  }

  std::vector<wy_vertex> vertices;
  std::vector<uint32_t> indices;
  wy_mesh_desc mesh_desc = {};
  MakeCubeMesh(&mesh_desc, &vertices, &indices);
  ProbeCheckDetail(probe, wy3d_mesh_create(ctx, &mesh_desc, &probe->mesh) == WY_OK &&
                              probe->mesh != 0,
                   "scene_create_mesh", nullptr);

  wy_material_desc material_desc = {};
  wy3d_material_desc_init(&material_desc);
  material_desc.model = WY_MATERIAL_UNLIT;
  material_desc.base_color = KViewGreen();
  material_desc.cull_backfaces = 0;
  ProbeCheckDetail(probe, wy3d_material_create(ctx, &material_desc, &probe->material) == WY_OK &&
                              probe->material != 0,
                   "scene_create_material", nullptr);

  wy_instance_desc instance_desc = {};
  wy3d_instance_desc_init(&instance_desc);
  instance_desc.mesh = probe->mesh;
  instance_desc.material = probe->material;
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      instance_desc.transform[column * 4 + row] = MatrixElement(28.0f, -18.0f, column, row);
    }
  }
  ProbeCheckDetail(probe, wy3d_instance_create(ctx, &instance_desc, &probe->instance) == WY_OK &&
                              probe->instance != 0,
                   "scene_create_instance", nullptr);
  if (probe->view3d == 0 || probe->instance == 0) {
    return false;
  }
  ProbeCheckDetail(probe,
                   wy_component_view3d_add_instance(ctx, probe->view3d, probe->instance) == WY_OK,
                   "scene_view3d_add_instance", nullptr);
  wy_camera camera = {};
  wy3d_camera_init(&camera);
  (void)wy_component_view3d_set_camera(ctx, probe->view3d, &camera);
  (void)wy_component_set_color(ctx, probe->view3d, WY_PROP_VIEW3D_CLEAR_COLOR, KViewClear());
  ProbeCheckDetail(probe,
                   wy_component_subscribe(ctx, probe->view3d,
                                          WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_3D),
                                          WY_COMPONENT_EVENT_PICKED, &OnPickedEvent, probe,
                                          &probe->picked_subscription) == WY_OK &&
                       probe->picked_subscription != 0,
                   "scene_subscribe_picked", nullptr);

  wy_style media_style = AbsoluteStyle(media_rect.x, media_rect.y, media_rect.w, media_rect.h);
  wy_component_desc media_desc = wy_component_desc_zero();
  media_desc.type_id = WY_TYPE_MEDIA_VIEW;
  media_desc.parent = root;
  media_desc.style = &media_style;
  const wy_status media_status = wy_component_create(ctx, &media_desc, &probe->media);
  if (!ProbeCheckDetail(probe, media_status == WY_OK && probe->media != 0, "scene_create_media",
                        nullptr)) {
    return false;
  }
  probe->media_state_events = 0;
  probe->media_metadata_events = 0;
  probe->media_backend_unavailable_events = 0;
  probe->media_last_backend_unavailable = 0;
  probe->media_banner.clear();
  probe->picked_events = 0;
  probe->last_picked_instance = 0;
  ProbeCheckDetail(probe,
                   wy_component_subscribe(ctx, probe->media, WY_EVENT_CLASS_MASK(WY_EVENT_CLASS_MEDIA),
                                          0, &OnMediaEvent, probe, &probe->media_subscription) ==
                           WY_OK &&
                       probe->media_subscription != 0,
                   "scene_subscribe_media", nullptr);
  bool available = false;
  ReadBool(ctx, probe->media, WY_PROP_MEDIA_BACKEND_AVAILABLE, &available);
  const std::string backend_name = ReadString(ctx, probe->media, WY_PROP_MEDIA_BACKEND_NAME);
  char backend_detail[128];
  std::snprintf(backend_detail, sizeof(backend_detail), "available=%d name=%s",
                available ? 1 : 0, backend_name.c_str());
  ProbeCheckDetail(probe, available, "scene_media_backend_available", backend_detail);
  ProbeCheckDetail(probe, backend_name == "wenyi-media-test-core", "scene_media_backend_name",
                   backend_detail);
  const wy_status source_status =
      wy_component_media_set_source(ctx, probe->media, "test:video", 10);
  ProbeCheckDetail(probe, source_status == WY_OK, "scene_media_set_source", nullptr);
  int64_t state = -1;
  int64_t duration = 0;
  int64_t video_w = 0;
  int64_t video_h = 0;
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_DURATION_MS, &duration);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_VIDEO_WIDTH, &video_w);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_VIDEO_HEIGHT, &video_h);
  const std::string title = ReadString(ctx, probe->media, WY_PROP_MEDIA_TITLE);
  char media_detail[160];
  std::snprintf(media_detail, sizeof(media_detail), "state=%lld duration=%lld video=%lldx%lld title=%s",
                static_cast<long long>(state), static_cast<long long>(duration),
                static_cast<long long>(video_w), static_cast<long long>(video_h), title.c_str());
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_PAUSED, "scene_media_paused", media_detail);
  ProbeCheckDetail(probe, duration == 4000, "scene_media_duration", media_detail);
  ProbeCheckDetail(probe, video_w == 64 && video_h == 48, "scene_media_video_size", media_detail);
  ProbeCheckDetail(probe, title == "Test Clip", "scene_media_title", media_detail);
  ProbeCheckDetail(probe, probe->media_state_events >= 1, "scene_media_state_event", media_detail);
  ProbeCheckDetail(probe, probe->media_metadata_events >= 1 &&
                              probe->media_banner == "Test Clip",
                   "scene_media_metadata_event", probe->media_banner.c_str());

  if (reserve_status_strip) {
    wy_text_style text_style = {};
    wy_text_style_init(&text_style);
    text_style.size = 14.0f;
    text_style.color = wy_color{230, 232, 238, 255};
    const char initial[] = "pointer 0  key 0  text 0";
    probe->status_text = wy_text_create(ctx, root, initial,
                                        static_cast<uint32_t>(sizeof(initial) - 1), &text_style);
    if (probe->status_text != 0) {
      wy_style status_style =
          AbsoluteStyle(status_rect.x, status_rect.y, status_rect.w, status_rect.h);
      (void)wy_node_set_style(ctx, probe->status_text, &status_style);
    }
    ProbeCheckDetail(probe, probe->status_text != 0, "scene_status_text", nullptr);
  }

  wy_present_stats present = {};
  wy_present_stats_init(&present);
  if (wy_context_get_present_stats(ctx, &present) == WY_OK) {
    probe->present_frames_before = present.present_frames;
    probe->present_readbacks_before = present.present_readbacks;
    probe->software_presents_before = present.software_presents;
  }
  probe->present_requests = 0;
  ProbeLog(probe, "scene built view3d=%llu media=%llu instance=%llu",
           static_cast<unsigned long long>(probe->view3d),
           static_cast<unsigned long long>(probe->media),
           static_cast<unsigned long long>(probe->instance));
  return probe->failed == failed_before;
}

bool ProbeRunSceneChecks(ProbeState* probe, bool present, const char* out_dir,
                         bool log_full_tree) {
  if (probe == nullptr || probe->ctx == nullptr || probe->view3d == 0 || probe->media == 0) {
    return false;
  }
  wy_context* ctx = probe->ctx;
  const int failed_before = probe->failed;

  if (!CommitAndPresent(probe, present, "initial_scene")) {
    return false;
  }
  const wy_rect view_layout = wy_node_get_layout(ctx, probe->view3d);
  const wy_rect media_layout = wy_node_get_layout(ctx, probe->media);
  ProbeCheckDetail(probe, view_layout.w > 10.0f && view_layout.h > 10.0f, "view3d_layout_valid",
                   nullptr);
  ProbeCheckDetail(probe, media_layout.w > 10.0f && media_layout.h > 10.0f, "media_layout_valid",
                   nullptr);
  probe->view3d_rect = view_layout;
  probe->media_rect = media_layout;
  if (!CaptureAndCheckFrame(probe, "initial_even", out_dir, true, false, true, false)) {
    return false;
  }

  wy_component_view3d_pick pick = {};
  const wy_status pick_status = wy_component_view3d_pick_at(
      ctx, probe->view3d, view_layout.w * 0.5f, view_layout.h * 0.5f, &pick);
  char pick_detail[200];
  std::snprintf(pick_detail, sizeof(pick_detail),
                "status=%d flags=0x%x instance=%llu index=%llu depth=%.3f distance=%.3f",
                static_cast<int>(pick_status), pick.flags,
                static_cast<unsigned long long>(pick.instance),
                static_cast<unsigned long long>(pick.instance_index),
                static_cast<double>(pick.depth), static_cast<double>(pick.distance));
  ProbeCheckDetail(probe,
                   pick_status == WY_OK && (pick.flags & WY_COMPONENT_VIEW3D_PICK_HIT) != 0 &&
                       pick.instance == probe->instance && pick.instance_index == 0 &&
                       pick.depth >= 0.0f && pick.depth <= 1.0f && pick.distance > 0.5f,
                   "view3d_pick_query", pick_detail);

  uint64_t caps = 0;
  ProbeCheckDetail(probe, wy_component_view3d_get_caps(ctx, probe->view3d, &caps) == WY_OK &&
                              (caps & WY_VIEW3D_CAP_VIEW3D_COMPONENT) != 0 &&
                              (caps & WY_VIEW3D_CAP_RAY_PICK) != 0,
                   "view3d_caps", nullptr);

  const int picked_before = probe->picked_events;
  const float view_center_x = view_layout.x + view_layout.w * 0.5f;
  const float view_center_y = view_layout.y + view_layout.h * 0.5f;
  const wy_status down_status =
      wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_DOWN, view_center_x, view_center_y, 0,
                                   WY_POINTER_TYPE_TOUCH, 2, 1.0f);
  const wy_status up_status =
      wy_context_inject_pointer_ex(ctx, WY_EVENT_POINTER_UP, view_center_x, view_center_y, 0,
                                   WY_POINTER_TYPE_TOUCH, 2, 0.0f);
  ProbeCheckDetail(probe, down_status == WY_OK && up_status == WY_OK,
                   "view3d_pointer_inject", "touch primary pointer");
  ProbeCheckDetail(probe, probe->picked_events == picked_before + 1, "view3d_pointer_picked",
                   "event through normal input path");
  ProbeCheckDetail(probe, probe->last_picked_instance == probe->instance,
                   "view3d_pointer_picked_instance", nullptr);
  bool view_focused = false;
  ReadBool(ctx, probe->view3d, WY_PROP_FOCUSED, &view_focused);
  ProbeCheckDetail(probe, view_focused, "view3d_pointer_focus", nullptr);

  ProbeCheckDetail(probe, wy_component_media_play(ctx, probe->media) == WY_OK, "media_play_action",
                   nullptr);
  int64_t state = -1;
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_PLAYING, "media_playing_state", nullptr);
  if (!StepAndPresent(probe, 0.1, present, "media_play_step")) {
    return false;
  }
  int64_t position = -1;
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_POSITION_MS, &position);
  char pos_detail[96];
  std::snprintf(pos_detail, sizeof(pos_detail), "position=%lld", static_cast<long long>(position));
  ProbeCheckDetail(probe, position == 100, "media_play_position_100", pos_detail);
  CaptureAndCheckFrame(probe, "playing_odd", out_dir, false, true, true, false);

  ProbeCheckDetail(probe, wy_component_media_pause(ctx, probe->media) == WY_OK, "media_pause",
                   nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_PAUSED, "media_paused_state", nullptr);
  if (!StepAndPresent(probe, 0.2, present, "media_pause_step")) {
    return false;
  }
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_POSITION_MS, &position);
  std::snprintf(pos_detail, sizeof(pos_detail), "position=%lld", static_cast<long long>(position));
  ProbeCheckDetail(probe, position == 100, "media_pause_holds_position", pos_detail);

  ProbeCheckDetail(probe, wy_component_media_seek(ctx, probe->media, 1500) == WY_OK,
                   "media_seek_1500", nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_POSITION_MS, &position);
  ProbeCheckDetail(probe, position == 1500, "media_seek_position", nullptr);
  ProbeCheckDetail(probe, wy_component_media_seek_relative(ctx, probe->media, -500) == WY_OK,
                   "media_seek_relative", nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_POSITION_MS, &position);
  ProbeCheckDetail(probe, position == 1000, "media_seek_relative_position", nullptr);
  int64_t queried_state = -1;
  int64_t queried_position = -1;
  int64_t queried_duration = -1;
  ProbeCheckDetail(probe,
                   wy_component_media_get_state(ctx, probe->media, &queried_state) == WY_OK &&
                       queried_state == WY_MEDIA_STATE_PAUSED &&
                       wy_component_media_get_position(ctx, probe->media, &queried_position) ==
                           WY_OK &&
                       queried_position == 1000 &&
                       wy_component_media_get_duration(ctx, probe->media, &queried_duration) ==
                           WY_OK &&
                       queried_duration == 4000,
                   "media_queries", nullptr);
  wy_component_media_backend backend = {};
  const wy_status backend_status = wy_component_media_get_backend(ctx, probe->media, &backend);
  const std::string backend_name = StrToString(backend.backend_name);
  char backend_detail[200];
  std::snprintf(backend_detail, sizeof(backend_detail),
                "available=%u state=%u duration=%lld video=%ux%u audio=%u title=%s backend=%s",
                backend.available, backend.state, static_cast<long long>(backend.duration_ms),
                backend.video_width, backend.video_height, backend.has_audio,
                "Test Clip", backend_name.c_str());
  ProbeCheckDetail(probe,
                   backend_status == WY_OK && backend.available == 1 &&
                       backend.state == WY_MEDIA_STATE_PAUSED && backend.duration_ms == 4000 &&
                       backend.video_width == 64 && backend.video_height == 48 &&
                       backend.has_video == 1 && backend_name == "wenyi-media-test-core" &&
                       backend.error.len == 0,
                   "media_backend_snapshot", backend_detail);

  if (!CommitAndPresent(probe, present, "controls_ready")) {
    return false;
  }
  const wy_rect live_media = wy_node_get_layout(ctx, probe->media);
  const MediaControls controls = ComputeControls(live_media.w, live_media.h);
  const float play_x = live_media.x + controls.play_x;
  const float play_y = live_media.y + controls.play_y;
  const float mute_x = live_media.x + controls.mute_x;
  const float mute_y = live_media.y + controls.mute_y;
  ProbeCheckDetail(probe, InjectTouchClick(probe, play_x, play_y, "play_control_touch"),
                   "media_click_play_touch", nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_PLAYING, "media_play_control_starts", nullptr);
  ProbeCheckDetail(probe, InjectClick(probe, play_x, play_y, "play_control_second"),
                   "media_click_play_again", nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_PAUSED, "media_play_control_pauses", nullptr);
  ProbeCheckDetail(probe, InjectClick(probe, mute_x, mute_y, "mute_control"), "media_click_mute",
                   nullptr);
  bool muted = false;
  ReadBool(ctx, probe->media, WY_PROP_MEDIA_MUTED, &muted);
  ProbeCheckDetail(probe, muted, "media_mute_control_toggles_on", nullptr);
  ProbeCheckDetail(probe, InjectClick(probe, mute_x, mute_y, "mute_control_second"),
                   "media_click_mute_again", nullptr);
  ReadBool(ctx, probe->media, WY_PROP_MEDIA_MUTED, &muted);
  ProbeCheckDetail(probe, !muted, "media_mute_control_toggles_off", nullptr);
  const float track_x = live_media.x + controls.progress_x + controls.progress_w * 0.75f;
  const float track_y = live_media.y + controls.progress_y;
  const wy_status track_down =
      wy_context_inject_pointer(ctx, WY_EVENT_POINTER_DOWN, track_x, track_y, 1);
  const wy_status track_up =
      wy_context_inject_pointer(ctx, WY_EVENT_POINTER_UP, track_x, track_y, 1);
  ProbeCheckDetail(probe, track_down == WY_OK && track_up == WY_OK, "media_track_inject", nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_POSITION_MS, &position);
  std::snprintf(pos_detail, sizeof(pos_detail), "position=%lld expected=3000",
                static_cast<long long>(position));
  ProbeCheckDetail(probe, std::llabs(position - 3000) <= 25, "media_progress_seek", pos_detail);

  ProbeCheckDetail(probe,
                   wy_component_invoke(ctx, probe->media, WY_ACTION_FOCUS, nullptr, 0, nullptr) ==
                       WY_OK,
                   "media_focus_action", nullptr);
  bool media_focused = false;
  ReadBool(ctx, probe->media, WY_PROP_FOCUSED, &media_focused);
  ProbeCheckDetail(probe, media_focused, "media_focused_prop", nullptr);
  ProbeCheckDetail(probe, InjectKey(probe, WY_KEY_SPACE, 0, "space_play"), "media_key_space",
                   nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_PLAYING, "media_key_space_plays", nullptr);
  ProbeCheckDetail(probe, InjectKey(probe, WY_KEY_SPACE, 0, "space_pause"), "media_key_space_again",
                   nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_PAUSED, "media_key_space_pauses", nullptr);
  const bool muted_before_key = muted;
  ProbeCheckDetail(probe, InjectKey(probe, 'm', 0, "mute_key"), "media_key_m", nullptr);
  ReadBool(ctx, probe->media, WY_PROP_MEDIA_MUTED, &muted);
  ProbeCheckDetail(probe, muted == !muted_before_key, "media_key_mute_toggles", nullptr);
  if (muted) {
    (void)wy_component_invoke(ctx, probe->media, WY_ACTION_MEDIA_MUTE, nullptr, 0, nullptr);
  }

  ProbeCheckDetail(probe, wy_component_media_stop(ctx, probe->media) == WY_OK, "media_stop_action",
                   nullptr);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_POSITION_MS, &position);
  ProbeCheckDetail(probe, state == WY_MEDIA_STATE_STOPPED && position == 0, "media_stopped_state",
                   nullptr);
  if (!CommitAndPresent(probe, present, "media_stopped")) {
    return false;
  }
  CaptureAndCheckFrame(probe, "stopped", out_dir, false, false, true, true);

  // Leave the scene on a visible odd video frame for the interactive shell.
  ProbeCheckDetail(probe, wy_component_media_set_source(ctx, probe->media, "test:video", 10) == WY_OK,
                   "media_final_set_source", nullptr);
  ProbeCheckDetail(probe, wy_component_media_play(ctx, probe->media) == WY_OK,
                   "media_final_play", nullptr);
  if (!StepAndPresent(probe, 0.1, present, "media_final_step")) {
    return false;
  }
  ProbeCheckDetail(probe, wy_component_media_pause(ctx, probe->media) == WY_OK,
                   "media_final_pause", nullptr);
  if (!CommitAndPresent(probe, present, "media_final_frame")) {
    return false;
  }
  CaptureAndCheckFrame(probe, "final", out_dir, false, true, true, false);
  ReadI64(ctx, probe->media, WY_PROP_MEDIA_STATE, &state);
  probe->media_last_state = state;

  wy_buffer* tree = nullptr;
  const wy_status tree_status = wy_context_dump_tree(ctx, &tree);
  std::string tree_text;
  if (tree_status == WY_OK && tree != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(tree, &size);
    if (data != nullptr && size > 0) {
      tree_text.assign(data, size);
    }
    wy_buffer_release(tree);
  }
  const bool tree_has_view3d = tree_text.find("\"kind\":\"view3d\"") != std::string::npos;
  const bool tree_has_instances = tree_text.find("\"view3d_instances\":1") != std::string::npos;
  char tree_detail[128];
  std::snprintf(tree_detail, sizeof(tree_detail), "bytes=%zu view3d=%d instances_1=%d",
                tree_text.size(), tree_has_view3d ? 1 : 0, tree_has_instances ? 1 : 0);
  ProbeCheckDetail(probe, tree_status == WY_OK && tree_has_view3d && tree_has_instances &&
                              tree_text.size() > 200,
                   "tree_dump", tree_detail);
  if (!tree_text.empty()) {
    if (out_dir != nullptr && out_dir[0] != '\0') {
      const std::string path = std::string(out_dir) + "/tree.json";
      FILE* file = std::fopen(path.c_str(), "wb");
      if (file != nullptr) {
        std::fwrite(tree_text.data(), 1, tree_text.size(), file);
        std::fclose(file);
        ProbeLog(probe, "tree_file %s bytes=%zu", path.c_str(), tree_text.size());
      } else {
        ProbeCheckDetail(probe, false, "tree_file", path.c_str());
      }
    }
    if (log_full_tree) {
      const size_t chunk = 3000;
      const size_t parts = std::max<size_t>(1, (tree_text.size() + chunk - 1) / chunk);
      for (size_t index = 0; index < parts; ++index) {
        const size_t offset = index * chunk;
        const size_t length = std::min(chunk, tree_text.size() - offset);
        ProbeLog(probe, "tree[%zu/%zu]=%.*s", index + 1, parts, static_cast<int>(length),
                 tree_text.data() + offset);
      }
    }
  }

  wy_info info = {};
  info.struct_size = sizeof(info);
  const bool info_ok = wy_context_get_info(ctx, &info) == WY_OK;
  wy_present_stats present_stats = {};
  wy_present_stats_init(&present_stats);
  const bool present_ok = wy_context_get_present_stats(ctx, &present_stats) == WY_OK;
  wy_window_metrics metrics = {};
  metrics.struct_size = sizeof(metrics);
  const bool metrics_ok =
      probe->window != nullptr && wy_window_get_metrics(probe->window, &metrics) == WY_OK;
  const uint32_t present_delta =
      present_stats.present_frames >= probe->present_frames_before
          ? present_stats.present_frames - probe->present_frames_before
          : 0u;
  const uint32_t software_delta =
      present_stats.software_presents >= probe->software_presents_before
          ? present_stats.software_presents - probe->software_presents_before
          : 0u;
  const uint32_t readbacks_delta =
      present_stats.present_readbacks >= probe->present_readbacks_before
          ? present_stats.present_readbacks - probe->present_readbacks_before
          : 0u;
  const char* platform = info_ok && info.platform_id != nullptr ? info.platform_id : "?";
  const char* backend_id = info_ok && info.backend_id != nullptr ? info.backend_id : "?";
  const char* driver = info_ok && info.driver != nullptr ? info.driver : "?";
  ProbeLog(probe,
           "stats platform=%s backend=%s driver=%s renderer=%d pixel=%dx%d logical=%dx%d "
           "scale=%.2f presents=%u requested=%u software_presents=%u readbacks=%u "
           "passed=%d failed=%d",
           platform, backend_id, driver, info_ok ? static_cast<int>(info.renderer) : -1,
           metrics_ok ? metrics.pixel_width : (info_ok ? info.pixel_width : 0),
           metrics_ok ? metrics.pixel_height : (info_ok ? info.pixel_height : 0),
           metrics_ok ? metrics.logical_width : 0, metrics_ok ? metrics.logical_height : 0,
           metrics_ok ? static_cast<double>(metrics.display_scale) : 0.0, present_delta,
           probe->present_requests, software_delta, readbacks_delta, probe->passed, probe->failed);
  if (out_dir != nullptr && out_dir[0] != '\0') {
    const std::string path = std::string(out_dir) + "/stats.json";
    FILE* file = std::fopen(path.c_str(), "wb");
    if (file != nullptr) {
      std::fprintf(
          file,
          "{\"platform\":\"%s\",\"backend\":\"%s\",\"driver\":\"%s\",\"renderer\":%d,"
          "\"pixel_width\":%d,\"pixel_height\":%d,\"logical_width\":%d,\"logical_height\":%d,"
          "\"scale\":%.3f,\"present_frames\":%u,\"present_requests\":%u,"
          "\"software_presents\":%u,\"present_readbacks\":%u,\"passed\":%d,\"failed\":%d}\n",
          platform, backend_id, driver, info_ok ? static_cast<int>(info.renderer) : -1,
          info_ok ? info.pixel_width : 0, info_ok ? info.pixel_height : 0,
          metrics_ok ? metrics.logical_width : 0, metrics_ok ? metrics.logical_height : 0,
          metrics_ok ? static_cast<double>(metrics.display_scale) : 0.0, present_delta,
          probe->present_requests, software_delta, readbacks_delta, probe->passed, probe->failed);
      std::fclose(file);
      ProbeLog(probe, "stats_file %s", path.c_str());
    }
  }
  ProbeCheckDetail(probe, info_ok && info.platform_id != nullptr && info.backend_id != nullptr &&
                              info.platform_id[0] != '\0' && info.backend_id[0] != '\0',
                   "stats_info", nullptr);
  if (present) {
    ProbeCheckDetail(probe, present_ok && present_delta >= probe->present_requests &&
                                  present_delta >= 1,
                     "stats_presents", nullptr);
    ProbeCheckDetail(probe, readbacks_delta == 0, "stats_no_present_readback", nullptr);
  } else {
    ProbeCheckDetail(probe, !metrics_ok, "stats_headless_no_window", nullptr);
  }

  ProbeLogInputHints(probe);
  ProbeLog(probe, "scene_checks: failures=%d passed=%d", probe->failed - failed_before,
           probe->passed);
  return probe->failed == failed_before;
}

bool ProbeCaptureBmp(ProbeState* probe, const char* tag, const char* out_dir) {
  if (probe == nullptr || probe->ctx == nullptr || tag == nullptr || out_dir == nullptr) {
    return false;
  }
  const std::string path = std::string(out_dir) + "/" + tag + ".bmp";
  const wy_status status = wy_context_capture_bmp(probe->ctx, path.c_str());
  return ProbeCheckDetail(probe, status == WY_OK, "capture_bmp_file", path.c_str());
}

void ProbeLogInputHints(ProbeState* probe) {
  if (probe == nullptr || probe->ctx == nullptr || probe->window == nullptr) {
    return;
  }
  wy_window_metrics metrics = {};
  metrics.struct_size = sizeof(metrics);
  if (wy_window_get_metrics(probe->window, &metrics) != WY_OK || metrics.logical_width <= 0 ||
      metrics.logical_height <= 0) {
    return;
  }
  const float scale_x =
      static_cast<float>(metrics.pixel_width) / static_cast<float>(metrics.logical_width);
  const float scale_y =
      static_cast<float>(metrics.pixel_height) / static_cast<float>(metrics.logical_height);
  const wy_rect view = wy_node_get_layout(probe->ctx, probe->view3d);
  const wy_rect media = wy_node_get_layout(probe->ctx, probe->media);
  const MediaControls controls = ComputeControls(media.w, media.h);
  const float play_x = (media.x + controls.play_x) * scale_x;
  const float play_y = (media.y + controls.play_y) * scale_y;
  const float mute_x = (media.x + controls.mute_x) * scale_x;
  const float mute_y = (media.y + controls.mute_y) * scale_y;
  const float view_x = (view.x + view.w * 0.5f) * scale_x;
  const float view_y = (view.y + view.h * 0.5f) * scale_y;
  ProbeLog(probe,
           "input_hint pixel_scale=%.3fx%.3f view3d_center=%.0f,%.0f play=%.0f,%.0f mute=%.0f,%.0f "
           "media_rect_px=[%.0f,%.0f,%.0f,%.0f]",
           static_cast<double>(scale_x), static_cast<double>(scale_y),
           static_cast<double>(view_x), static_cast<double>(view_y),
           static_cast<double>(play_x), static_cast<double>(play_y),
           static_cast<double>(mute_x), static_cast<double>(mute_y),
           static_cast<double>(media.x * scale_x), static_cast<double>(media.y * scale_y),
           static_cast<double>(media.w * scale_x), static_cast<double>(media.h * scale_y));
}

void ProbeDestroyScene(ProbeState* probe) {
  if (probe == nullptr) {
    return;
  }
  wy_context* ctx = probe->ctx;
  if (ctx != nullptr) {
    if (probe->media_subscription != 0) {
      (void)wy_component_unsubscribe(ctx, probe->media_subscription);
      probe->media_subscription = 0;
    }
    if (probe->picked_subscription != 0) {
      (void)wy_component_unsubscribe(ctx, probe->picked_subscription);
      probe->picked_subscription = 0;
    }
    if (probe->media != 0) {
      (void)wy_component_destroy(ctx, probe->media);
      probe->media = 0;
    }
    if (probe->status_text != 0) {
      (void)wy_component_destroy(ctx, probe->status_text);
      probe->status_text = 0;
    }
    if (probe->view3d != 0) {
      (void)wy_component_destroy(ctx, probe->view3d);
      probe->view3d = 0;
    }
    if (probe->instance != 0) {
      (void)wy3d_instance_destroy(ctx, probe->instance);
      probe->instance = 0;
    }
    if (probe->material != 0) {
      (void)wy3d_material_destroy(ctx, probe->material);
      probe->material = 0;
    }
    if (probe->mesh != 0) {
      (void)wy3d_mesh_destroy(ctx, probe->mesh);
      probe->mesh = 0;
    }
  }
  probe->ctx = nullptr;
  probe->window = nullptr;
}

}  // namespace wenyi_e2e
