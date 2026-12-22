// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Native Windows IME capture gate. This test is opt-in because it needs a real
// interactive desktop and a Chinese IME. Two modes are available:
//
// * WENYI_NATIVE_IME_CAPTURE=1 keeps the native candidate window visible,
//   records the core event stream and captures before/candidate/after frames.
// * --candidate-list plus WENYI_IME_CANDIDATE_LIST=1 sets
//   SDL_HINT_IME_IMPLEMENTED_UI to "composition,candidates" so SDL exposes
//   SDL_EVENT_TEXT_EDITING_CANDIDATES for the framework to normalize. SDL
//   suppresses the native candidate window in this mode, so the native
//   screenshot assertions are not used here.
//
// It creates a real SDL window with a public-API TextInput, focuses it, sends
// pinyin through the active Windows IME and commits the first candidate.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

std::string ComponentText(wy_context* ctx, wy_component component) {
  wy_str value = {};
  if (wy_component_get_str(ctx, component, WY_PROP_TEXT, &value) != WY_OK) {
    return {};
  }
  return std::string(value.data != nullptr ? value.data : "", value.len);
}

constexpr int kWidth = 640;
constexpr int kHeight = 240;
constexpr int kWindowX = 120;
constexpr int kWindowY = 120;

std::vector<unsigned char> ReadFile(const std::filesystem::path& path) {
  FILE* file = std::fopen(path.string().c_str(), "rb");
  if (file == nullptr) {
    return {};
  }
  std::fseek(file, 0, SEEK_END);
  const long size = std::ftell(file);
  std::fseek(file, 0, SEEK_SET);
  std::vector<unsigned char> data;
  if (size > 0) {
    data.resize(static_cast<size_t>(size));
    if (std::fread(data.data(), 1, data.size(), file) != data.size()) {
      data.clear();
    }
  }
  std::fclose(file);
  return data;
}

bool WriteBmp(const std::filesystem::path& path, int x, int y, int width, int height) {
  HDC screen = GetDC(nullptr);
  if (screen == nullptr) {
    return false;
  }
  HDC memory = CreateCompatibleDC(screen);
  HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
  HGDIOBJ old = SelectObject(memory, bitmap);
  BitBlt(memory, 0, 0, width, height, screen, x, y, SRCCOPY);
  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  std::vector<unsigned char> pixels(static_cast<size_t>(width) * height * 4);
  GetDIBits(screen, bitmap, 0, static_cast<UINT>(height), pixels.data(), &info, DIB_RGB_COLORS);
  BITMAPFILEHEADER header = {};
  header.bfType = 0x4D42;
  header.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
  header.bfSize = header.bfOffBits + static_cast<DWORD>(pixels.size());
  FILE* file = std::fopen(path.string().c_str(), "wb");
  bool ok = false;
  if (file != nullptr) {
    ok = std::fwrite(&header, sizeof(header), 1, file) == 1 &&
         std::fwrite(&info.bmiHeader, sizeof(info.bmiHeader), 1, file) == 1 &&
         std::fwrite(pixels.data(), pixels.size(), 1, file) == 1;
    std::fclose(file);
  }
  SelectObject(memory, old);
  DeleteObject(bitmap);
  DeleteDC(memory);
  ReleaseDC(nullptr, screen);
  return ok;
}

size_t PixelDifference(const std::vector<unsigned char>& first,
                       const std::vector<unsigned char>& second) {
  constexpr size_t kHeader = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
  if (first.size() != second.size() || first.size() <= kHeader) {
    return 0;
  }
  size_t changed = 0;
  for (size_t index = kHeader; index < first.size(); ++index) {
    if (first[index] != second[index]) {
      ++changed;
    }
  }
  return changed;
}

size_t CountEvents(const std::string& json, int type) {
  const std::string needle = "\"type\":" + std::to_string(type);
  size_t count = 0;
  size_t position = 0;
  while ((position = json.find(needle, position)) != std::string::npos) {
    ++count;
    position += needle.size();
  }
  return count;
}

struct CandidateList {
  int count = 0;
  int selected = -1;
  Uint64 timestamp = 0;
  std::vector<std::string> candidates;
};

