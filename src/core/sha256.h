// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Small standalone SHA-256 used by diagnostic bundles and diff manifests.
// It has no platform or library dependency and is deterministic across
// compilers and thread configurations.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace wenyi::diag {

class Sha256 {
 public:
  Sha256() { Reset(); }

  void Reset() {
    state_[0] = 0x6a09e667u;
    state_[1] = 0xbb67ae85u;
    state_[2] = 0x3c6ef372u;
    state_[3] = 0xa54ff53au;
    state_[4] = 0x510e527fu;
    state_[5] = 0x9b05688cu;
    state_[6] = 0x1f83d9abu;
    state_[7] = 0x5be0cd19u;
    total_bytes_ = 0;
    buffer_size_ = 0;
  }

  void Update(const void* data, size_t size) {
    if (data == nullptr || size == 0) {
      return;
    }
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    total_bytes_ += static_cast<uint64_t>(size);
    while (size > 0) {
      const size_t available = 64 - buffer_size_;
      const size_t take = size < available ? size : available;
      std::memcpy(buffer_ + buffer_size_, bytes, take);
      buffer_size_ += take;
      bytes += take;
      size -= take;
      if (buffer_size_ == 64) {
        Transform(buffer_);
        buffer_size_ = 0;
      }
    }
  }

  void Update(std::string_view text) { Update(text.data(), text.size()); }

  std::string FinalHex() {
    const uint64_t bit_count = total_bytes_ * 8u;
    const uint8_t padding = 0x80u;
    Update(&padding, 1);
    const uint8_t zero = 0;
    while (buffer_size_ != 56) {
      Update(&zero, 1);
    }
    uint8_t length[8] = {};
    for (uint32_t index = 0; index < 8; ++index) {
      length[7 - index] = static_cast<uint8_t>(bit_count >> (index * 8u));
    }
    Update(length, sizeof(length));
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(64);
    for (uint32_t word = 0; word < 8; ++word) {
      for (uint32_t byte = 0; byte < 4; ++byte) {
        const uint8_t value =
            static_cast<uint8_t>(state_[word] >> ((3u - byte) * 8u));
        out[word * 8u + byte * 2u] = kHex[value >> 4u];
        out[word * 8u + byte * 2u + 1u] = kHex[value & 0x0fu];
      }
    }
    return out;
  }

 private:
  static uint32_t RotateRight(uint32_t value, uint32_t bits) {
    return (value >> bits) | (value << (32u - bits));
  }

  static uint32_t LoadBigEndian(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0]) << 24u) |
           (static_cast<uint32_t>(data[1]) << 16u) |
           (static_cast<uint32_t>(data[2]) << 8u) |
           static_cast<uint32_t>(data[3]);
  }

  void Transform(const uint8_t* block) {
    static const uint32_t kRound[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
        0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
        0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
        0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
        0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
        0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
        0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
        0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
        0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
        0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

    uint32_t words[64] = {};
    for (uint32_t index = 0; index < 16; ++index) {
      words[index] = LoadBigEndian(block + index * 4u);
    }
    for (uint32_t index = 16; index < 64; ++index) {
      const uint32_t s0 = RotateRight(words[index - 15], 7) ^
                          RotateRight(words[index - 15], 18) ^
                          (words[index - 15] >> 3u);
      const uint32_t s1 = RotateRight(words[index - 2], 17) ^
                          RotateRight(words[index - 2], 19) ^
                          (words[index - 2] >> 10u);
      words[index] = words[index - 16] + s0 + words[index - 7] + s1;
    }

    uint32_t a = state_[0];
    uint32_t b = state_[1];
    uint32_t c = state_[2];
    uint32_t d = state_[3];
    uint32_t e = state_[4];
    uint32_t f = state_[5];
    uint32_t g = state_[6];
    uint32_t h = state_[7];

    for (uint32_t index = 0; index < 64; ++index) {
      const uint32_t s1 = RotateRight(e, 6) ^ RotateRight(e, 11) ^ RotateRight(e, 25);
      const uint32_t choose = (e & f) ^ (~e & g);
      const uint32_t temp1 = h + s1 + choose + kRound[index] + words[index];
      const uint32_t s0 = RotateRight(a, 2) ^ RotateRight(a, 13) ^ RotateRight(a, 22);
      const uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t temp2 = s0 + majority;
      h = g;
      g = f;
      f = e;
      e = d + temp1;
      d = c;
      c = b;
      b = a;
      a = temp1 + temp2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
  }

  uint32_t state_[8] = {};
  uint64_t total_bytes_ = 0;
  uint8_t buffer_[64] = {};
  size_t buffer_size_ = 0;
};

inline std::string Sha256Hex(std::string_view data) {
  Sha256 hash;
  hash.Update(data);
  return hash.FinalHex();
}

}  // namespace wenyi::diag
