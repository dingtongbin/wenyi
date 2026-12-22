// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

#include "wenyi/wenyi.h"

namespace {

struct Matrix {
  std::string requested_driver;
  std::string context_driver;
  std::string sdr = "not-run";
  std::string hlg = "not-run";
  std::string p3 = "not-run";
  std::string hdr10 = "not-run";
  int sdr_surface_status = 0;
  int p3_surface_status = 0;
  int hdr10_surface_status = 0;
  bool p3_capability = false;
  bool hdr10_capability = false;
};

wy_context* CreateContext(int32_t color_space, const char* driver) {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 200;
  config.headless = 1;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 0;
  config.output_color_space = color_space;
  config.gpu_driver = driver;
  wy_context* ctx = nullptr;
  return wy_context_create_ex(&config, &ctx) == WY_OK ? ctx : nullptr;
}

wy_surface* CreateSurface(wy_context* ctx, SDL_Window* window, wy_status* status) {
  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = 320;
  desc.height = 200;
  wy_surface* surface = nullptr;
  *status = wy_surface_create_ex(ctx, &desc, &surface);
  return surface;
}

void Populate(wy_context* ctx) {
  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.background = wy_color{10, 20, 40, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);
  wy_style box_style = {};
  wy_style_init(&box_style, sizeof(box_style));
  box_style.position = WY_POSITION_ABSOLUTE;
  box_style.left.kind = WY_LENGTH_PX;
  box_style.left.value = 32.0f;
  box_style.top.kind = WY_LENGTH_PX;
  box_style.top.value = 32.0f;
  box_style.width.kind = WY_LENGTH_PX;
  box_style.width.value = 120.0f;
  box_style.height.kind = WY_LENGTH_PX;
  box_style.height.value = 64.0f;
  box_style.background = wy_color{220, 60, 40, 255};
  wy_box_create(ctx, wy_context_root(ctx), &box_style);
}

bool HasHdr10(const wy_info& info) { return (info.capabilities & WY_RENDER_CAP_HDR10) != 0; }

void RecordDriver(wy_context* ctx, Matrix* matrix) {
  wy_info info = {};
  if (wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK && info.driver != nullptr) {
    matrix->context_driver = info.driver;
  }
}

bool CheckSdr(SDL_Window* window, const char* driver, Matrix* matrix) {
  wy_context* ctx = CreateContext(WY_OUTPUT_COLOR_SPACE_SDR_SRGB, driver);
  if (ctx == nullptr) {
    std::fprintf(stderr, "sdr context create failed\n");
    return false;
  }
  RecordDriver(ctx, matrix);
  Populate(ctx);
  wy_status status = WY_OK;
  wy_surface* surface = CreateSurface(ctx, window, &status);
  RecordDriver(ctx, matrix);
  matrix->sdr_surface_status = static_cast<int>(status);
  if (status != WY_OK || surface == nullptr) {
    std::fprintf(stderr, "sdr surface failed: status=%d error=%s\n", static_cast<int>(status),
                 wy_context_last_error(ctx));
  }
  bool ok = status == WY_OK && surface != nullptr;
  wy_info info = {};
  ok = ok && wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK;
  if (info.output_color_space != WY_OUTPUT_COLOR_SPACE_SDR_SRGB || info.hdr != 0) {
    std::fprintf(stderr, "sdr info mismatch: color=%d hdr=%u\n",
                 static_cast<int>(info.output_color_space), static_cast<unsigned>(info.hdr));
  }
  ok = ok && info.output_color_space == WY_OUTPUT_COLOR_SPACE_SDR_SRGB && info.hdr == 0;
  if (HasHdr10(info)) {
    std::fprintf(stderr, "sdr info advertises HDR10 capability\n");
  }
  ok = ok && !HasHdr10(info);
  if (surface != nullptr) {
    const wy_status present = wy_present(ctx, surface);
    if (present != WY_OK) {
      std::fprintf(stderr, "sdr present failed: status=%d error=%s\n", static_cast<int>(present),
                   wy_context_last_error(ctx));
    }
    ok = ok && present == WY_OK;
    wy_surface_destroy(surface);
  }
  wy_info detached = {};
  ok = ok && wy_context_get_info(ctx, &detached, sizeof(detached)) == WY_OK;
  ok = ok && detached.hdr == 0 && detached.output_color_space == WY_OUTPUT_COLOR_SPACE_SDR_SRGB &&
       !HasHdr10(detached);
  matrix->sdr = ok ? "pass" : "fail";
  wy_context_destroy(ctx);
  return ok;
}

bool CheckUnsupportedHlg(SDL_Window* window, const char* driver, Matrix* matrix) {
  wy_context* ctx = CreateContext(WY_OUTPUT_COLOR_SPACE_HDR10_HLG, driver);
  if (ctx == nullptr) {
    return false;
  }
  wy_status status = WY_OK;
  wy_surface* surface = CreateSurface(ctx, window, &status);
  RecordDriver(ctx, matrix);
  wy_info info = {};
  const bool info_ok = wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK;
  const bool ok = status == WY_ERR_UNSUPPORTED && surface == nullptr && info_ok && info.hdr == 0 &&
                  !HasHdr10(info);
  matrix->hlg = ok ? "unsupported" : "fail";
  wy_context_destroy(ctx);
  return ok;
}

bool CheckDisplayP3(SDL_Window* window, const char* driver, Matrix* matrix) {
  wy_context* ctx = CreateContext(WY_OUTPUT_COLOR_SPACE_DISPLAY_P3, driver);
  if (ctx == nullptr) {
    return false;
  }
  Populate(ctx);
  wy_status status = WY_OK;
  wy_surface* surface = CreateSurface(ctx, window, &status);
  RecordDriver(ctx, matrix);
  matrix->p3_surface_status = static_cast<int>(status);
  wy_info info = {};
  const bool info_ok = wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK;
  matrix->p3_capability = HasHdr10(info);
  bool ok = true;
  if (status == WY_OK) {
    std::printf("Display P3 swapchain: supported\n");
    ok = surface != nullptr && info_ok;
    ok = ok && info.output_color_space == WY_OUTPUT_COLOR_SPACE_DISPLAY_P3 && info.hdr == 0;
    ok = ok && !matrix->p3_capability;
    if (surface != nullptr) {
      ok = ok && wy_present(ctx, surface) == WY_OK;
      wy_surface_destroy(surface);
    }
    matrix->p3 = ok ? "pass" : "fail";
  } else {
    std::printf("Display P3 swapchain: not-wired (status=%d)\n", static_cast<int>(status));
    ok = status == WY_ERR_UNSUPPORTED && surface == nullptr && info_ok && info.hdr == 0 &&
         !matrix->p3_capability;
    matrix->p3 = ok ? "not-wired" : "fail";
  }
  wy_info detached = {};
  ok = ok && wy_context_get_info(ctx, &detached, sizeof(detached)) == WY_OK;
  ok = ok && detached.hdr == 0 && !HasHdr10(detached);
  if (!ok) {
    matrix->p3 = "fail";
  }
  wy_context_destroy(ctx);
  return ok;
}

bool CheckHdr10(SDL_Window* window, const char* driver, Matrix* matrix) {
  wy_context* ctx = CreateContext(WY_OUTPUT_COLOR_SPACE_HDR10_PQ, driver);
  if (ctx == nullptr) {
    return false;
  }
  Populate(ctx);
  wy_status status = WY_OK;
  wy_surface* surface = CreateSurface(ctx, window, &status);
  RecordDriver(ctx, matrix);
  matrix->hdr10_surface_status = static_cast<int>(status);
  wy_info info = {};
  const bool info_ok = wy_context_get_info(ctx, &info, sizeof(info)) == WY_OK;
  matrix->hdr10_capability = HasHdr10(info);
  bool ok = true;
  if (status == WY_OK) {
    std::printf("HDR10 PQ swapchain: supported\n");
    ok = surface != nullptr && info_ok;
    ok = ok && info.output_color_space == WY_OUTPUT_COLOR_SPACE_HDR10_PQ && info.hdr == 1;
    ok = ok && matrix->hdr10_capability;
    if (surface != nullptr) {
      ok = ok && wy_present(ctx, surface) == WY_OK;
      wy_surface_destroy(surface);
    }
    wy_info detached = {};
    ok = ok && wy_context_get_info(ctx, &detached, sizeof(detached)) == WY_OK;
    ok = ok && detached.hdr == 0 && detached.output_color_space == WY_OUTPUT_COLOR_SPACE_SDR_SRGB &&
         !HasHdr10(detached);
    matrix->hdr10 = ok ? "pass" : "fail";
  } else {
    std::printf("HDR10 PQ swapchain: not-wired on this host (status=%d)\n",
                static_cast<int>(status));
    ok = status == WY_ERR_UNSUPPORTED && surface == nullptr && info_ok && info.hdr == 0 &&
         !matrix->hdr10_capability;
    matrix->hdr10 = ok ? "not-wired" : "fail";
  }
  wy_context_destroy(ctx);
  return ok;
}

std::string JsonEscape(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char ch : text) {
    if (ch == '\\' || ch == '"') {
      out.push_back('\\');
    }
    out.push_back(ch);
  }
  return out;
}