std::vector<CandidateList> g_candidate_lists;

bool SDLCALL CaptureCandidateList(void* userdata, SDL_Event* event) {
  (void)userdata;
  if (event == nullptr || event->type != SDL_EVENT_TEXT_EDITING_CANDIDATES) {
    return true;
  }
  const SDL_TextEditingCandidatesEvent& source = event->edit_candidates;
  CandidateList list;
  list.count = source.num_candidates;
  list.selected = source.selected_candidate;
  list.timestamp = source.timestamp;
  if (source.candidates != nullptr && source.num_candidates > 0) {
    list.candidates.reserve(static_cast<size_t>(source.num_candidates));
    for (int index = 0; index < source.num_candidates; ++index) {
      list.candidates.emplace_back(source.candidates[index] != nullptr ? source.candidates[index]
                                                                       : "");
    }
  }
  g_candidate_lists.push_back(std::move(list));
  return true;
}

std::string JsonEscape(const std::string& value) {
  std::string out;
  out.reserve(value.size() + 8);
  for (const unsigned char byte : value) {
    switch (byte) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (byte < 0x20) {
          char escaped[7] = {};
          std::snprintf(escaped, sizeof(escaped), "\\u%04x", byte);
          out += escaped;
        } else {
          out.push_back(static_cast<char>(byte));
        }
        break;
    }
  }
  return out;
}

std::string CandidateListJson(const std::vector<CandidateList>& lists) {
  std::string out = "[";
  for (size_t list_index = 0; list_index < lists.size(); ++list_index) {
    if (list_index != 0) {
      out += ",";
    }
    const CandidateList& list = lists[list_index];
    out += "{\"count\":" + std::to_string(list.count) +
           ",\"selected\":" + std::to_string(list.selected) + ",\"candidates\":[";
    for (size_t index = 0; index < list.candidates.size(); ++index) {
      if (index != 0) {
        out += ",";
      }
      out += "\"" + JsonEscape(list.candidates[index]) + "\"";
    }
    out += "]}";
  }
  out += "]";
  return out;
}

std::string CandidateArrayJson(const CandidateList& list) {
  std::string out = "[";
  for (size_t index = 0; index < list.candidates.size(); ++index) {
    if (index != 0) {
      out += ",";
    }
    out += "\"" + JsonEscape(list.candidates[index]) + "\"";
  }
  out += "]";
  return out;
}

void SendKey(WORD key) {
  INPUT input[2] = {};
  input[0].type = INPUT_KEYBOARD;
  input[0].ki.wVk = key;
  input[0].ki.wScan = static_cast<WORD>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
  input[1] = input[0];
  input[1].ki.dwFlags = KEYEVENTF_KEYUP;
  SendInput(2, input, sizeof(INPUT));
  Sleep(90);
}

DWORD g_attached_thread = 0;

