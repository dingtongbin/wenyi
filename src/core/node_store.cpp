// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <algorithm>
#include <cassert>
#include <new>
#include <utility>

#include "wenyi/wenyi.h"

namespace wenyi {

Node* NodeStore::At(uint32_t index) {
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

const Node* NodeStore::At(uint32_t index) const { return const_cast<NodeStore*>(this)->At(index); }

wy_node NodeStore::MakeHandle(uint32_t index, uint32_t generation) const {
  return (static_cast<uint64_t>(generation) << 32) | static_cast<uint64_t>(index + 1);
}

bool NodeStore::Decode(wy_node handle, uint32_t* index, uint32_t* generation) const {
  if (handle == 0) {
    return false;
  }
  const uint32_t raw_index = static_cast<uint32_t>(handle & 0xffffffffu);
  const uint32_t raw_generation = static_cast<uint32_t>(handle >> 32);
  if (raw_index == 0 || raw_generation == 0) {
    return false;
  }
  *index = raw_index - 1;
  *generation = raw_generation;
  return true;
}

Node* NodeStore::Get(wy_node handle) {
  uint32_t index = 0;
  uint32_t generation = 0;
  if (!Decode(handle, &index, &generation)) {
    return nullptr;
  }
  Node* node = At(index);
  if (node == nullptr || !node->alive || node->generation != generation) {
    return nullptr;
  }
  return node;
}

const Node* NodeStore::Get(wy_node handle) const {
  return const_cast<NodeStore*>(this)->Get(handle);
}

wy_node NodeStore::Create(wy_node parent, wy_node_kind kind, const wy_style* style) {
  if (parent != 0 && Get(parent) == nullptr) {
    return 0;
  }

  uint32_t index = NodeStore::kInvalidIndex;
  if (!free_.empty()) {
    index = free_.back();
    free_.pop_back();
  } else {
    if (next_index_ == blocks_.size() * kBlockSize) {
      blocks_.push_back(std::make_unique<Node[]>(kBlockSize));
    }
    index = next_index_++;
  }

  Node* node = At(index);
  assert(node != nullptr);
  if (node == nullptr) {
    return 0;
  }

  const uint32_t generation = node->generation == 0 ? 1 : node->generation;
  *node = Node{};
  node->generation = generation;
  node->alive = true;
  node->parent = parent;
  node->kind = kind;
  wy_style_init(&node->style);
  wy_text_style_init(&node->text_style);
  if (style != nullptr) {
    node->style = *style;
    node->style.struct_size = sizeof(node->style);
  }
  node->id = MakeHandle(index, node->generation);
  ++alive_;

  if (parent == 0) {
    roots_.push_back(node->id);
    if (root_ == 0) {
      root_ = node->id;
    }
  } else {
    Node* parent_node = Get(parent);
    assert(parent_node != nullptr);
    if (parent_node != nullptr) {
      parent_node->children.push_back(node->id);
    }
  }
  return node->id;
}

void NodeStore::Destroy(wy_node handle) {
  Node* node = Get(handle);
  if (node == nullptr) {
    return;
  }

  std::vector<wy_node> children = node->children;
  for (wy_node child : children) {
    Destroy(child);
  }

  node = Get(handle);
  if (node == nullptr) {
    return;
  }
  const wy_node parent_handle = node->parent;
  if (parent_handle != 0) {
    Node* parent_node = Get(parent_handle);
    if (parent_node != nullptr) {
      auto it = std::find(parent_node->children.begin(), parent_node->children.end(), handle);
      if (it != parent_node->children.end()) {
        parent_node->children.erase(it);
      }
    }
  }

  const uint32_t index = static_cast<uint32_t>((handle & 0xffffffffu) - 1);
  node->alive = false;
  node->children.clear();
  node->text.clear();
  node->debug_name.clear();
  if (node->extras) {
    node->extras->canvas.clear();
  }
  node->parent = 0;
  node->id = 0;
  node->generation = node->generation == 0xffffffffu ? 1 : node->generation + 1;
  free_.push_back(index);
  --alive_;
  auto root_it = std::find(roots_.begin(), roots_.end(), handle);
  if (root_it != roots_.end()) {
    roots_.erase(root_it);
  }
  if (root_ == handle) {
    root_ = roots_.empty() ? 0 : roots_.front();
  }
}

void NodeStore::Clear() {
  blocks_.clear();
  free_.clear();
  roots_.clear();
  next_index_ = 0;
  root_ = 0;
  alive_ = 0;
}

}  // namespace wenyi
