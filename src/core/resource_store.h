// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "wenyi/wenyi.h"

namespace wenyi {

// Generational pool shared by GPU-independent resources (mesh/material/texture).
// Handles use the same 32-bit index + 32-bit generation layout as nodes.
template <typename T>
class ResourceStore {
 public:
  explicit ResourceStore(uint32_t namespace_id = 0) : namespace_id_(namespace_id & 0x7u) {}
  ResourceStore(const ResourceStore&) = delete;
  ResourceStore& operator=(const ResourceStore&) = delete;

  T* Get(uint64_t handle) {
    uint32_t index = 0;
    uint32_t generation = 0;
    if (!Decode(handle, &index, &generation)) {
      return nullptr;
    }
    Slot* slot = At(index);
    if (slot == nullptr || !slot->alive || slot->generation != generation) {
      return nullptr;
    }
    return &slot->value;
  }

  const T* Get(uint64_t handle) const { return const_cast<ResourceStore*>(this)->Get(handle); }

  uint64_t Create(T value) {
    uint32_t index = 0;
    if (!free_.empty()) {
      index = free_.back();
      free_.pop_back();
    } else {
      if (next_index_ == blocks_.size() * kBlockSize) {
        blocks_.push_back(std::make_unique<Slot[]>(kBlockSize));
      }
      index = next_index_++;
    }

    Slot* slot = At(index);
    const uint32_t generation = slot->generation == 0 ? 1 : slot->generation;
    *slot = Slot{};
    slot->generation = generation;
    slot->alive = true;
    slot->value = std::move(value);
    ++alive_;
    return MakeHandle(index, generation);
  }

  void Destroy(uint64_t handle) {
    uint32_t index = 0;
    uint32_t generation = 0;
    if (!Decode(handle, &index, &generation)) {
      return;
    }
    Slot* slot = At(index);
    if (slot == nullptr || !slot->alive || slot->generation != generation) {
      return;
    }
    slot->alive = false;
    slot->value = T{};
    slot->generation = slot->generation == kMaxGeneration ? 1 : slot->generation + 1;
    free_.push_back(index);
    --alive_;
  }

  template <typename Fn>
  void ForEach(Fn&& fn) {
    for (uint32_t index = 0; index < next_index_; ++index) {
      Slot* slot = At(index);
      if (slot != nullptr && slot->alive) {
        fn(slot->value);
      }
    }
  }

  template <typename Fn>
  void ForEach(Fn&& fn) const {
    for (uint32_t index = 0; index < next_index_; ++index) {
      const Slot* slot = At(index);
      if (slot != nullptr && slot->alive) {
        fn(slot->value);
      }
    }
  }

  uint32_t AliveCount() const { return alive_; }

 private:
  static constexpr uint32_t kBlockSize = 128;
  // Upper 3 bits tag the owning resource kind so independent stores (texture,
  // font, mesh, material, instance) can never emit colliding numeric handles.
  static constexpr uint32_t kMaxGeneration = 0x1fffffffu;

  struct Slot {
    T value = {};
    uint32_t generation = 1;
    bool alive = false;
  };

  Slot* At(uint32_t index) {
    if (index >= next_index_) {
      return nullptr;
    }
    const uint32_t block = index / kBlockSize;
    const uint32_t offset = index % kBlockSize;
    if (block >= blocks_.size() || blocks_[block] == nullptr) {
      return nullptr;
    }
    return &blocks_[block][offset];
  }

  const Slot* At(uint32_t index) const { return const_cast<ResourceStore*>(this)->At(index); }

  uint64_t MakeHandle(uint32_t index, uint32_t generation) const {
    return (static_cast<uint64_t>(namespace_id_) << 61) |
           (static_cast<uint64_t>(generation & kMaxGeneration) << 32) |
           static_cast<uint64_t>(index + 1);
  }

  bool Decode(uint64_t handle, uint32_t* index, uint32_t* generation) const {
    if (handle == 0) {
      return false;
    }
    if (static_cast<uint32_t>(handle >> 61) != namespace_id_) {
      return false;
    }
    const uint32_t raw_index = static_cast<uint32_t>(handle & 0xffffffffu);
    const uint32_t raw_generation = static_cast<uint32_t>((handle >> 32) & kMaxGeneration);
    if (raw_index == 0 || raw_generation == 0) {
      return false;
    }
    *index = raw_index - 1;
    *generation = raw_generation;
    return true;
  }

  uint32_t namespace_id_ = 0;
  std::vector<std::unique_ptr<Slot[]>> blocks_;
  std::vector<uint32_t> free_;
  uint32_t next_index_ = 0;
  uint32_t alive_ = 0;
};

}  // namespace wenyi
