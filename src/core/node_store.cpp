// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "core/internal.h"

#include <algorithm>
#include <cassert>
#include <new>
#include <utility>

#include "wenyi/wenyi.h"

namespace wenyi {

wy_node NodeStore::MakeHandle(uint32_t index, uint32_t generation) const {
  return (static_cast<uint64_t>(generation) << 32) | static_cast<uint64_t>(index + 1);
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
    // Reserve the dead-slot index list before the node becomes visible so
    // Destroy never allocates when returning the slot to the free list. Grow
    // geometrically so creating fresh slots does not allocate per node.
    const size_t needed = static_cast<size_t>(next_index_) + 1;
    if (free_.capacity() < needed) {
      size_t grown = free_.capacity() == 0 ? 16 : free_.capacity() * 2;
      if (grown < needed) {
        grown = needed;
      }
      free_.reserve(grown);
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
  wy_style_init(&node->style, sizeof(node->style));
  node->text_style = NodeTextStyle{};
  if (style != nullptr) {
    node->style = *style;
    node->style.struct_size = sizeof(node->style);
  }
  RefreshPaintFlags(*node);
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

  // Recursively erase children from the live child list without copying it;
  // destruction stays allocation-free after node creation.
  while (!node->children.empty()) {
    const wy_node child = node->children.front();
    Destroy(child);
    node = Get(handle);
    if (node == nullptr) {
      return;
    }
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
  node->extras.reset();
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
