// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Windows-only direct color-space probe. It bypasses the SDL3 GPU swapchain
// decision: a real Win32 window is passed to the Vulkan loader's Win32 surface
// (vulkan-1.dll), and DXGI outputs are queried directly for their color-space
// support and primaries. The probe records the exact format/color-space pairs
// instead of reporting a composition bit as a pass.
//
// The build host has the Vulkan loader but no Vulkan SDK headers. The small
// subset of the public Vulkan ABI used here is declared below from the
// Khronos specification; it is enumeration-only (no device or swapchain is
// created). Vulkan types and enum values are stable public ABI.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d11.h>
#include <dxgi1_6.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#if defined(_M_IX86)
#define WY_VKAPI __stdcall
#else
#define WY_VKAPI
#endif

namespace {

// ---- Minimal Vulkan ABI (enumeration only) ---------------------------------

using VkFlags = uint32_t;
using VkInstance = void*;
using VkPhysicalDevice = void*;
using VkSurfaceKHR = void*;

constexpr uint32_t kVkStructureTypeApplicationInfo = 0;
constexpr uint32_t kVkStructureTypeInstanceCreateInfo = 1;
constexpr uint32_t kVkStructureTypeWin32SurfaceCreateInfoKhr = 1000009000;
constexpr int32_t kVkSuccess = 0;

constexpr uint32_t kVkFormatB8G8R8A8Unorm = 44;
constexpr uint32_t kVkFormatB8G8R8A8Srgb = 50;
constexpr uint32_t kVkFormatR8G8B8A8Unorm = 37;
constexpr uint32_t kVkFormatR8G8B8A8Srgb = 43;
constexpr uint32_t kVkFormatA2R10G10B10UnormPack32 = 58;
constexpr uint32_t kVkFormatA2B10G10R10UnormPack32 = 64;
constexpr uint32_t kVkFormatR16G16B16A16Unorm = 70;
constexpr uint32_t kVkFormatR16G16B16A16Sfloat = 97;

constexpr uint32_t kVkColorSpaceSrgbNonlinear = 0;
constexpr uint32_t kVkColorSpaceDisplayP3Nonlinear = 1000104001;
constexpr uint32_t kVkColorSpaceExtendedSrgbLinear = 1000104002;
constexpr uint32_t kVkColorSpaceDisplayP3Linear = 1000104003;
constexpr uint32_t kVkColorSpaceDciP3Nonlinear = 1000104004;
constexpr uint32_t kVkColorSpaceBt709Linear = 1000104005;
constexpr uint32_t kVkColorSpaceBt709Nonlinear = 1000104006;
constexpr uint32_t kVkColorSpaceBt2020Linear = 1000104007;
constexpr uint32_t kVkColorSpaceHdr10St2084 = 1000104008;
constexpr uint32_t kVkColorSpaceDolbyVision = 1000104009;
constexpr uint32_t kVkColorSpaceHdr10Hlg = 1000104010;
constexpr uint32_t kVkColorSpaceAdobeRgbLinear = 1000104011;
constexpr uint32_t kVkColorSpaceAdobeRgbNonlinear = 1000104012;
constexpr uint32_t kVkColorSpacePassThrough = 1000104013;
constexpr uint32_t kVkColorSpaceExtendedSrgbNonlinear = 1000104014;

struct VkApplicationInfo {
  uint32_t sType;
  const void* pNext;
  const char* pApplicationName;
  uint32_t applicationVersion;
  const char* pEngineName;
  uint32_t engineVersion;
  uint32_t apiVersion;
};

struct VkInstanceCreateInfo {
  uint32_t sType;
  const void* pNext;
  VkFlags flags;
  const VkApplicationInfo* pApplicationInfo;
  uint32_t enabledLayerCount;
  const char* const* ppEnabledLayerNames;
  uint32_t enabledExtensionCount;
  const char* const* ppEnabledExtensionNames;
};

struct VkExtensionProperties {
  char extensionName[256];
  uint32_t specVersion;
};

struct VkWin32SurfaceCreateInfoKHR {
  uint32_t sType;
  const void* pNext;
  VkFlags flags;
  void* hinstance;
  void* hwnd;
};

struct VkExtent2D {
  uint32_t width;
  uint32_t height;
};

struct VkSurfaceCapabilitiesKHR {
  uint32_t minImageCount;
  uint32_t maxImageCount;
  VkExtent2D currentExtent;
  VkExtent2D minImageExtent;
  VkExtent2D maxImageExtent;
  uint32_t maxImageArrayLayers;
  VkFlags supportedTransforms;
  uint32_t currentTransform;
  VkFlags supportedCompositeAlpha;
  VkFlags supportedUsageFlags;
};

struct VkSurfaceFormatKHR {
  uint32_t format;
  uint32_t colorSpace;
};

using PFN_vkGetInstanceProcAddr = void*(WY_VKAPI*)(VkInstance, const char*);
using PFN_vkEnumerateInstanceVersion = int32_t(WY_VKAPI*)(uint32_t*);
using PFN_vkEnumerateInstanceExtensionProperties = int32_t(WY_VKAPI*)(const char*, uint32_t*,
                                                                      VkExtensionProperties*);
using PFN_vkCreateInstance = int32_t(WY_VKAPI*)(const VkInstanceCreateInfo*, const void*,
                                                VkInstance*);
using PFN_vkDestroyInstance = void(WY_VKAPI*)(VkInstance, const void*);
using PFN_vkCreateWin32SurfaceKHR = int32_t(WY_VKAPI*)(VkInstance,
                                                       const VkWin32SurfaceCreateInfoKHR*,
                                                       const void*, VkSurfaceKHR*);
using PFN_vkDestroySurfaceKHR = void(WY_VKAPI*)(VkInstance, VkSurfaceKHR, const void*);
using PFN_vkEnumeratePhysicalDevices = int32_t(WY_VKAPI*)(VkInstance, uint32_t*, VkPhysicalDevice*);
using PFN_vkGetPhysicalDeviceSurfaceFormatsKHR = int32_t(WY_VKAPI*)(VkPhysicalDevice, VkSurfaceKHR,
                                                                    uint32_t*, VkSurfaceFormatKHR*);
using PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR = int32_t(WY_VKAPI*)(VkPhysicalDevice,
                                                                         VkSurfaceKHR,
                                                                         VkSurfaceCapabilitiesKHR*);

std::string VkFormatName(uint32_t format) {
  switch (format) {
    case kVkFormatB8G8R8A8Unorm:
      return "B8G8R8A8_UNORM";
    case kVkFormatB8G8R8A8Srgb:
      return "B8G8R8A8_SRGB";
    case kVkFormatR8G8B8A8Unorm:
      return "R8G8B8A8_UNORM";
    case kVkFormatR8G8B8A8Srgb:
      return "R8G8B8A8_SRGB";
    case kVkFormatA2R10G10B10UnormPack32:
      return "A2R10G10B10_UNORM_PACK32";
    case kVkFormatA2B10G10R10UnormPack32:
      return "A2B10G10R10_UNORM_PACK32";
    case kVkFormatR16G16B16A16Unorm:
      return "R16G16B16A16_UNORM";
    case kVkFormatR16G16B16A16Sfloat:
      return "R16G16B16A16_SFLOAT";
    default:
      return "VK_FORMAT_" + std::to_string(format);
  }
}

bool VkFormatIsTenBit(uint32_t format) {
  // A2R10G10B10 and A2B10G10R10 PACK32 families.
  return format >= 58 && format <= 69;
}

std::string VkColorSpaceName(uint32_t color_space) {
  switch (color_space) {
    case kVkColorSpaceSrgbNonlinear:
      return "SRGB_NONLINEAR_KHR";
    case kVkColorSpaceDisplayP3Nonlinear:
      return "DISPLAY_P3_NONLINEAR_EXT";
    case kVkColorSpaceExtendedSrgbLinear:
      return "EXTENDED_SRGB_LINEAR_EXT";
    case kVkColorSpaceDisplayP3Linear:
      return "DISPLAY_P3_LINEAR_EXT";
    case kVkColorSpaceDciP3Nonlinear:
      return "DCI_P3_NONLINEAR_EXT";
    case kVkColorSpaceBt709Linear:
      return "BT709_LINEAR_EXT";
    case kVkColorSpaceBt709Nonlinear:
      return "BT709_NONLINEAR_EXT";
    case kVkColorSpaceBt2020Linear:
      return "BT2020_LINEAR_EXT";
    case kVkColorSpaceHdr10St2084:
      return "HDR10_ST2084_EXT";
    case kVkColorSpaceDolbyVision:
      return "DOLBYVISION_EXT";
    case kVkColorSpaceHdr10Hlg:
      return "HDR10_HLG_EXT";
    case kVkColorSpaceAdobeRgbLinear:
      return "ADOBERGB_LINEAR_EXT";
    case kVkColorSpaceAdobeRgbNonlinear:
      return "ADOBERGB_NONLINEAR_EXT";
    case kVkColorSpacePassThrough:
      return "PASS_THROUGH_EXT";
    case kVkColorSpaceExtendedSrgbNonlinear:
      return "EXTENDED_SRGB_NONLINEAR_EXT";
    default:
      return "COLOR_SPACE_" + std::to_string(color_space);
  }
}

struct VulkanProbe {
  bool available = false;
  bool ok = true;
  std::string error;
  std::string loader;
  std::string instance_version;
  bool khr_surface = false;
  bool khr_win32_surface = false;
  bool ext_swapchain_colorspace = false;
  bool surface_created = false;
  uint32_t device_count = 0;
  uint32_t format_count = 0;
  uint32_t raw_format_count = 0;
  bool hdr10 = false;
  bool p3 = false;
  bool extended_linear = false;
  bool ten_bit = false;
  std::string formats_json = "[]";
  std::string color_spaces_json = "[]";
  uint32_t min_image_count = 0;
  uint32_t max_image_count = 0;
  uint32_t current_width = 0;
  uint32_t current_height = 0;
};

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

VulkanProbe ProbeVulkan(HWND window) {
  VulkanProbe probe;
  HMODULE module = LoadLibraryA("vulkan-1.dll");
  if (module == nullptr) {
    probe.error = "vulkan-1.dll not found";
    return probe;
  }
  auto get_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
      reinterpret_cast<void*>(GetProcAddress(module, "vkGetInstanceProcAddr")));
  if (get_proc == nullptr) {
    probe.error = "vkGetInstanceProcAddr missing";
    FreeLibrary(module);
    return probe;
  }
  const auto enumerate_extensions = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
      get_proc(nullptr, "vkEnumerateInstanceExtensionProperties"));
  const auto create_instance =
      reinterpret_cast<PFN_vkCreateInstance>(get_proc(nullptr, "vkCreateInstance"));
  if (enumerate_extensions == nullptr || create_instance == nullptr) {
    probe.error = "vulkan loader global entry points missing";
    FreeLibrary(module);
    return probe;
  }
  const auto enumerate_version = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
      get_proc(nullptr, "vkEnumerateInstanceVersion"));
  if (enumerate_version != nullptr) {
    uint32_t version = 0;
    if (enumerate_version(&version) == kVkSuccess) {
      char text[32] = {};
      std::snprintf(text, sizeof(text), "%u.%u.%u", (version >> 22) & 0x7fu,
                    (version >> 12) & 0x3ffu, version & 0xfffu);
      probe.instance_version = text;
    }
  }

  uint32_t extension_count = 0;
  if (enumerate_extensions(nullptr, &extension_count, nullptr) != kVkSuccess) {
    probe.error = "instance extension enumeration failed";
    FreeLibrary(module);
    return probe;
  }
  std::vector<VkExtensionProperties> extensions(extension_count);
  if (extension_count > 0 &&
      enumerate_extensions(nullptr, &extension_count, extensions.data()) != kVkSuccess) {
    probe.error = "instance extension enumeration failed";
    FreeLibrary(module);
    return probe;
  }
  for (const VkExtensionProperties& extension : extensions) {
    if (std::strcmp(extension.extensionName, "VK_KHR_surface") == 0) {
      probe.khr_surface = true;
    } else if (std::strcmp(extension.extensionName, "VK_KHR_win32_surface") == 0) {
      probe.khr_win32_surface = true;
    } else if (std::strcmp(extension.extensionName, "VK_EXT_swapchain_colorspace") == 0) {
      probe.ext_swapchain_colorspace = true;
    }
  }
  if (!probe.khr_surface || !probe.khr_win32_surface || window == nullptr) {
    probe.error =
        !window ? "win32 window unavailable" : "VK_KHR_surface/VK_KHR_win32_surface missing";
    FreeLibrary(module);
    return probe;
  }

  const char* enabled_extensions[3] = {};
  uint32_t enabled_count = 0;
  enabled_extensions[enabled_count++] = "VK_KHR_surface";
  enabled_extensions[enabled_count++] = "VK_KHR_win32_surface";
  if (probe.ext_swapchain_colorspace) {
    enabled_extensions[enabled_count++] = "VK_EXT_swapchain_colorspace";
  }
  VkApplicationInfo application = {};
  application.sType = kVkStructureTypeApplicationInfo;
  application.pApplicationName = "wenyi-color-probe";
  application.applicationVersion = 1;
  application.pEngineName = "wenyi";
  application.engineVersion = 1;
  application.apiVersion = (1u << 22);  // Vulkan 1.0
  VkInstanceCreateInfo create_info = {};
  create_info.sType = kVkStructureTypeInstanceCreateInfo;
  create_info.pApplicationInfo = &application;
  create_info.enabledExtensionCount = enabled_count;
  create_info.ppEnabledExtensionNames = enabled_extensions;
  VkInstance instance = nullptr;
  if (create_instance(&create_info, nullptr, &instance) != kVkSuccess || instance == nullptr) {
    probe.error = "vkCreateInstance failed";
    FreeLibrary(module);
    return probe;
  }

  const auto create_win32_surface =
      reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(get_proc(instance, "vkCreateWin32SurfaceKHR"));
  const auto destroy_surface =
      reinterpret_cast<PFN_vkDestroySurfaceKHR>(get_proc(instance, "vkDestroySurfaceKHR"));
  const auto destroy_instance =
      reinterpret_cast<PFN_vkDestroyInstance>(get_proc(instance, "vkDestroyInstance"));
  const auto enumerate_devices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
      get_proc(instance, "vkEnumeratePhysicalDevices"));
  const auto get_formats = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(
      get_proc(instance, "vkGetPhysicalDeviceSurfaceFormatsKHR"));
  const auto get_capabilities = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>(
      get_proc(instance, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"));
  if (create_win32_surface == nullptr || destroy_surface == nullptr ||
      destroy_instance == nullptr || enumerate_devices == nullptr || get_formats == nullptr ||
      get_capabilities == nullptr) {
    probe.error = "vulkan surface entry points missing";
    if (destroy_instance != nullptr) {
      destroy_instance(instance, nullptr);
    }
    FreeLibrary(module);
    return probe;
  }

  VkWin32SurfaceCreateInfoKHR surface_info = {};
  surface_info.sType = kVkStructureTypeWin32SurfaceCreateInfoKhr;
  surface_info.hinstance = GetModuleHandleA(nullptr);
  surface_info.hwnd = window;
  VkSurfaceKHR surface = nullptr;
  if (create_win32_surface(instance, &surface_info, nullptr, &surface) != kVkSuccess ||
      surface == nullptr) {
    probe.error = "vkCreateWin32SurfaceKHR failed";
    destroy_instance(instance, nullptr);
    FreeLibrary(module);
    return probe;
  }
  probe.surface_created = true;

  uint32_t device_count = 0;
  if (enumerate_devices(instance, &device_count, nullptr) != kVkSuccess) {
    probe.error = "vkEnumeratePhysicalDevices failed";
    destroy_surface(instance, surface, nullptr);
    destroy_instance(instance, nullptr);
    FreeLibrary(module);
    return probe;
  }
  probe.device_count = device_count;
  std::vector<VkPhysicalDevice> devices(device_count);
  if (device_count > 0 &&
      enumerate_devices(instance, &device_count, devices.data()) != kVkSuccess) {
    probe.error = "vkEnumeratePhysicalDevices failed";
    destroy_surface(instance, surface, nullptr);
    destroy_instance(instance, nullptr);
    FreeLibrary(module);
    return probe;
  }

  std::vector<std::string> format_items;
  std::vector<std::string> color_space_items;
  std::vector<uint64_t> seen_formats;
  bool first_capabilities = true;
  uint32_t raw_format_count = 0;
  for (VkPhysicalDevice device : devices) {
    uint32_t format_count = 0;
    if (get_formats(device, surface, &format_count, nullptr) != kVkSuccess) {
      continue;
    }
    std::vector<VkSurfaceFormatKHR> formats(format_count);
    if (format_count > 0 &&
        get_formats(device, surface, &format_count, formats.data()) != kVkSuccess) {
      continue;
    }
    raw_format_count += format_count;
    for (const VkSurfaceFormatKHR& format : formats) {
      const uint64_t key = (static_cast<uint64_t>(format.format) << 32) | format.colorSpace;
      if (std::find(seen_formats.begin(), seen_formats.end(), key) != seen_formats.end()) {
        continue;
      }
      seen_formats.push_back(key);
      probe.format_count += 1;
      const bool ten_bit = VkFormatIsTenBit(format.format);
      probe.ten_bit = probe.ten_bit || ten_bit;
      if (format.colorSpace == kVkColorSpaceHdr10St2084) {
        probe.hdr10 = true;
      }
      if (format.colorSpace == kVkColorSpaceDisplayP3Nonlinear ||
          format.colorSpace == kVkColorSpaceDisplayP3Linear) {
        probe.p3 = true;
      }
      if (format.colorSpace == kVkColorSpaceExtendedSrgbLinear) {
        probe.extended_linear = true;
      }
      char item[256] = {};
      std::snprintf(item, sizeof(item),
                    "{\"format\": %u, \"format_name\": \"%s\", \"ten_bit\": %s, "
                    "\"color_space\": %u, \"color_space_name\": \"%s\"}",
                    format.format, VkFormatName(format.format).c_str(), ten_bit ? "true" : "false",
                    format.colorSpace, VkColorSpaceName(format.colorSpace).c_str());
      format_items.emplace_back(item);
      bool seen = false;
      for (const std::string& existing : color_space_items) {
        if (existing == VkColorSpaceName(format.colorSpace)) {
          seen = true;
          break;
        }
      }
      if (!seen) {
        color_space_items.push_back(VkColorSpaceName(format.colorSpace));
      }
    }
    if (first_capabilities) {
      VkSurfaceCapabilitiesKHR capabilities = {};
      if (get_capabilities(device, surface, &capabilities) == kVkSuccess) {
        probe.min_image_count = capabilities.minImageCount;
        probe.max_image_count = capabilities.maxImageCount;
        probe.current_width = capabilities.currentExtent.width;
        probe.current_height = capabilities.currentExtent.height;
        first_capabilities = false;
      }
    }
  }

  auto join = [](const std::vector<std::string>& items) {
    std::string out = "[";
    for (size_t index = 0; index < items.size(); ++index) {
      if (index != 0) {
        out += ", ";
      }
      out += items[index];
    }
    out += "]";
    return out;
  };
  probe.raw_format_count = raw_format_count;
  probe.formats_json = join(format_items);
  std::vector<std::string> quoted;
  for (const std::string& item : color_space_items) {
    quoted.push_back("\"" + JsonEscape(item) + "\"");
  }
  probe.color_spaces_json = join(quoted);
  probe.available = true;

  destroy_surface(instance, surface, nullptr);
  destroy_instance(instance, nullptr);
  FreeLibrary(module);
  return probe;
}

// ---- DXGI output probe ------------------------------------------------------

struct DxgiOutput {
  std::string device_name;
  bool attached = false;
  uint32_t bits_per_color = 0;
  std::string current_color_space;
  std::string primaries = "unknown";
  bool display_p3_primaries = false;
};

struct DxgiSwapchainProbe {
  bool created = false;
  std::string error;
  std::string format;
  bool sdr = false;
  bool scrgb = false;
  bool hdr10 = false;
  bool p2020_sdr = false;
  bool hlg = false;
};

struct DxgiProbe {
  bool available = false;
  bool ok = true;
  std::string error;
  std::vector<DxgiOutput> outputs;
  DxgiSwapchainProbe swapchain;
};

std::string WideToUtf8(const WCHAR* text) {
  if (text == nullptr) {
    return std::string();
  }
  const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (length <= 1) {
    return std::string();
  }
  std::string out(static_cast<size_t>(length - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), length, nullptr, nullptr);
  return out;
}

bool Near(float value, float expected, float tolerance) {
  return std::fabs(value - expected) <= tolerance;
}

std::string PrimariesName(const DXGI_OUTPUT_DESC1& desc) {
  const bool p3 =
      Near(desc.RedPrimary[0], 0.680f, 0.02f) && Near(desc.RedPrimary[1], 0.320f, 0.02f) &&
      Near(desc.GreenPrimary[0], 0.265f, 0.02f) && Near(desc.GreenPrimary[1], 0.690f, 0.02f) &&
      Near(desc.BluePrimary[0], 0.150f, 0.02f) && Near(desc.BluePrimary[1], 0.060f, 0.02f);
  if (p3) {
    return "p3";
  }
  const bool srgb =
      Near(desc.RedPrimary[0], 0.640f, 0.02f) && Near(desc.RedPrimary[1], 0.330f, 0.02f) &&
      Near(desc.GreenPrimary[0], 0.300f, 0.02f) && Near(desc.GreenPrimary[1], 0.600f, 0.02f) &&
      Near(desc.BluePrimary[0], 0.150f, 0.02f) && Near(desc.BluePrimary[1], 0.060f, 0.02f);
  if (srgb) {
    return "srgb";
  }
  return "other";
}

std::string DxgiColorSpaceName(DXGI_COLOR_SPACE_TYPE space) {
  switch (space) {
    case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
      return "RGB_FULL_G22_NONE_P709";
    case DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709:
      return "RGB_FULL_G10_NONE_P709_scRGB";
    case DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709:
      return "RGB_STUDIO_G22_NONE_P709";
    case DXGI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P2020:
      return "RGB_STUDIO_G22_NONE_P2020";
    case DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:
      return "RGB_FULL_G2084_NONE_P2020";
    case DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020:
      return "RGB_STUDIO_G2084_NONE_P2020";
    case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020:
      return "RGB_FULL_G22_NONE_P2020";
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020:
      return "YCBCR_STUDIO_GHLG_TOPLEFT_P2020";
    case DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020:
      return "YCBCR_FULL_GHLG_TOPLEFT_P2020";
    default:
      return "DXGI_COLOR_SPACE_" + std::to_string(static_cast<int>(space));
  }
}

bool SwapchainSupports(IDXGISwapChain3* swapchain, DXGI_COLOR_SPACE_TYPE space) {
  UINT flags = 0;
  if (swapchain->CheckColorSpaceSupport(space, &flags) != S_OK) {
    return false;
  }
  return (flags & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0;
}

DxgiSwapchainProbe ProbeDxgiSwapchain(HWND window, IDXGIFactory2* factory) {
  DxgiSwapchainProbe probe;
  if (window == nullptr || factory == nullptr) {
    probe.error = "window or factory unavailable";
    return probe;
  }
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* context = nullptr;
  D3D_FEATURE_LEVEL feature_level = D3D_FEATURE_LEVEL_11_0;
  const HRESULT create = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr,
                                           0, D3D11_SDK_VERSION, &device, &feature_level, &context);
  if (FAILED(create) || device == nullptr) {
    probe.error = "D3D11CreateDevice failed";
    if (context != nullptr) {
      context->Release();
    }
    if (device != nullptr) {
      device->Release();
    }
    return probe;
  }
  DXGI_SWAP_CHAIN_DESC1 desc = {};
  desc.Width = 320;
  desc.Height = 200;
  desc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
  desc.SampleDesc.Count = 1;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = 2;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
  IDXGISwapChain1* swapchain1 = nullptr;
  HRESULT hr =
      factory->CreateSwapChainForHwnd(device, window, &desc, nullptr, nullptr, &swapchain1);
  if (FAILED(hr) || swapchain1 == nullptr) {
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    hr = factory->CreateSwapChainForHwnd(device, window, &desc, nullptr, nullptr, &swapchain1);
    if (FAILED(hr) || swapchain1 == nullptr) {
      probe.error = "CreateSwapChainForHwnd failed";
      context->Release();
      device->Release();
      return probe;
    }
    probe.format = "B8G8R8A8_UNORM";
  } else {
    probe.format = "R10G10B10A2_UNORM";
  }
  IDXGISwapChain3* swapchain3 = nullptr;
  if (SUCCEEDED(
          swapchain1->QueryInterface(IID_IDXGISwapChain3, reinterpret_cast<void**>(&swapchain3))) &&
      swapchain3 != nullptr) {
    probe.sdr = SwapchainSupports(swapchain3, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    probe.scrgb = SwapchainSupports(swapchain3, DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
    probe.hdr10 = SwapchainSupports(swapchain3, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
    probe.p2020_sdr = SwapchainSupports(swapchain3, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020);
    probe.hlg = SwapchainSupports(swapchain3, DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020);
    swapchain3->Release();
  } else {
    probe.error = "IDXGISwapChain3 unavailable";
  }
  swapchain1->Release();
  context->Release();
  device->Release();
  probe.created = probe.error.empty();
  return probe;
}

DxgiProbe ProbeDxgi(HWND window) {
  DxgiProbe probe;
  IDXGIFactory1* factory = nullptr;
  const HRESULT create = CreateDXGIFactory1(IID_IDXGIFactory1, reinterpret_cast<void**>(&factory));
  if (FAILED(create) || factory == nullptr) {
    probe.error = "CreateDXGIFactory1 failed";
    return probe;
  }
  probe.available = true;
  IDXGIFactory2* factory2 = nullptr;
  if (SUCCEEDED(factory->QueryInterface(IID_IDXGIFactory2, reinterpret_cast<void**>(&factory2))) &&
      factory2 != nullptr) {
    probe.swapchain = ProbeDxgiSwapchain(window, factory2);
    factory2->Release();
  } else {
    probe.swapchain.error = "IDXGIFactory2 unavailable";
  }
  for (UINT adapter_index = 0;; ++adapter_index) {
    IDXGIAdapter1* adapter = nullptr;
    if (factory->EnumAdapters1(adapter_index, &adapter) == DXGI_ERROR_NOT_FOUND) {
      break;
    }
    if (adapter == nullptr) {
      break;
    }
    DXGI_ADAPTER_DESC1 adapter_desc = {};
    adapter->GetDesc1(&adapter_desc);
    const std::string adapter_name = WideToUtf8(adapter_desc.Description);
    for (UINT output_index = 0;; ++output_index) {
      IDXGIOutput* output = nullptr;
      if (adapter->EnumOutputs(output_index, &output) == DXGI_ERROR_NOT_FOUND) {
        break;
      }
      if (output == nullptr) {
        break;
      }
      IDXGIOutput6* output6 = nullptr;
      if (SUCCEEDED(output->QueryInterface(IID_IDXGIOutput6, reinterpret_cast<void**>(&output6))) &&
          output6 != nullptr) {
        DXGI_OUTPUT_DESC1 desc = {};
        if (SUCCEEDED(output6->GetDesc1(&desc))) {
          DxgiOutput item;
          item.device_name = adapter_name + " / " + WideToUtf8(desc.DeviceName);
          item.attached = desc.AttachedToDesktop != 0;
          item.bits_per_color = desc.BitsPerColor;
          item.current_color_space = DxgiColorSpaceName(desc.ColorSpace);
          item.primaries = PrimariesName(desc);
          item.display_p3_primaries = item.primaries == "p3";
          probe.outputs.push_back(item);
        }
        output6->Release();
      }
      output->Release();
    }
    adapter->Release();
  }
  factory->Release();
  return probe;
}

bool WriteJson(const VulkanProbe& vulkan, const DxgiProbe& dxgi, const char* window_state) {
  std::error_code error;
  std::filesystem::create_directories("build/debug/color_space", error);
  if (error) {
    std::fprintf(stderr, "windows color probe: cannot create output directory\n");
    return false;
  }

  std::string document = "{\n";
  document += "  \"win32_window\": \"" + std::string(window_state) + "\",\n";
  document += "  \"vulkan\": {\n";
  document +=
      std::string("    \"status\": \"") + (vulkan.available ? "ok" : "unavailable") + "\",\n";
  if (!vulkan.error.empty()) {
    document += "    \"error\": \"" + JsonEscape(vulkan.error) + "\",\n";
  }
  document += "    \"instance_version\": \"" + JsonEscape(vulkan.instance_version) + "\",\n";
  document +=
      std::string("    \"khr_surface\": ") + (vulkan.khr_surface ? "true" : "false") + ",\n";
  document += std::string("    \"khr_win32_surface\": ") +
              (vulkan.khr_win32_surface ? "true" : "false") + ",\n";
  document += std::string("    \"ext_swapchain_colorspace\": ") +
              (vulkan.ext_swapchain_colorspace ? "true" : "false") + ",\n";
  document += std::string("    \"surface_created\": ") +
              (vulkan.surface_created ? "true" : "false") + ",\n";
  document += "    \"device_count\": " + std::to_string(vulkan.device_count) + ",\n";
  document += "    \"format_count\": " + std::to_string(vulkan.format_count) + ",\n";
  document += "    \"raw_format_count\": " + std::to_string(vulkan.raw_format_count) + ",\n";
  document += "    \"min_image_count\": " + std::to_string(vulkan.min_image_count) + ",\n";
  document += "    \"max_image_count\": " + std::to_string(vulkan.max_image_count) + ",\n";
  document += "    \"current_extent\": [" + std::to_string(vulkan.current_width) + ", " +
              std::to_string(vulkan.current_height) + "],\n";
  document += std::string("    \"hdr10\": ") + (vulkan.hdr10 ? "true" : "false") + ",\n";
  document += std::string("    \"display_p3\": ") + (vulkan.p3 ? "true" : "false") + ",\n";
  document += std::string("    \"extended_linear\": ") +
              (vulkan.extended_linear ? "true" : "false") + ",\n";
  document += std::string("    \"ten_bit_format\": ") + (vulkan.ten_bit ? "true" : "false") + ",\n";
  document += "    \"formats\": " + vulkan.formats_json + ",\n";
  document += "    \"color_spaces\": " + vulkan.color_spaces_json + "\n";
  document += "  },\n";

  std::vector<std::string> output_items;
  for (const DxgiOutput& output : dxgi.outputs) {
    char buffer[1024] = {};
    std::snprintf(buffer, sizeof(buffer),
                  "    {\"output\": \"%s\", \"attached\": %s, \"bits_per_color\": %u, "
                  "\"current_color_space\": \"%s\", \"primaries\": \"%s\", "
                  "\"display_p3_primaries\": %s}",
                  JsonEscape(output.device_name).c_str(), output.attached ? "true" : "false",
                  output.bits_per_color, output.current_color_space.c_str(),
                  output.primaries.c_str(), output.display_p3_primaries ? "true" : "false");
    output_items.emplace_back(buffer);
  }
  document += "  \"dxgi\": {\n";
  document += std::string("    \"status\": \"") + (dxgi.available ? "ok" : "unavailable") + "\",\n";
  if (!dxgi.error.empty()) {
    document += "    \"error\": \"" + JsonEscape(dxgi.error) + "\",\n";
  }
  document += "    \"p3_color_space_enum\": \"absent\",\n";
  document += "    \"swapchain\": {\n";
  document +=
      std::string("      \"created\": ") + (dxgi.swapchain.created ? "true" : "false") + ",\n";
  if (!dxgi.swapchain.error.empty()) {
    document += "      \"error\": \"" + JsonEscape(dxgi.swapchain.error) + "\",\n";
  }
  document += "      \"format\": \"" + JsonEscape(dxgi.swapchain.format) + "\",\n";
  document += std::string("      \"sdr\": ") + (dxgi.swapchain.sdr ? "true" : "false") + ",\n";
  document += std::string("      \"scrgb\": ") + (dxgi.swapchain.scrgb ? "true" : "false") + ",\n";
  document += std::string("      \"hdr10\": ") + (dxgi.swapchain.hdr10 ? "true" : "false") + ",\n";
  document +=
      std::string("      \"p2020_sdr\": ") + (dxgi.swapchain.p2020_sdr ? "true" : "false") + ",\n";
  document += std::string("      \"hlg\": ") + (dxgi.swapchain.hlg ? "true" : "false") + "\n";
  document += "    },\n";
  document += "    \"outputs\": [\n";
  for (size_t index = 0; index < output_items.size(); ++index) {
    document += output_items[index] + (index + 1 == output_items.size() ? "\n" : ",\n");
  }
  document += "    ]\n";
  document += "  },\n";

  bool any_p3_primaries = false;
  for (const DxgiOutput& output : dxgi.outputs) {
    any_p3_primaries = any_p3_primaries || output.display_p3_primaries;
  }
  const bool any_hdr10 = dxgi.swapchain.hdr10;
  const bool any_scrgb = dxgi.swapchain.scrgb;
  document += "  \"verdict\": {\n";
  document += std::string("    \"direct_vulkan_hdr10\": \"") +
              (vulkan.hdr10 ? "present" : "absent") + "\",\n";
  document += std::string("    \"direct_vulkan_display_p3\": \"") +
              (vulkan.p3 ? "present" : "absent") + "\",\n";
  document += std::string("    \"direct_vulkan_extended_linear\": \"") +
              (vulkan.extended_linear ? "present" : "absent") + "\",\n";
  document += std::string("    \"dxgi_p3_color_space\": \"absent\",\n");
  document += std::string("    \"dxgi_display_p3_primaries\": ") +
              (any_p3_primaries ? "true" : "false") + ",\n";
  document +=
      std::string("    \"dxgi_hdr10_present_support\": ") + (any_hdr10 ? "true" : "false") + ",\n";
  document +=
      std::string("    \"dxgi_scrgb_present_support\": ") + (any_scrgb ? "true" : "false") + ",\n";
  document += "    \"hdr10_present_verified\": false,\n";
  document += "    \"p3_present_verified\": false,\n";
  document += "    \"note\": \"extended-linear/scRGB is not counted as Display P3\"\n";
  document += "  }\n}\n";

  const std::string path = "build/debug/color_space/windows_probe.json";
  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    std::fprintf(stderr, "windows color probe: cannot write %s\n", path.c_str());
    return false;
  }
  const size_t written = std::fwrite(document.data(), 1, document.size(), file);
  std::fclose(file);
  if (written != document.size()) {
    std::fprintf(stderr, "windows color probe: short write %s\n", path.c_str());
    return false;
  }
  std::printf("windows color probe: %s\n", path.c_str());
  return true;
}

}  // namespace

int main() {
  const char* window_state = "created";
  WNDCLASSA window_class = {};
  window_class.lpfnWndProc = DefWindowProcA;
  window_class.hInstance = GetModuleHandleA(nullptr);
  window_class.lpszClassName = "WenyiColorProbeWindow";
  if (RegisterClassA(&window_class) == 0) {
    window_state = "register-failed";
  }
  HWND window = CreateWindowExA(0, window_class.lpszClassName, "wenyi color probe",
                                WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 320, 200,
                                nullptr, nullptr, window_class.hInstance, nullptr);
  if (window == nullptr) {
    window_state = "create-failed";
  } else {
    ShowWindow(window, SW_SHOW);
    UpdateWindow(window);
    MSG message = {};
    while (PeekMessageA(&message, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&message);
      DispatchMessageA(&message);
    }
  }

  const VulkanProbe vulkan = ProbeVulkan(window);
  const DxgiProbe dxgi = ProbeDxgi(window);
  if (window != nullptr) {
    DestroyWindow(window);
  }
  UnregisterClassA(window_class.lpszClassName, window_class.hInstance);

  const bool written = WriteJson(vulkan, dxgi, window_state);
  const bool any_probe = vulkan.available || dxgi.available;
  if (!written) {
    return 1;
  }
  if (!any_probe) {
    std::printf("windows color probe skipped: no Vulkan loader or DXGI output\n");
    return 77;
  }
  bool any_p3_primaries = false;
  for (const DxgiOutput& output : dxgi.outputs) {
    any_p3_primaries = any_p3_primaries || output.display_p3_primaries;
  }
  std::printf(
      "windows color probe ok: window=%s vulkan=%s formats=%u hdr10=%s p3=%s extended=%s "
      "dxgi_outputs=%zu dxgi_p3=absent dxgi_primaries_p3=%s dxgi_hdr10=%s dxgi_scrgb=%s\n",
      window_state, vulkan.available ? "ok" : "unavailable", vulkan.format_count,
      vulkan.hdr10 ? "present" : "absent", vulkan.p3 ? "present" : "absent",
      vulkan.extended_linear ? "present" : "absent", dxgi.outputs.size(),
      any_p3_primaries ? "yes" : "no", dxgi.swapchain.hdr10 ? "yes" : "no",
      dxgi.swapchain.scrgb ? "yes" : "no");
  std::fflush(stdout);
  return 0;
}
