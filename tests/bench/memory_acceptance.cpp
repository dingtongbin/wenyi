// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <cstdint>
#include <cstdio>

#include "wenyi/wenyi.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

uint64_t ProcessRssBytes() {
#if defined(_WIN32)
  // MinGW's psapi headers expose the counters through a version-dependent
  // typedef; mirror the documented layout so the field names stay stable.
  struct Counters {
    DWORD cb;
    DWORD page_fault_count;
    SIZE_T peak_working_set_size;
    SIZE_T working_set_size;
    SIZE_T quota_peak_paged_pool_usage;
    SIZE_T quota_paged_pool_usage;
    SIZE_T quota_peak_non_paged_pool_usage;
    SIZE_T quota_non_paged_pool_usage;
    SIZE_T pagefile_usage;
    SIZE_T peak_pagefile_usage;
  };
  using QueryMemory = BOOL(WINAPI*)(HANDLE, void*, DWORD);
  HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
  auto query = kernel == nullptr ? nullptr
                                 : reinterpret_cast<QueryMemory>(reinterpret_cast<void*>(
                                       GetProcAddress(kernel, "K32GetProcessMemoryInfo")));
  if (query == nullptr) {
    HMODULE psapi = LoadLibraryW(L"psapi.dll");
    query = psapi == nullptr ? nullptr
                             : reinterpret_cast<QueryMemory>(reinterpret_cast<void*>(
                                   GetProcAddress(psapi, "GetProcessMemoryInfo")));
  }
  Counters counters = {};
  counters.cb = sizeof(counters);
  if (query != nullptr && query(GetCurrentProcess(), &counters, sizeof(counters))) {
    return static_cast<uint64_t>(counters.working_set_size);
  }
  return 0;
#else
  long pages = 0;
  long resident = 0;
  FILE* statm = std::fopen("/proc/self/statm", "r");
  if (statm == nullptr) {
    return 0;
  }
  if (std::fscanf(statm, "%ld %ld", &pages, &resident) != 2) {
    std::fclose(statm);
    return 0;
  }
  std::fclose(statm);
  return static_cast<uint64_t>(resident) * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
#endif
}

}  // namespace

int main() {
  constexpr int kNodes = 100000;
  constexpr uint64_t kBudgetBytes = 64ull * 1024ull * 1024ull;

  wy_config config = {};
  wy_config_init(&config);
  config.width = 640;
  config.height = 480;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  wy_context* ctx = wy_context_create(&config);
  if (ctx == nullptr) {
    std::fprintf(stderr, "memory acceptance context failed\n");
    return 1;
  }
  const uint64_t before = ProcessRssBytes();
  for (int index = 0; index < kNodes; ++index) {
    if (wy_box_create(ctx, wy_context_root(ctx), nullptr) == 0) {
      std::fprintf(stderr, "node allocation failed at %d\n", index);
      wy_context_destroy(ctx);
      return 1;
    }
  }
  const uint64_t after = ProcessRssBytes();
  wy_context_destroy(ctx);
  if (before == 0 || after == 0) {
    std::printf("memory acceptance skipped: RSS unavailable\n");
    return 77;
  }
  const uint64_t delta = after > before ? after - before : 0;
  if (delta > kBudgetBytes) {
    std::fprintf(stderr, "100k empty nodes exceeded memory budget: %llu > %llu bytes\n",
                 static_cast<unsigned long long>(delta),
                 static_cast<unsigned long long>(kBudgetBytes));
    return 1;
  }
  std::printf("memory acceptance ok: nodes=%d rss_delta_bytes=%llu budget_bytes=%llu\n", kNodes,
              static_cast<unsigned long long>(delta),
              static_cast<unsigned long long>(kBudgetBytes));
  return 0;
}
