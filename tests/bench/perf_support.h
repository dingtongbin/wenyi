// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

// Replacement operator delete must stay out of line under GCC 15+
// -Wmismatched-new-delete: inlining std::free into standard allocator
// deallocation makes GCC diagnose the custom malloc/free pair as a
// mismatched new/delete. Keeping the deallocator out of line preserves
// allocation-counting behavior without suppressing warnings.
#if defined(__GNUC__) || defined(__clang__)
#define WY_BENCH_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define WY_BENCH_NOINLINE __declspec(noinline)
#else
#define WY_BENCH_NOINLINE
#endif

#ifndef WY_PERF_BUILD_TYPE
#define WY_PERF_BUILD_TYPE "unknown"
#endif

namespace wenyi_bench {

struct Percentiles {
  size_t count = 0;
  double p50 = 0.0;
  double p95 = 0.0;
  double p99 = 0.0;
  double max = 0.0;
  double mean = 0.0;
};

// Nearest-rank percentile over raw samples. No best-of selection: every
// measured frame contributes to the distribution.
inline double Percentile(const std::vector<double>& sorted, double percent) {
  if (sorted.empty()) {
    return 0.0;
  }
  const double position = (percent / 100.0) * static_cast<double>(sorted.size());
  size_t rank = static_cast<size_t>(std::ceil(position));
  rank = std::max<size_t>(rank, 1);
  rank = std::min(rank, sorted.size());
  return sorted[rank - 1];
}

inline Percentiles Summarize(std::vector<double> samples) {
  Percentiles result;
  result.count = samples.size();
  if (samples.empty()) {
    return result;
  }
  std::sort(samples.begin(), samples.end());
  result.p50 = Percentile(samples, 50.0);
  result.p95 = Percentile(samples, 95.0);
  result.p99 = Percentile(samples, 99.0);
  result.max = samples.back();
  double sum = 0.0;
  for (double value : samples) {
    sum += value;
  }
  result.mean = sum / static_cast<double>(samples.size());
  return result;
}

inline std::string JsonEscape(const std::string& value) {
  std::string escaped;
  escaped.reserve(value.size());
  for (char character : value) {
    switch (character) {
      case '\\':
        escaped += "\\\\";
        break;
      case '"':
        escaped += "\\\"";
        break;
      case '\n':
        escaped += "\\n";
        break;
      case '\r':
        escaped += "\\r";
        break;
      case '\t':
        escaped += "\\t";
        break;
      default:
        escaped += character;
        break;
    }
  }
  return escaped;
}

inline std::string Environ(const char* name, const char* fallback) {
  const char* value = std::getenv(name);
  return value != nullptr && value[0] != '\0' ? std::string(value) : std::string(fallback);
}

struct MachineInfo {
  std::string cpu;
  std::string os;
  std::string build;
  unsigned logical_processors = 0;
};

inline MachineInfo QueryMachine() {
  MachineInfo info;
  info.cpu = Environ("PROCESSOR_IDENTIFIER", Environ("CPU", "unknown").c_str());
  info.os = Environ("OS", "unknown");
  info.logical_processors = std::thread::hardware_concurrency();
  info.build = WY_PERF_BUILD_TYPE;
  return info;
}

inline void WriteMachineJson(std::ostream& out, const MachineInfo& machine) {
  out << "{\"cpu\":\"" << JsonEscape(machine.cpu)
      << "\",\"logical_processors\":" << machine.logical_processors << ",\"os\":\""
      << JsonEscape(machine.os) << "\",\"build\":\"" << JsonEscape(machine.build)
      << "\",\"timer\":\"std::chrono::steady_clock\"}";
}

inline void WritePercentilesJson(std::ostream& out, const Percentiles& values, const char* unit) {
  out << "{\"count\":" << values.count << ",\"p50_" << unit << "\":" << values.p50 << ",\"p95_"
      << unit << "\":" << values.p95 << ",\"p99_" << unit << "\":" << values.p99 << ",\"max_"
      << unit << "\":" << values.max << ",\"mean_" << unit << "\":" << values.mean << "}";
}

inline bool ReadJsonNumber(const std::string& text, const char* key, double* out) {
  if (out == nullptr) {
    return false;
  }
  const std::string needle = std::string("\"") + key + "\"";
  const size_t key_position = text.find(needle);
  if (key_position == std::string::npos) {
    return false;
  }
  const size_t colon = text.find(':', key_position + needle.size());
  if (colon == std::string::npos) {
    return false;
  }
  const char* begin = text.c_str() + colon + 1;
  char* end = nullptr;
  const double value = std::strtod(begin, &end);
  if (end == begin) {
    return false;
  }
  *out = value;
  return true;
}

inline std::string ReadTextFile(const char* path) {
  if (path == nullptr) {
    return {};
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return {};
  }
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

inline bool WriteTextFile(const char* path, const std::string& text) {
  if (path == nullptr || path[0] == '\0') {
    return true;
  }
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  out << text;
  return out.good();
}

// Returns true when the measured value stays within max_regression of the
// same-hardware baseline. A missing baseline is not a failure; the caller
// records that the absolute gate is the only active threshold.
inline bool CompareBaseline(const std::string& baseline_text, const char* key, double measured,
                            double max_regression, double* baseline_out) {
  double baseline = 0.0;
  if (baseline_out != nullptr) {
    *baseline_out = 0.0;
  }
  if (baseline_text.empty() || !ReadJsonNumber(baseline_text, key, &baseline) || baseline <= 0.0) {
    return true;
  }
  if (baseline_out != nullptr) {
    *baseline_out = baseline;
  }
  return measured <= baseline * (1.0 + max_regression);
}

}  // namespace wenyi_bench