bool WriteMatrix(const Matrix& matrix) {
  const std::string label = matrix.requested_driver.empty() ? "auto" : matrix.requested_driver;
  std::error_code error;
  std::filesystem::create_directories("build/debug/color_space", error);
  if (error) {
    std::fprintf(stderr, "color space matrix: cannot create output directory\n");
    return false;
  }
  const std::string path = "build/debug/color_space/" + label + ".json";
  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    std::fprintf(stderr, "color space matrix: cannot write %s\n", path.c_str());
    return false;
  }
  const std::string document =
      "{\n"
      "  \"requested_driver\": \"" +
      JsonEscape(label) +
      "\",\n"
      "  \"context_driver\": \"" +
      JsonEscape(matrix.context_driver) +
      "\",\n"
      "  \"sdr\": {\"result\": \"" +
      matrix.sdr + "\", \"surface_status\": " + std::to_string(matrix.sdr_surface_status) +
      "},\n"
      "  \"hlg\": {\"result\": \"" +
      matrix.hlg +
      "\"},\n"
      "  \"p3\": {\"result\": \"" +
      matrix.p3 + "\", \"surface_status\": " + std::to_string(matrix.p3_surface_status) +
      ", \"capability\": " + (matrix.p3_capability ? "true" : "false") +
      "},\n"
      "  \"hdr10\": {\"result\": \"" +
      matrix.hdr10 + "\", \"surface_status\": " + std::to_string(matrix.hdr10_surface_status) +
      ", \"capability\": " + (matrix.hdr10_capability ? "true" : "false") +
      "}\n"
      "}\n";
  const size_t written = std::fwrite(document.data(), 1, document.size(), file);
  std::fclose(file);
  if (written != document.size()) {
    std::fprintf(stderr, "color space matrix: short write %s\n", path.c_str());
    return false;
  }
  std::printf("color space matrix: %s\n", path.c_str());
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  const char* driver = argc > 1 ? argv[1] : nullptr;
  Matrix matrix;
  matrix.requested_driver = driver == nullptr ? "" : driver;
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::printf("output color space acceptance skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi output color space", 320, 200, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("output color space acceptance skipped: window unavailable\n");
    return 77;
  }
  const bool sdr = CheckSdr(window, driver, &matrix);
  const bool hlg = CheckUnsupportedHlg(window, driver, &matrix);
  const bool p3 = CheckDisplayP3(window, driver, &matrix);
  const bool hdr = CheckHdr10(window, driver, &matrix);
  SDL_DestroyWindow(window);
  SDL_Quit();
  const bool matrix_ok = WriteMatrix(matrix);
  if (!sdr || !hlg || !p3 || !hdr || !matrix_ok) {
    std::fprintf(stderr,
                 "output color space acceptance failed: sdr=%d hlg=%d p3=%d hdr=%d matrix=%d\n",
                 sdr ? 1 : 0, hlg ? 1 : 0, p3 ? 1 : 0, hdr ? 1 : 0, matrix_ok ? 1 : 0);
    return 1;
  }
  std::printf("output color space acceptance ok: driver=%s sdr=%s hdr10=%s p3=%s hlg=%s\n",
              driver != nullptr ? driver : "auto", matrix.sdr.c_str(), matrix.hdr10.c_str(),
              matrix.p3.c_str(), matrix.hlg.c_str());
  return 0;
}