bool BringToForeground(SDL_Window* window) {
  const HWND hwnd = reinterpret_cast<HWND>(SDL_GetPointerProperty(
      SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
  if (hwnd == nullptr) {
    std::fprintf(stderr, "native HWND unavailable\n");
    return false;
  }
  const DWORD foreground_thread = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
  const DWORD current_thread = GetCurrentThreadId();
  if (foreground_thread != 0 && foreground_thread != current_thread &&
      AttachThreadInput(foreground_thread, current_thread, TRUE) != 0) {
    g_attached_thread = foreground_thread;
  }
  BringWindowToTop(hwnd);
  SetActiveWindow(hwnd);
  SetForegroundWindow(hwnd);
  SetFocus(hwnd);
  SDL_RaiseWindow(window);
  SDL_PumpEvents();
  PostMessageW(hwnd, WM_SETFOCUS, 0, 0);
  SDL_PumpEvents();
  return GetForegroundWindow() == hwnd;
}

void ReleaseForeground() {
  if (g_attached_thread != 0) {
    AttachThreadInput(g_attached_thread, GetCurrentThreadId(), FALSE);
    g_attached_thread = 0;
  }
}

void PumpFrames(wy_context* ctx, wy_surface* surface, Uint64 milliseconds) {
  const Uint64 deadline = SDL_GetTicks() + milliseconds;
  while (SDL_GetTicks() < deadline) {
    wy_context_poll_events(ctx);
    wy_context_commit(ctx, 0);
    wy_present(ctx, surface);
    SDL_Delay(16);
  }
  wy_context_poll_events(ctx);
}

}  // namespace

int main(int argc, char** argv) {
  bool candidate_list_mode = false;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--candidate-list") == 0) {
      candidate_list_mode = true;
    }
  }
  if (candidate_list_mode) {
    if (std::getenv("WENYI_IME_CANDIDATE_LIST") == nullptr) {
      std::printf("IME candidate list capture skipped: set WENYI_IME_CANDIDATE_LIST=1\n");
      return 77;
    }
  } else if (std::getenv("WENYI_NATIVE_IME_CAPTURE") == nullptr) {
    std::printf("native IME capture skipped: set WENYI_NATIVE_IME_CAPTURE=1\n");
    return 77;
  }
  const std::filesystem::path artifacts = std::filesystem::path(WY_SOURCE_DIR) / "build" / "debug" /
                                          (candidate_list_mode ? "ime_candidates" : "ime_native");
  std::error_code error;
  std::filesystem::create_directories(artifacts, error);

  // Native mode translates composition into SDL_EVENT_TEXT_EDITING while
  // leaving the native candidate window visible for capture. Candidate-list
  // mode asks SDL to also expose the candidate list; that hint necessarily
  // suppresses the native candidate window, so the two modes stay separate.
  SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI,
              candidate_list_mode ? "composition,candidates" : "composition");
  if (candidate_list_mode) {
    SDL_AddEventWatch(CaptureCandidateList, nullptr);
  }
  if (SDL_Init(SDL_INIT_VIDEO) == false) {
    std::printf("native IME capture skipped: SDL video unavailable\n");
    return 77;
  }
  SDL_Window* window = SDL_CreateWindow("wenyi native IME capture", kWidth, kHeight, 0);
  if (window == nullptr) {
    SDL_Quit();
    std::printf("native IME capture skipped: window unavailable\n");
    return 77;
  }
  SDL_SetWindowPosition(window, kWindowX, kWindowY);
  SDL_ShowWindow(window);

  wy_config config = {};
  wy_config_init(&config);
  config.width = kWidth;
  config.height = kHeight;
  config.headless = 0;
  config.renderer = WY_RENDERER_GPU;
  config.allow_software_fallback = 1;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    SDL_DestroyWindow(window);
    SDL_Quit();
    std::printf("native IME capture skipped: context unavailable\n");
    return 77;
  }

  wy_style root_style = {};
  wy_style_init(&root_style, sizeof(root_style));
  root_style.display = WY_DISPLAY_COLUMN;
  root_style.padding[0] = 24.0f;
  root_style.padding[1] = 24.0f;
  root_style.padding[2] = 24.0f;
  root_style.padding[3] = 24.0f;
  root_style.gap = 12.0f;
  root_style.background = wy_color{10, 16, 28, 255};
  wy_node_set_style(ctx, wy_context_root(ctx), &root_style);

  wy_component_desc input_desc = {};
  input_desc.struct_size = WY_COMPONENT_DESC_MIN_SIZE;
  input_desc.type_id = WY_TYPE_INPUT;
  input_desc.parent = wy_context_root(ctx);
  wy_component input = 0;
  if (wy_component_create(ctx, &input_desc, &input) != WY_OK) {
    std::fprintf(stderr, "native IME capture skipped: input unavailable\n");
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 77;
  }
  wy_component_set_str(ctx, input, WY_PROP_PLACEHOLDER, "Type pinyin here", 16);
  wy_a11y_info input_a11y = {};
  wy_a11y_info_init(&input_a11y);
  input_a11y.role = WY_A11Y_ROLE_TEXT_INPUT;
  input_a11y.name = "Type pinyin here";
  input_a11y.input_scope = WY_INPUT_SCOPE_TEXT;
  wy_component_set_a11y(ctx, input, &input_a11y);

  wy_surface_desc desc = {};
  wy_surface_desc_init(&desc);
  desc.native_window = window;
  desc.width = kWidth;
  desc.height = kHeight;
  desc.present_mode = WY_PRESENT_MODE_DEFAULT;
  wy_surface* surface = nullptr;
  if (wy_surface_create_ex(ctx, &desc, &surface) != WY_OK || surface == nullptr) {
    std::fprintf(stderr, "native IME capture skipped: surface unavailable (%s)\n",
                 wy_context_last_error(ctx));
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 77;
  }
  wy_context_commit(ctx, WY_COMMIT_FORCE);
  wy_present(ctx, surface);
  wy_node_set_focus(ctx, input, 1);
  wy_context_set_ime_area(ctx, wy_rect{24.0f, 24.0f, 2.0f, 28.0f}, 0.0f);
  SDL_StartTextInput(window);
  SDL_Rect ime_area = {24, 24, 2, 28};
  SDL_SetTextInputArea(window, &ime_area, 0);

  if (!BringToForeground(window)) {
    std::fprintf(stderr, "native IME capture skipped: window is not foreground\n");
    wy_surface_destroy(surface);
    wy_context_destroy(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 77;
  }
  const HWND hwnd = reinterpret_cast<HWND>(SDL_GetPointerProperty(
      SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
  const HKL layout = LoadKeyboardLayoutW(L"00000804", KLF_ACTIVATE);
  ActivateKeyboardLayout(layout, 0);
  PostMessageW(hwnd, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(layout));
  SDL_PumpEvents();
  ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT);
  PumpFrames(ctx, surface, 300);

  const bool native_screenshot_mode = !candidate_list_mode;
  int window_width = 0;
  int window_height = 0;
  int window_x = 0;
  int window_y = 0;
  int capture_width = 0;
  int capture_height = 0;
  const std::filesystem::path before_path = artifacts / "before.bmp";
  const std::filesystem::path candidate_path = artifacts / "candidate.bmp";
  const std::filesystem::path after_path = artifacts / "after.bmp";
  bool captured_before = false;
  bool captured_candidate = false;
  bool captured_after = false;
  if (native_screenshot_mode) {
    SDL_GetWindowSizeInPixels(window, &window_width, &window_height);
    SDL_GetWindowPosition(window, &window_x, &window_y);
    capture_width = std::min(window_width + 440, 1400);
    capture_height = std::min(window_height, 140);
    captured_before =
        WriteBmp(before_path, window_x - 16, window_y - 16, capture_width, capture_height);
  }

  const WORD keys[] = {'N', 'I', 'H', 'A', 'O'};
  for (WORD key : keys) {
    SendKey(key);
    wy_context_poll_events(ctx);
  }
  PumpFrames(ctx, surface, 900);
  if (native_screenshot_mode) {
    captured_candidate =
        WriteBmp(candidate_path, window_x - 16, window_y - 16, capture_width, capture_height);
  }

  SendKey(VK_SPACE);
  PumpFrames(ctx, surface, 500);
  if (native_screenshot_mode) {
    captured_after =
        WriteBmp(after_path, window_x - 16, window_y - 16, capture_width, capture_height);
  }

  const std::string committed = ComponentText(ctx, input);
  const bool non_ascii = std::any_of(committed.begin(), committed.end(),
                                     [](unsigned char byte) { return byte >= 0x80; });
  size_t candidate_diff = 0;
  if (native_screenshot_mode) {
    const std::vector<unsigned char> before = ReadFile(before_path);
    const std::vector<unsigned char> candidate = ReadFile(candidate_path);
    candidate_diff = PixelDifference(before, candidate);
  }

  int candidate_snapshots_with_values = 0;
  int captured_candidate_count = 0;
  std::string selected_candidate_text;
  const CandidateList* selected_candidate_list = nullptr;
  for (const CandidateList& list : g_candidate_lists) {
    if (list.count > 0) {
      ++candidate_snapshots_with_values;
      captured_candidate_count = list.count;
      selected_candidate_list = &list;
      if (list.selected >= 0 && list.selected < static_cast<int>(list.candidates.size())) {
        selected_candidate_text = list.candidates[static_cast<size_t>(list.selected)];
      }
    }
  }

  wy_buffer* events = nullptr;
  std::string event_json;
  if (wy_context_dump_events(ctx, &events) == WY_OK && events != nullptr) {
    uint32_t size = 0;
    const char* data = wy_buffer_data(events, &size);
    if (data != nullptr) {
      event_json.assign(data, size);
    }
    wy_buffer_release(events);
  }
  std::string events_output = event_json;
  if (candidate_list_mode) {
    const std::string extra = ",\"sdl_candidates\":" + CandidateListJson(g_candidate_lists);
    const size_t close = events_output.rfind('}');
    if (close == std::string::npos) {
      events_output =
          "{\"events\":[],\"sdl_candidates\":" + CandidateListJson(g_candidate_lists) + "}";
    } else {
      events_output.insert(close, extra);
    }
    FILE* list_file = std::fopen((artifacts / "candidates.jsonl").string().c_str(), "wb");
    if (list_file != nullptr) {
      for (const CandidateList& list : g_candidate_lists) {
        const std::string line = CandidateListJson({list});
        std::fwrite(line.data(), 1, line.size(), list_file);
        std::fputc('\n', list_file);
      }
      std::fclose(list_file);
    }
  }
  FILE* event_file = std::fopen((artifacts / "events.jsonl").string().c_str(), "wb");
  if (event_file != nullptr) {
    std::fwrite(events_output.data(), 1, events_output.size(), event_file);
    std::fclose(event_file);
  }
  wy_context_capture_bmp(ctx, (artifacts / "frame.bmp").string().c_str());

  const size_t dump_composition_events = CountEvents(event_json, WY_EVENT_TEXT_EDITING);
  const size_t dump_text_events = CountEvents(event_json, WY_EVENT_TEXT_INPUT);
  const size_t dump_candidate_events = CountEvents(event_json, WY_EVENT_TEXT_CANDIDATES);

  std::printf(
      "IME capture(%s): composition_events=%llu text_events=%llu candidate_events=%llu "
      "committed=\"%s\" candidate_diff=%llu captured=%d/%d/%d candidate_lists=%d "
      "candidate_count=%d selected_candidate=\"%s\" core_candidate_list=%d\n",
      candidate_list_mode ? "candidate-list" : "native",
      static_cast<unsigned long long>(dump_composition_events),
      static_cast<unsigned long long>(dump_text_events),
      static_cast<unsigned long long>(dump_candidate_events), committed.c_str(),
      static_cast<unsigned long long>(candidate_diff), captured_before ? 1 : 0,
      captured_candidate ? 1 : 0, captured_after ? 1 : 0, candidate_snapshots_with_values,
      captured_candidate_count, selected_candidate_text.c_str(),
      selected_candidate_list != nullptr ? 1 : 0);

  const bool native_ok = captured_before && captured_candidate && captured_after &&
                         candidate_diff > 4096 && non_ascii && dump_composition_events > 0 &&
                         dump_text_events > 0;
  const bool core_has_candidate_count =
      event_json.find("\"candidate_count\":" + std::to_string(captured_candidate_count)) !=
      std::string::npos;
  const bool core_has_selected_candidate =
      event_json.find("\"text\":\"" + JsonEscape(selected_candidate_text) + "\"") !=
      std::string::npos;
  const bool core_has_candidate_list =
      selected_candidate_list != nullptr &&
      event_json.find("\"candidates\":" + CandidateArrayJson(*selected_candidate_list)) !=
          std::string::npos;
  const bool candidate_list_ok = dump_candidate_events > 0 && candidate_snapshots_with_values > 0 &&
                                 captured_candidate_count > 0 && !selected_candidate_text.empty() &&
                                 selected_candidate_text.find(committed) != std::string::npos &&
                                 non_ascii && dump_composition_events > 0 && dump_text_events > 0 &&
                                 core_has_candidate_count && core_has_selected_candidate &&
                                 core_has_candidate_list;
  const bool ok = candidate_list_mode ? candidate_list_ok : native_ok;
  if (candidate_list_mode) {
    SDL_RemoveEventWatch(CaptureCandidateList, nullptr);
  }
  ReleaseForeground();
  wy_surface_destroy(surface);
  wy_context_destroy(ctx);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return ok ? 0 : 1;
}
