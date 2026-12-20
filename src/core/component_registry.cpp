// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "core/component_runtime.h"
#include "wenyi/wenyi_components.h"

#if defined(__has_include)
#if __has_include("wenyi_build_config.h")
#include "wenyi_build_config.h"
#endif
#endif

#ifndef WENYI_ABI_BUILD_ID
#define WENYI_ABI_BUILD_ID "wenyi-0.1.0-cabi-family-local"
#endif
#ifndef WENYI_ABI_LOCK_HASH
#define WENYI_ABI_LOCK_HASH "0000000000000000000000000000000000000000000000000000000000000000"
#endif

namespace {

using wenyi::component_registry::ActionDef;
using wenyi::component_registry::DomainDef;
using wenyi::component_registry::EventDef;
using wenyi::component_registry::FeatureDef;
using wenyi::component_registry::MemberDef;
using wenyi::component_registry::NameDef;
using wenyi::component_registry::PropertyDef;
using wenyi::component_registry::QueryDef;
using wenyi::component_registry::StyleDef;
using wenyi::component_registry::TypeDef;

template <typename T>
constexpr uint32_t ArrayCount(const T& array) {
  return static_cast<uint32_t>(sizeof(array) / sizeof(array[0]));
}

wy_status ValidOutRecord(uint32_t struct_size, uint32_t minimum) {
  if (struct_size < minimum) {
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  return WY_OK;
}

void FillString(wy_str* out, const char* text, uint32_t flags) {
  out->len = text == nullptr ? 0u : static_cast<uint32_t>(std::strlen(text));
  out->flags = flags;
  out->data = text == nullptr ? "" : text;
}

template <typename T>
void CopyOutput(T* out, const T& temp) {
  const uint32_t caller = out->struct_size;
  const uint32_t written = std::min<uint32_t>(caller, static_cast<uint32_t>(sizeof(T)));
  std::memcpy(out, &temp, written);
  out->struct_size = written;
}

const MemberDef* FindMember(const MemberDef* entries, uint32_t count, uint32_t owner, uint32_t id,
                            uint32_t* out_flags) {
  for (uint32_t index = 0; index < count; ++index) {
    if (entries[index].owner == owner && entries[index].id == id) {
      if (out_flags != nullptr) {
        *out_flags = entries[index].flags;
      }
      return &entries[index];
    }
  }
  return nullptr;
}

uint32_t MemberCount(const MemberDef* entries, uint32_t count, uint32_t owner) {
  uint32_t result = 0;
  for (uint32_t index = 0; index < count; ++index) {
    if (entries[index].owner == owner) {
      ++result;
    }
  }
  return result;
}

const MemberDef* MemberAt(const MemberDef* entries, uint32_t count, uint32_t owner,
                          uint32_t index) {
  uint32_t seen = 0;
  for (uint32_t cursor = 0; cursor < count; ++cursor) {
    if (entries[cursor].owner != owner) {
      continue;
    }
    if (seen == index) {
      return &entries[cursor];
    }
    ++seen;
  }
  return nullptr;
}

const TypeDef* TypeAt(uint32_t index) {
  if (index >= ArrayCount(wenyi::component_registry::kTypes)) {
    return nullptr;
  }
  return &wenyi::component_registry::kTypes[index];
}

const TypeDef* TypeById(uint32_t id) {
  for (const auto& entry : wenyi::component_registry::kTypes) {
    if (entry.id == id) {
      return &entry;
    }
  }
  for (const auto& entry : wenyi::component_registry::kReservedTypes) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

const PropertyDef* PropertyById(uint32_t id) {
  for (const auto& entry : wenyi::component_registry::kProperties) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

const EventDef* EventById(uint32_t id) {
  for (const auto& entry : wenyi::component_registry::kEvents) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

const ActionDef* ActionById(uint32_t id) {
  for (const auto& entry : wenyi::component_registry::kActions) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

const QueryDef* QueryById(uint32_t id) {
  for (const auto& entry : wenyi::component_registry::kQueries) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

const FeatureDef* FeatureById(uint32_t id) {
  for (const auto& entry : wenyi::component_registry::kFeatures) {
    if (entry.bit == id) {
      return &entry;
    }
  }
  return nullptr;
}

const NameDef* NameAt(const NameDef* entries, uint32_t count, uint32_t index) {
  return index < count ? &entries[index] : nullptr;
}

const NameDef* NameById(const NameDef* entries, uint32_t count, uint32_t id) {
  for (uint32_t index = 0; index < count; ++index) {
    if (entries[index].id == id) {
      return &entries[index];
    }
  }
  return nullptr;
}

const StyleDef* StylePropertyById(uint32_t id) {
  for (const auto& entry : wenyi::component_registry::kStyleProperties) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

const DomainDef* DomainById(uint32_t id) {
  for (const auto& entry : wenyi::component_registry::kDomains) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

void FillMetadata(wy_metadata* out, uint32_t kind, uint32_t id, uint32_t owner, uint32_t flags,
                  uint32_t value_kind, uint32_t event_class, uint32_t base_type, const char* name,
                  int64_t min_i64, int64_t max_i64) {
  wy_metadata temp = {};
  temp.struct_size = WY_METADATA_MIN_SIZE;
  temp.kind = kind;
  temp.id = id;
  temp.owner = owner;
  temp.flags = flags;
  temp.value_kind = value_kind;
  temp.event_class = event_class;
  temp.base_type = base_type;
  FillString(&temp.name, name == nullptr ? "" : name, WY_STR_STATIC);
  FillString(&temp.description, "", WY_STR_STATIC);
  temp.min_i64 = min_i64;
  temp.max_i64 = max_i64;
  CopyOutput(out, temp);
}

struct KindView {
  uint32_t count = 0;
};

bool ValidateOwner(uint32_t kind, uint32_t owner) {
  switch (kind) {
    case WY_REGISTRY_TYPE:
      return owner == 0;
    case WY_REGISTRY_PROPERTY:
    case WY_REGISTRY_EVENT:
    case WY_REGISTRY_ACTION:
    case WY_REGISTRY_QUERY:
      if (owner == 0) {
        return true;
      }
      return TypeById(owner) != nullptr && ((owner >= 1 && owner <= 25) || owner == 27);
    case WY_REGISTRY_STYLE_PROPERTY:
    case WY_REGISTRY_STYLE_STATE:
      if (owner == 0) {
        return true;
      }
      return TypeById(owner) != nullptr && ((owner >= 1 && owner <= 25) || owner == 27);
    default:
      return owner == 0;
  }
}

wy_status KindCount(uint32_t kind, uint32_t owner, uint32_t* out_count) {
  if (out_count == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (!ValidateOwner(kind, owner)) {
    return WY_ERR_NOT_FOUND;
  }
  switch (kind) {
    case WY_REGISTRY_TYPE:
      *out_count = ArrayCount(wenyi::component_registry::kTypes);
      return WY_OK;
    case WY_REGISTRY_PROPERTY:
      *out_count = owner == 0
                       ? ArrayCount(wenyi::component_registry::kProperties)
                       : MemberCount(wenyi::component_registry::kTypeProps,
                                     ArrayCount(wenyi::component_registry::kTypeProps), owner);
      return WY_OK;
    case WY_REGISTRY_EVENT:
      *out_count = owner == 0
                       ? ArrayCount(wenyi::component_registry::kEvents)
                       : MemberCount(wenyi::component_registry::kTypeEvents,
                                     ArrayCount(wenyi::component_registry::kTypeEvents), owner);
      return WY_OK;
    case WY_REGISTRY_ACTION:
      *out_count = owner == 0
                       ? ArrayCount(wenyi::component_registry::kActions)
                       : MemberCount(wenyi::component_registry::kTypeActions,
                                     ArrayCount(wenyi::component_registry::kTypeActions), owner);
      return WY_OK;
    case WY_REGISTRY_QUERY:
      *out_count = owner == 0
                       ? ArrayCount(wenyi::component_registry::kQueries)
                       : MemberCount(wenyi::component_registry::kTypeQueries,
                                     ArrayCount(wenyi::component_registry::kTypeQueries), owner);
      return WY_OK;
    case WY_REGISTRY_STYLE_PROPERTY:
      *out_count = ArrayCount(wenyi::component_registry::kStyleProperties);
      return WY_OK;
    case WY_REGISTRY_STYLE_STATE:
      *out_count = ArrayCount(wenyi::component_registry::kStyleStates);
      return WY_OK;
    case WY_REGISTRY_A11Y_ROLE:
      *out_count = ArrayCount(wenyi::component_registry::kA11yRoles);
      return WY_OK;
    case WY_REGISTRY_CAPABILITY:
    case WY_REGISTRY_FEATURE:
      *out_count = ArrayCount(wenyi::component_registry::kFeatures);
      return WY_OK;
    case WY_REGISTRY_ANIMATION_CAPABILITY:
      *out_count = ArrayCount(wenyi::component_registry::kAnimationCapabilities);
      return WY_OK;
    case WY_REGISTRY_RESOURCE_3D:
      *out_count = ArrayCount(wenyi::component_registry::kResources3D);
      return WY_OK;
    case WY_REGISTRY_DOMAIN:
      *out_count = ArrayCount(wenyi::component_registry::kDomains);
      return WY_OK;
    default:
      return WY_ERR_INVALID_ARGUMENT;
  }
}

wy_status FillKindAt(uint32_t kind, uint32_t owner, uint32_t index, wy_metadata* out) {
  switch (kind) {
    case WY_REGISTRY_TYPE: {
      const TypeDef* entry = TypeAt(index);
      if (entry == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      FillMetadata(out, kind, entry->id, 0, entry->flags, WY_VALUE_NONE, UINT32_MAX,
                   entry->base_type, entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_PROPERTY: {
      const PropertyDef* entry = nullptr;
      uint32_t flags = 0;
      if (owner == 0) {
        if (index >= ArrayCount(wenyi::component_registry::kProperties)) {
          return WY_ERR_NOT_FOUND;
        }
        entry = &wenyi::component_registry::kProperties[index];
        flags = entry->flags;
      } else {
        const MemberDef* member =
            MemberAt(wenyi::component_registry::kTypeProps,
                     ArrayCount(wenyi::component_registry::kTypeProps), owner, index);
        if (member == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        entry = PropertyById(member->id);
        flags = member->flags;
        if (entry == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
      }
      int64_t minimum = entry->has_min ? static_cast<int64_t>(entry->min_f64) : 0;
      int64_t maximum = entry->has_max ? static_cast<int64_t>(entry->max_f64) : 0;
      FillMetadata(out, kind, entry->id, owner, flags, entry->value_kind, UINT32_MAX, 0,
                   entry->name, minimum, maximum);
      return WY_OK;
    }
    case WY_REGISTRY_EVENT: {
      const EventDef* entry = nullptr;
      uint32_t flags = 0;
      if (owner == 0) {
        if (index >= ArrayCount(wenyi::component_registry::kEvents)) {
          return WY_ERR_NOT_FOUND;
        }
        entry = &wenyi::component_registry::kEvents[index];
        flags = entry->flags;
      } else {
        const MemberDef* member =
            MemberAt(wenyi::component_registry::kTypeEvents,
                     ArrayCount(wenyi::component_registry::kTypeEvents), owner, index);
        if (member == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        entry = EventById(member->id);
        flags = member->flags;
        if (entry == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
      }
      FillMetadata(out, kind, entry->id, owner, flags, WY_VALUE_NONE, entry->event_class, 0,
                   entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_ACTION: {
      const ActionDef* entry = nullptr;
      uint32_t flags = 0;
      if (owner == 0) {
        if (index >= ArrayCount(wenyi::component_registry::kActions)) {
          return WY_ERR_NOT_FOUND;
        }
        entry = &wenyi::component_registry::kActions[index];
        flags = entry->flags;
      } else {
        const MemberDef* member =
            MemberAt(wenyi::component_registry::kTypeActions,
                     ArrayCount(wenyi::component_registry::kTypeActions), owner, index);
        if (member == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        entry = ActionById(member->id);
        flags = member->flags;
        if (entry == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
      }
      FillMetadata(out, kind, entry->id, owner, flags, entry->result_kind, UINT32_MAX, 0,
                   entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_QUERY: {
      const QueryDef* entry = nullptr;
      uint32_t flags = 0;
      if (owner == 0) {
        if (index >= ArrayCount(wenyi::component_registry::kQueries)) {
          return WY_ERR_NOT_FOUND;
        }
        entry = &wenyi::component_registry::kQueries[index];
        flags = entry->flags;
      } else {
        const MemberDef* member =
            MemberAt(wenyi::component_registry::kTypeQueries,
                     ArrayCount(wenyi::component_registry::kTypeQueries), owner, index);
        if (member == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        entry = QueryById(member->id);
        flags = member->flags;
        if (entry == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
      }
      FillMetadata(out, kind, entry->id, owner, flags, entry->result_kind, UINT32_MAX, 0,
                   entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_STYLE_PROPERTY: {
      const StyleDef* entry = index < ArrayCount(wenyi::component_registry::kStyleProperties)
                                  ? &wenyi::component_registry::kStyleProperties[index]
                                  : nullptr;
      if (entry == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      FillMetadata(out, kind, entry->id, owner,
                   owner == 0 ? 0u : static_cast<uint32_t>(WY_META_FLAG_TYPE_SPECIFIC),
                   entry->value_kind, UINT32_MAX, 0, entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_STYLE_STATE:
    case WY_REGISTRY_A11Y_ROLE:
    case WY_REGISTRY_ANIMATION_CAPABILITY:
    case WY_REGISTRY_RESOURCE_3D: {
      const NameDef* entries = nullptr;
      uint32_t count = 0;
      if (kind == WY_REGISTRY_STYLE_STATE) {
        entries = wenyi::component_registry::kStyleStates;
        count = ArrayCount(wenyi::component_registry::kStyleStates);
      } else if (kind == WY_REGISTRY_A11Y_ROLE) {
        entries = wenyi::component_registry::kA11yRoles;
        count = ArrayCount(wenyi::component_registry::kA11yRoles);
      } else if (kind == WY_REGISTRY_ANIMATION_CAPABILITY) {
        entries = wenyi::component_registry::kAnimationCapabilities;
        count = ArrayCount(wenyi::component_registry::kAnimationCapabilities);
      } else {
        entries = wenyi::component_registry::kResources3D;
        count = ArrayCount(wenyi::component_registry::kResources3D);
      }
      const NameDef* entry = NameAt(entries, count, index);
      if (entry == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      FillMetadata(
          out, kind, entry->id, owner,
          entry->flags | (owner == 0 ? 0u : static_cast<uint32_t>(WY_META_FLAG_TYPE_SPECIFIC)),
          WY_VALUE_NONE, UINT32_MAX, 0, entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_CAPABILITY:
    case WY_REGISTRY_FEATURE: {
      if (index >= ArrayCount(wenyi::component_registry::kFeatures)) {
        return WY_ERR_NOT_FOUND;
      }
      const FeatureDef& entry = wenyi::component_registry::kFeatures[index];
      FillMetadata(out, kind, entry.bit, 0, entry.supported ? 0 : WY_META_FLAG_RESERVED,
                   WY_VALUE_NONE, UINT32_MAX, 0, entry.name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_DOMAIN: {
      if (index >= ArrayCount(wenyi::component_registry::kDomains)) {
        return WY_ERR_NOT_FOUND;
      }
      const DomainDef& entry = wenyi::component_registry::kDomains[index];
      FillMetadata(out, kind, entry.id, 0, 0, WY_VALUE_NONE, UINT32_MAX, 0, entry.name, 0, 0);
      return WY_OK;
    }
    default:
      return WY_ERR_INVALID_ARGUMENT;
  }
}

wy_status FillKindGet(uint32_t kind, uint32_t owner, uint32_t id, wy_metadata* out) {
  switch (kind) {
    case WY_REGISTRY_TYPE: {
      if (owner != 0) {
        return WY_ERR_NOT_FOUND;
      }
      const TypeDef* entry = TypeById(id);
      if (entry == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      FillMetadata(out, kind, entry->id, 0, entry->flags, WY_VALUE_NONE, UINT32_MAX,
                   entry->base_type, entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_PROPERTY:
    case WY_REGISTRY_EVENT:
    case WY_REGISTRY_ACTION:
    case WY_REGISTRY_QUERY: {
      const MemberDef* entries = nullptr;
      uint32_t count = 0;
      if (kind == WY_REGISTRY_PROPERTY) {
        entries = wenyi::component_registry::kTypeProps;
        count = ArrayCount(wenyi::component_registry::kTypeProps);
      } else if (kind == WY_REGISTRY_EVENT) {
        entries = wenyi::component_registry::kTypeEvents;
        count = ArrayCount(wenyi::component_registry::kTypeEvents);
      } else if (kind == WY_REGISTRY_ACTION) {
        entries = wenyi::component_registry::kTypeActions;
        count = ArrayCount(wenyi::component_registry::kTypeActions);
      } else {
        entries = wenyi::component_registry::kTypeQueries;
        count = ArrayCount(wenyi::component_registry::kTypeQueries);
      }
      uint32_t flags = 0;
      if (owner != 0 && FindMember(entries, count, owner, id, &flags) == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      if (owner == 0) {
        const MemberDef* global = FindMember(entries, count, 0, id, &flags);
        if (global == nullptr) {
          // Global catalog membership is authored only for type owners; use the
          // property/event/action/query table directly.
          if (kind == WY_REGISTRY_PROPERTY) {
            const PropertyDef* entry = PropertyById(id);
            if (entry == nullptr) {
              return WY_ERR_NOT_FOUND;
            }
            flags = entry->flags;
          } else if (kind == WY_REGISTRY_EVENT) {
            const EventDef* entry = EventById(id);
            if (entry == nullptr) {
              return WY_ERR_NOT_FOUND;
            }
            flags = entry->flags;
          } else if (kind == WY_REGISTRY_ACTION) {
            const ActionDef* entry = ActionById(id);
            if (entry == nullptr) {
              return WY_ERR_NOT_FOUND;
            }
            flags = entry->flags;
          } else {
            const QueryDef* entry = QueryById(id);
            if (entry == nullptr) {
              return WY_ERR_NOT_FOUND;
            }
            flags = entry->flags;
          }
        }
      }
      if (kind == WY_REGISTRY_PROPERTY) {
        const PropertyDef* entry = PropertyById(id);
        if (entry == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        const int64_t minimum = entry->has_min ? static_cast<int64_t>(entry->min_f64) : 0;
        const int64_t maximum = entry->has_max ? static_cast<int64_t>(entry->max_f64) : 0;
        FillMetadata(out, kind, id, owner, flags, entry->value_kind, UINT32_MAX, 0, entry->name,
                     minimum, maximum);
      } else if (kind == WY_REGISTRY_EVENT) {
        const EventDef* entry = EventById(id);
        if (entry == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        FillMetadata(out, kind, id, owner, flags, WY_VALUE_NONE, entry->event_class, 0, entry->name,
                     0, 0);
      } else if (kind == WY_REGISTRY_ACTION) {
        const ActionDef* entry = ActionById(id);
        if (entry == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        FillMetadata(out, kind, id, owner, flags, entry->result_kind, UINT32_MAX, 0, entry->name, 0,
                     0);
      } else {
        const QueryDef* entry = QueryById(id);
        if (entry == nullptr) {
          return WY_ERR_NOT_FOUND;
        }
        FillMetadata(out, kind, id, owner, flags, entry->result_kind, UINT32_MAX, 0, entry->name, 0,
                     0);
      }
      return WY_OK;
    }
    case WY_REGISTRY_STYLE_PROPERTY: {
      const StyleDef* entry = StylePropertyById(id);
      if (entry == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      FillMetadata(out, kind, id, owner,
                   owner == 0 ? 0u : static_cast<uint32_t>(WY_META_FLAG_TYPE_SPECIFIC),
                   entry->value_kind, UINT32_MAX, 0, entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_STYLE_STATE:
    case WY_REGISTRY_A11Y_ROLE:
    case WY_REGISTRY_ANIMATION_CAPABILITY:
    case WY_REGISTRY_RESOURCE_3D: {
      const NameDef* entries = nullptr;
      uint32_t count = 0;
      if (kind == WY_REGISTRY_STYLE_STATE) {
        entries = wenyi::component_registry::kStyleStates;
        count = ArrayCount(wenyi::component_registry::kStyleStates);
      } else if (kind == WY_REGISTRY_A11Y_ROLE) {
        entries = wenyi::component_registry::kA11yRoles;
        count = ArrayCount(wenyi::component_registry::kA11yRoles);
      } else if (kind == WY_REGISTRY_ANIMATION_CAPABILITY) {
        entries = wenyi::component_registry::kAnimationCapabilities;
        count = ArrayCount(wenyi::component_registry::kAnimationCapabilities);
      } else {
        entries = wenyi::component_registry::kResources3D;
        count = ArrayCount(wenyi::component_registry::kResources3D);
      }
      const NameDef* entry = NameById(entries, count, id);
      if (entry == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      FillMetadata(
          out, kind, id, owner,
          entry->flags | (owner == 0 ? 0u : static_cast<uint32_t>(WY_META_FLAG_TYPE_SPECIFIC)),
          WY_VALUE_NONE, UINT32_MAX, 0, entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_CAPABILITY:
    case WY_REGISTRY_FEATURE: {
      const FeatureDef* entry = FeatureById(id);
      if (entry == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      FillMetadata(out, kind, id, 0, entry->supported ? 0 : WY_META_FLAG_RESERVED, WY_VALUE_NONE,
                   UINT32_MAX, 0, entry->name, 0, 0);
      return WY_OK;
    }
    case WY_REGISTRY_DOMAIN: {
      const DomainDef* entry = DomainById(id);
      if (entry == nullptr) {
        return WY_ERR_NOT_FOUND;
      }
      FillMetadata(out, kind, id, 0, 0, WY_VALUE_NONE, UINT32_MAX, 0, entry->name, 0, 0);
      return WY_OK;
    }
    default:
      return WY_ERR_INVALID_ARGUMENT;
  }
}

}  // namespace

extern "C" {

wy_status WY_CALL wy_abi_query(wy_abi_identity* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  const wy_status size_status = ValidOutRecord(out->struct_size, WY_ABI_IDENTITY_MIN_SIZE);
  if (size_status != WY_OK) {
    return size_status;
  }
  wy_abi_identity temp = {};
  temp.struct_size = WY_ABI_IDENTITY_MIN_SIZE;
  temp.abi_major = WY_VERSION_MAJOR;
  temp.abi_minor = WY_VERSION_MINOR;
  temp.abi_revision = WY_VERSION_PATCH;
  temp.feature_level = WY_ABI_FEATURE_LEVEL;
  temp.flags = 0;
  FillString(&temp.build_id, WENYI_ABI_BUILD_ID, WY_STR_STATIC);
  FillString(&temp.lock_hash, WENYI_ABI_LOCK_HASH, WY_STR_STATIC);
  for (const auto& feature : wenyi::component_registry::kFeatures) {
    if (feature.supported != 0) {
      temp.capabilities.words[feature.bit / 64u] |= UINT64_C(1) << (feature.bit % 64u);
    }
  }
  CopyOutput(out, temp);
  return WY_OK;
}

wy_status WY_CALL wy_abi_check(const wy_abi_request* request, wy_abi_report* out) {
  if (request == nullptr || out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (request->struct_size < WY_ABI_REQUEST_MIN_SIZE) {
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (out->struct_size < WY_ABI_REPORT_MIN_SIZE) {
    return WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (request->reserved[0] != 0 || request->reserved[1] != 0) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_abi_report temp = {};
  temp.struct_size = WY_ABI_REPORT_MIN_SIZE;
  temp.library_major = WY_VERSION_MAJOR;
  temp.library_minor = WY_VERSION_MINOR;
  temp.library_revision = WY_VERSION_PATCH;
  temp.library_feature_level = WY_ABI_FEATURE_LEVEL;
  for (const auto& feature : wenyi::component_registry::kFeatures) {
    if (feature.supported != 0) {
      temp.missing_features.words[feature.bit / 64u] &= ~(UINT64_C(1) << (feature.bit % 64u));
    }
  }
  wy_status status = WY_OK;
  if (request->abi_major != WY_VERSION_MAJOR) {
    status = WY_ERR_ABI_TOO_OLD;
  } else if (request->abi_minor > WY_VERSION_MINOR ||
             (request->abi_minor == WY_VERSION_MINOR && request->abi_revision > WY_VERSION_PATCH)) {
    status = WY_ERR_ABI_TOO_OLD;
  } else {
    for (uint32_t index = 0; index < 4; ++index) {
      const uint64_t supported = [&]() {
        uint64_t bits = 0;
        for (const auto& feature : wenyi::component_registry::kFeatures) {
          if (feature.supported != 0 && feature.bit / 64u == index) {
            bits |= UINT64_C(1) << (feature.bit % 64u);
          }
        }
        return bits;
      }();
      temp.missing_features.words[index] = request->required_features.words[index] & ~supported;
      if (temp.missing_features.words[index] != 0) {
        status = WY_ERR_ABI_FEATURE_MISSING;
      }
    }
  }
  temp.status = status;
  CopyOutput(out, temp);
  return status;
}

int32_t WY_CALL wy_abi_supports(uint64_t feature_bit) {
  if (feature_bit > 255) {
    return 0;
  }
  for (const auto& feature : wenyi::component_registry::kFeatures) {
    if (feature.bit == feature_bit) {
      return feature.supported != 0 ? 1 : 0;
    }
  }
  return 0;
}

wy_status WY_CALL wy_abi_build_id(wy_str* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  FillString(out, WENYI_ABI_BUILD_ID, WY_STR_STATIC);
  return WY_OK;
}

wy_status WY_CALL wy_abi_lock_hash(wy_str* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  FillString(out, WENYI_ABI_LOCK_HASH, WY_STR_STATIC);
  return WY_OK;
}

wy_status WY_CALL wy_status_name(wy_status status, wy_str* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  FillString(out, wenyi::StatusName(status).data(), WY_STR_STATIC);
  return WY_OK;
}

wy_status WY_CALL wy_error_domain_name(int32_t domain, wy_str* out) {
  if (out == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  FillString(out, wenyi::DomainName(domain).data(), WY_STR_STATIC);
  return WY_OK;
}

wy_status WY_CALL wy_registry_count(uint32_t kind, uint32_t owner, uint32_t* out_count) {
  return KindCount(kind, owner, out_count);
}

wy_status WY_CALL wy_registry_at(uint32_t kind, uint32_t owner, uint32_t index, wy_metadata* out) {
  if (out == nullptr || out->struct_size < WY_METADATA_MIN_SIZE) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!ValidateOwner(kind, owner)) {
    return WY_ERR_NOT_FOUND;
  }
  return FillKindAt(kind, owner, index, out);
}

wy_status WY_CALL wy_registry_get(uint32_t kind, uint32_t owner, uint32_t id, wy_metadata* out) {
  if (out == nullptr || out->struct_size < WY_METADATA_MIN_SIZE) {
    return out == nullptr ? WY_ERR_INVALID_ARGUMENT : WY_ERR_ABI_STRUCT_TOO_SMALL;
  }
  if (!ValidateOwner(kind, owner)) {
    return WY_ERR_NOT_FOUND;
  }
  return FillKindGet(kind, owner, id, out);
}

wy_status WY_CALL wy_value_copy(wy_value* dst, const wy_value* src) {
  if (dst == nullptr || src == nullptr || src->struct_size < WY_VALUE_MIN_SIZE ||
      src->kind > WY_VALUE_OPAQUE) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if (dst->kind != WY_VALUE_NONE) {
    return WY_ERR_INVALID_STATE;
  }
  if (src->kind == WY_VALUE_OPAQUE && (src->handle == 0 || src->u64 > WY_VALUE_OPAQUE_MAX_BYTES ||
                                       (src->u64 != 0 && src->ptr == nullptr))) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  wy_value copy = *src;
  copy.struct_size = WY_VALUE_MIN_SIZE;
  copy.flags &= ~(WY_VALUE_FLAG_BORROWED | WY_VALUE_FLAG_OWNED);
  if (src->kind == WY_VALUE_STR) {
    if ((src->str.data == nullptr && src->str.len != 0) || src->str.len > (64u << 20)) {
      return WY_ERR_INVALID_ARGUMENT;
    }
    char* data = nullptr;
    if (src->str.len != 0) {
      data = static_cast<char*>(std::malloc(src->str.len));
      if (data == nullptr) {
        return WY_ERR_OUT_OF_MEMORY;
      }
      std::memcpy(data, src->str.data, src->str.len);
    }
    copy.str.data = data;
    copy.str.len = src->str.len;
    copy.str.flags = WY_STR_OWNED;
    copy.flags |= WY_VALUE_FLAG_OWNED;
  } else if (src->kind == WY_VALUE_OPAQUE) {
    void* data = nullptr;
    if (src->u64 != 0) {
      data = std::malloc(static_cast<size_t>(src->u64));
      if (data == nullptr) {
        return WY_ERR_OUT_OF_MEMORY;
      }
      std::memcpy(data, src->ptr, static_cast<size_t>(src->u64));
    }
    copy.ptr = data;
    copy.u64 = src->u64;
    copy.handle = src->handle;
    copy.flags |= WY_VALUE_FLAG_OWNED;
  }
  *dst = copy;
  return WY_OK;
}

wy_status WY_CALL wy_value_release(wy_value* value) {
  if (value == nullptr) {
    return WY_ERR_INVALID_ARGUMENT;
  }
  if ((value->flags & WY_VALUE_FLAG_OWNED) == 0) {
    return WY_ERR_INVALID_STATE;
  }
  if (value->kind == WY_VALUE_STR) {
    if ((value->str.flags & WY_STR_OWNED) == 0) {
      return WY_ERR_INVALID_STATE;
    }
    std::free(const_cast<char*>(value->str.data));
  } else if (value->kind == WY_VALUE_OPAQUE) {
    std::free(value->ptr);
  } else {
    return WY_ERR_INVALID_STATE;
  }
  std::memset(value, 0, sizeof(*value));
  value->struct_size = WY_VALUE_MIN_SIZE;
  value->kind = WY_VALUE_NONE;
  return WY_OK;
}

}  // extern "C"
