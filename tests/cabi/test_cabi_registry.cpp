// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
// CABI-003 runtime content registry/introspection conformance target.
// Verifies ABI identity/feature negotiation, all registry kinds, all 29 live
// type metadata records (including View3D type 26, Term type 27, ContextMenu
// type 28 and MediaView type 29), metadata at/get parity, membership counts,
// capabilities, 2D animation capability metadata and WY_QUERY_SLOTS
// introspection through public C ABI calls only.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <utility>

#include "test_harness.h"
#include "wenyi/wenyi.h"
#include "wenyi/wenyi_components.h"

namespace {

wy_context* MakeContext() {
  wy_config config = {};
  wy_config_init(&config);
  config.width = 320;
  config.height = 240;
  config.headless = 1;
  config.renderer = WY_RENDERER_SOFTWARE;
  return wy_context_create(&config);
}

std::string StrText(const wy_str& value) {
  return value.data == nullptr || value.len == 0 ? std::string()
                                                 : std::string(value.data, value.len);
}

wy_status GetMeta(uint32_t kind, uint32_t owner, uint32_t id, wy_metadata* out) {
  *out = {};
  out->struct_size = WY_METADATA_MIN_SIZE;
  return wy_registry_get(kind, owner, id, out);
}

wy_status AtMeta(uint32_t kind, uint32_t owner, uint32_t index, wy_metadata* out) {
  *out = {};
  out->struct_size = WY_METADATA_MIN_SIZE;
  return wy_registry_at(kind, owner, index, out);
}

bool SameMeta(const wy_metadata& left, const wy_metadata& right) {
  return left.struct_size == right.struct_size && left.kind == right.kind && left.id == right.id &&
         left.owner == right.owner && left.flags == right.flags &&
         left.value_kind == right.value_kind && left.event_class == right.event_class &&
         left.base_type == right.base_type && StrText(left.name) == StrText(right.name) &&
         StrText(left.description) == StrText(right.description) && left.min_i64 == right.min_i64 &&
         left.max_i64 == right.max_i64;
}

void CheckCatalogParity(uint32_t kind, uint32_t owner) {
  uint32_t count = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(kind, owner, &count), WY_OK);
  std::set<uint32_t> ids;
  for (uint32_t index = 0; index < count; ++index) {
    wy_metadata by_index = {};
    WY_TEST_CHECK_EQ(AtMeta(kind, owner, index, &by_index), WY_OK);
    WY_TEST_CHECK_EQ(by_index.struct_size, WY_METADATA_MIN_SIZE);
    WY_TEST_CHECK_EQ(by_index.kind, kind);
    WY_TEST_CHECK_EQ(by_index.owner, owner);
    WY_TEST_CHECK(ids.insert(by_index.id).second);
    WY_TEST_CHECK(!StrText(by_index.name).empty());
    wy_metadata by_id = {};
    WY_TEST_CHECK_EQ(GetMeta(kind, owner, by_index.id, &by_id), WY_OK);
    WY_TEST_CHECK(SameMeta(by_index, by_id));
    if (index > 0) {
      wy_metadata previous = {};
      WY_TEST_CHECK_EQ(AtMeta(kind, owner, index - 1, &previous), WY_OK);
      WY_TEST_CHECK(previous.id < by_index.id);
    }
  }
  wy_metadata past_end = {};
  WY_TEST_CHECK_EQ(AtMeta(kind, owner, count, &past_end), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_registry_count(kind, owner, nullptr), WY_ERR_INVALID_ARGUMENT);
}

void TestAbiIdentity() {
  wy_abi_identity identity = {};
  identity.struct_size = WY_ABI_IDENTITY_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_query(&identity), WY_OK);
  WY_TEST_CHECK_EQ(identity.struct_size, WY_ABI_IDENTITY_MIN_SIZE);
  WY_TEST_CHECK_EQ(identity.abi_major, WY_VERSION_MAJOR);
  WY_TEST_CHECK_EQ(identity.abi_minor, WY_VERSION_MINOR);
  WY_TEST_CHECK_EQ(identity.abi_revision, WY_VERSION_PATCH);
  WY_TEST_CHECK_EQ(identity.feature_level, WY_ABI_FEATURE_LEVEL);
  WY_TEST_CHECK(StrText(identity.build_id).rfind("wenyi-0.1.0-cabi-family-", 0) == 0);
  const std::string lock_hash = StrText(identity.lock_hash);
  WY_TEST_CHECK_EQ(lock_hash.size(), 64u);
  for (char character : lock_hash) {
    WY_TEST_CHECK((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f'));
  }
  wy_str build_id = {};
  WY_TEST_CHECK_EQ(wy_abi_build_id(&build_id), WY_OK);
  WY_TEST_CHECK(StrText(build_id) == StrText(identity.build_id));
  wy_str lock_hash_out = {};
  WY_TEST_CHECK_EQ(wy_abi_lock_hash(&lock_hash_out), WY_OK);
  WY_TEST_CHECK(StrText(lock_hash_out) == lock_hash);
  WY_TEST_CHECK_EQ(wy_abi_query(nullptr), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_abi_build_id(nullptr), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_abi_lock_hash(nullptr), WY_ERR_INVALID_ARGUMENT);
  wy_abi_identity too_small = {};
  too_small.struct_size = WY_ABI_IDENTITY_MIN_SIZE - 1;
  WY_TEST_CHECK_EQ(wy_abi_query(&too_small), WY_ERR_ABI_STRUCT_TOO_SMALL);

  const uint64_t supported_bits =
      (UINT64_C(1) << WY_FEATURE_COMPONENT_RUNTIME) | (UINT64_C(1) << WY_FEATURE_CONTENT_REGISTRY) |
      (UINT64_C(1) << WY_FEATURE_STYLE_PRIMITIVES) | (UINT64_C(1) << WY_FEATURE_TEXT_INPUT) |
      (UINT64_C(1) << WY_FEATURE_COMPONENT_SUBSCRIPTIONS) |
      (UINT64_C(1) << WY_FEATURE_2D_ANIMATION) | (UINT64_C(1) << WY_FEATURE_3D);
  WY_TEST_CHECK_EQ(identity.capabilities.words[0], supported_bits);
  for (uint32_t word = 1; word < 4; ++word) {
    WY_TEST_CHECK_EQ(identity.capabilities.words[word], 0u);
  }
  for (uint32_t bit = 0; bit <= 10; ++bit) {
    const bool expected = (supported_bits & (UINT64_C(1) << bit)) != 0;
    WY_TEST_CHECK_EQ(wy_abi_supports(bit), expected ? 1 : 0);
  }
  WY_TEST_CHECK_EQ(wy_abi_supports(255), 0);
  WY_TEST_CHECK_EQ(wy_abi_supports(256), 0);

  wy_abi_request request = {};
  request.struct_size = WY_ABI_REQUEST_MIN_SIZE;
  request.abi_major = WY_VERSION_MAJOR;
  request.abi_minor = WY_VERSION_MINOR;
  request.abi_revision = WY_VERSION_PATCH;
  request.required_features.words[0] = supported_bits;
  wy_abi_report report = {};
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_OK);
  WY_TEST_CHECK_EQ(report.status, WY_OK);
  WY_TEST_CHECK_EQ(report.library_major, WY_VERSION_MAJOR);
  WY_TEST_CHECK_EQ(report.library_minor, WY_VERSION_MINOR);
  WY_TEST_CHECK_EQ(report.library_revision, WY_VERSION_PATCH);
  WY_TEST_CHECK_EQ(report.library_feature_level, WY_ABI_FEATURE_LEVEL);
  WY_TEST_CHECK_EQ(report.missing_features.words[0], 0u);

  request.abi_minor = WY_VERSION_MINOR + 1;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_TOO_OLD);
  WY_TEST_CHECK_EQ(report.status, WY_ERR_ABI_TOO_OLD);
  request.abi_minor = WY_VERSION_MINOR;
  request.abi_revision = WY_VERSION_PATCH + 1;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_TOO_OLD);
  request.abi_revision = WY_VERSION_PATCH;
  request.abi_major = WY_VERSION_MAJOR + 1;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_TOO_OLD);
  request.abi_major = WY_VERSION_MAJOR;
  request.required_features.words[0] = UINT64_C(1) << WY_FEATURE_DIAGNOSTICS;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_FEATURE_MISSING);
  WY_TEST_CHECK_EQ(report.status, WY_ERR_ABI_FEATURE_MISSING);
  WY_TEST_CHECK((report.missing_features.words[0] & (UINT64_C(1) << WY_FEATURE_DIAGNOSTICS)) != 0);
  request.required_features.words[0] = UINT64_C(1) << WY_FEATURE_3D;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_OK);
  request.required_features.words[0] = UINT64_C(1) << WY_FEATURE_CONTEXT_POST;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_FEATURE_MISSING);
  WY_TEST_CHECK_EQ(wy_abi_check(nullptr, &report), WY_ERR_INVALID_ARGUMENT);
  request.required_features.words[0] = 0;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, nullptr), WY_ERR_INVALID_ARGUMENT);
  request.struct_size = WY_ABI_REQUEST_MIN_SIZE - 1;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_STRUCT_TOO_SMALL);
  request.struct_size = WY_ABI_REQUEST_MIN_SIZE;
  request.reserved[0] = 1;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_INVALID_ARGUMENT);
  request.reserved[0] = 0;
  report.struct_size = WY_ABI_REPORT_MIN_SIZE - 1;
  WY_TEST_CHECK_EQ(wy_abi_check(&request, &report), WY_ERR_ABI_STRUCT_TOO_SMALL);

  const std::pair<wy_status, const char*> statuses[] = {
      {WY_OK, "ok"},
      {WY_ERR_INVALID_ARGUMENT, "invalid_argument"},
      {WY_ERR_INVALID_HANDLE, "invalid_handle"},
      {WY_ERR_OUT_OF_MEMORY, "out_of_memory"},
      {WY_ERR_GPU, "gpu"},
      {WY_ERR_IO, "io"},
      {WY_ERR_UNSUPPORTED, "unsupported"},
      {WY_ERR_INVALID_STATE, "invalid_state"},
      {WY_ERR_WRONG_THREAD, "wrong_thread"},
      {WY_ERR_REENTRANT, "reentrant"},
      {WY_ERR_BUSY, "busy"},
      {WY_ERR_TIMEOUT, "timeout"},
      {WY_ERR_CANCELED, "canceled"},
      {WY_ERR_ABI_TOO_OLD, "abi_too_old"},
      {WY_ERR_ABI_STRUCT_TOO_SMALL, "abi_struct_too_small"},
      {WY_ERR_ABI_FEATURE_MISSING, "abi_feature_missing"},
      {WY_ERR_DEVICE_LOST, "device_lost"},
      {WY_ERR_SUSPENDED, "suspended"},
      {WY_ERR_NOT_FOUND, "not_found"},
      {WY_ERR_ALREADY_EXISTS, "already_exists"},
      {WY_ERR_LIMIT, "limit"},
      {WY_ERR_READ_ONLY, "read_only"},
      {WY_ERR_SECURE, "secure"},
      {WY_ERR_DENIED, "denied"},
      {WY_ERR_PLATFORM, "platform"},
      {WY_ERR_QUERY, "query"},
  };
  for (const auto& entry : statuses) {
    wy_str name = {};
    WY_TEST_CHECK_EQ(wy_status_name(entry.first, &name), WY_OK);
    WY_TEST_CHECK(StrText(name) == entry.second);
  }
  wy_str unknown_name = {};
  WY_TEST_CHECK_EQ(wy_status_name(static_cast<wy_status>(-999), &unknown_name), WY_OK);
  WY_TEST_CHECK(StrText(unknown_name) == "unknown");
  WY_TEST_CHECK_EQ(wy_status_name(WY_OK, nullptr), WY_ERR_INVALID_ARGUMENT);

  const char* domains[] = {"unknown", "abi",      "argument",  "state",     "memory",      "io",
                           "gpu",     "platform", "component", "query",     "resource",    "a11y",
                           "style",   "data",     "dialog",    "animation", "diagnostics", "3d"};
  for (int32_t domain = 0; domain <= 17; ++domain) {
    wy_str name = {};
    WY_TEST_CHECK_EQ(wy_error_domain_name(domain, &name), WY_OK);
    WY_TEST_CHECK(StrText(name) == domains[domain]);
  }
  wy_str unknown_domain = {};
  WY_TEST_CHECK_EQ(wy_error_domain_name(99, &unknown_domain), WY_OK);
  WY_TEST_CHECK(StrText(unknown_domain) == "unknown");
  WY_TEST_CHECK_EQ(wy_error_domain_name(WY_DOMAIN_ABI, nullptr), WY_ERR_INVALID_ARGUMENT);
}

void TestTypesAndReservedMetadata() {
  const char* expected_names[31] = {
      "",       "Component", "Button",      "IconButton",   "Checkbox",    "Radio",
      "Toggle", "Range",     "Input",       "TextArea",     "ScrollArea",  "Scrollbar",
      "List",   "Text",      "ProgressBar", "Spinner",      "Badge",       "Divider",
      "Spacer", "Tooltip",   "Modal",       "Notification", "FocusScope",  "Row",
      "Column", "Container", "View3D",      "Term",         "ContextMenu", "MediaView",
      "Popup"};
  const uint32_t expected_ids[30] = {1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                     16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30};
  uint32_t count = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_TYPE, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 30u);
  CheckCatalogParity(WY_REGISTRY_TYPE, 0);
  for (uint32_t index = 0; index < 30; ++index) {
    wy_metadata meta = {};
    WY_TEST_CHECK_EQ(AtMeta(WY_REGISTRY_TYPE, 0, index, &meta), WY_OK);
    const uint32_t expected_id = expected_ids[index];
    WY_TEST_CHECK_EQ(meta.id, expected_id);
    WY_TEST_CHECK_EQ(meta.name.len,
                     static_cast<uint32_t>(std::strlen(expected_names[expected_id])));
    WY_TEST_CHECK(StrText(meta.name) == expected_names[expected_id]);
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_IMPLEMENTED) != 0);
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_RESERVED) == 0);
    WY_TEST_CHECK_EQ(meta.base_type, expected_id == 1 ? 0u : 1u);
    WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_NONE));
    WY_TEST_CHECK_EQ(meta.event_class, UINT32_MAX);
  }
  wy_metadata view3d = {};
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_TYPE, 0, WY_TYPE_VIEW3D, &view3d), WY_OK);
  WY_TEST_CHECK_EQ(view3d.id, 26u);
  WY_TEST_CHECK(StrText(view3d.name) == "View3D");
  WY_TEST_CHECK((view3d.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK((view3d.flags & WY_META_FLAG_RESERVED) == 0);
  WY_TEST_CHECK_EQ(view3d.base_type, 1u);
  wy_metadata term = {};
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_TYPE, 0, WY_TYPE_TERM, &term), WY_OK);
  WY_TEST_CHECK_EQ(term.id, 27u);
  WY_TEST_CHECK(StrText(term.name) == "Term");
  WY_TEST_CHECK((term.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK((term.flags & WY_META_FLAG_RESERVED) == 0);
  WY_TEST_CHECK_EQ(term.base_type, 1u);
  wy_metadata media = {};
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_TYPE, 0, WY_TYPE_MEDIA_VIEW, &media), WY_OK);
  WY_TEST_CHECK_EQ(media.id, 29u);
  WY_TEST_CHECK(StrText(media.name) == "MediaView");
  WY_TEST_CHECK((media.flags & WY_META_FLAG_IMPLEMENTED) != 0);
  WY_TEST_CHECK((media.flags & WY_META_FLAG_RESERVED) == 0);
  WY_TEST_CHECK_EQ(media.base_type, 1u);
  wy_metadata missing = {};
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_TYPE, 0, 0, &missing), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_TYPE, 0, 31, &missing), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_TYPE, 1, 1, &missing), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(AtMeta(WY_REGISTRY_TYPE, 0, 30, &missing), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, 1, nullptr), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_registry_at(WY_REGISTRY_TYPE, 0, 0, nullptr), WY_ERR_INVALID_ARGUMENT);
  wy_metadata too_small = {};
  too_small.struct_size = WY_METADATA_MIN_SIZE - 1;
  WY_TEST_CHECK_EQ(wy_registry_get(WY_REGISTRY_TYPE, 0, 1, &too_small),
                   WY_ERR_ABI_STRUCT_TOO_SMALL);
  too_small.struct_size = WY_METADATA_MIN_SIZE - 1;
  WY_TEST_CHECK_EQ(wy_registry_at(WY_REGISTRY_TYPE, 0, 0, &too_small), WY_ERR_ABI_STRUCT_TOO_SMALL);
  uint32_t invalid_count = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_TYPE, 0, nullptr), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_registry_count(0, 0, &invalid_count), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(wy_registry_count(99, 0, &invalid_count), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(GetMeta(99, 0, 1, &missing), WY_ERR_INVALID_ARGUMENT);
}

void TestPropertyEventActionQueryCatalogs() {
  const uint32_t expected_ids[30] = {1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                     16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30};
  const uint32_t common_props[] = {WY_PROP_VISIBLE,          WY_PROP_ENABLED,
                                   WY_PROP_FOCUSABLE,        WY_PROP_FOCUSED,
                                   WY_PROP_DEBUG_NAME,       WY_PROP_STYLE_SCOPE,
                                   WY_PROP_TOOLTIP,          WY_PROP_CURSOR,
                                   WY_PROP_OPACITY,          WY_PROP_STYLE,
                                   WY_PROP_LAYOUT_RECT,      WY_PROP_BOUNDS,
                                   WY_PROP_LIFECYCLE_STATE,  WY_PROP_EXPANDED,
                                   WY_PROP_A11Y_ROLE,        WY_PROP_A11Y_NAME,
                                   WY_PROP_A11Y_DESCRIPTION, WY_PROP_A11Y_FLAGS,
                                   WY_PROP_A11Y_VALUE_NOW,   WY_PROP_CONTEXT_MENU,
                                   WY_PROP_SELECTED,         WY_PROP_COMPOSITE_ITEM_KEY};
  const uint32_t common_events[] = {WY_EVENT_FOCUS_CHANGED, WY_COMPONENT_EVENT_ANIMATION_COMPLETED};
  const uint32_t common_actions[] = {WY_ACTION_FOCUS, WY_ACTION_BLUR};
  const uint32_t common_queries[] = {WY_QUERY_INFO,     WY_QUERY_LAYOUT,         WY_QUERY_BOUNDS,
                                     WY_QUERY_A11Y,     WY_QUERY_COMPUTED_STYLE, WY_QUERY_STYLE,
                                     WY_QUERY_CHILDREN, WY_QUERY_PARENT,         WY_QUERY_STATE,
                                     WY_QUERY_SLOTS,    WY_QUERY_STYLE_STATE};

  CheckCatalogParity(WY_REGISTRY_PROPERTY, 0);
  CheckCatalogParity(WY_REGISTRY_EVENT, 0);
  CheckCatalogParity(WY_REGISTRY_ACTION, 0);
  CheckCatalogParity(WY_REGISTRY_QUERY, 0);

  uint32_t global_properties = 0;
  uint32_t global_events = 0;
  uint32_t global_actions = 0;
  uint32_t global_queries = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_PROPERTY, 0, &global_properties), WY_OK);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_EVENT, 0, &global_events), WY_OK);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_ACTION, 0, &global_actions), WY_OK);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_QUERY, 0, &global_queries), WY_OK);
  WY_TEST_CHECK(global_properties > 100u);
  WY_TEST_CHECK(global_events > 40u);
  WY_TEST_CHECK(global_actions > 40u);
  WY_TEST_CHECK(global_queries > 40u);

  /* Global property metadata carries numeric bounds on both get and at. */
  wy_metadata opacity = {};
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 0, WY_PROP_OPACITY, &opacity), WY_OK);
  WY_TEST_CHECK_EQ(opacity.value_kind, static_cast<uint32_t>(WY_VALUE_F64));
  WY_TEST_CHECK_EQ(opacity.min_i64, 0);
  WY_TEST_CHECK_EQ(opacity.max_i64, 1);
  WY_TEST_CHECK((opacity.flags & WY_META_FLAG_CLAMPED) != 0);

  for (uint32_t type : expected_ids) {
    CheckCatalogParity(WY_REGISTRY_PROPERTY, type);
    CheckCatalogParity(WY_REGISTRY_EVENT, type);
    CheckCatalogParity(WY_REGISTRY_ACTION, type);
    CheckCatalogParity(WY_REGISTRY_QUERY, type);
    for (uint32_t prop : common_props) {
      wy_metadata meta = {};
      WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, type, prop, &meta), WY_OK);
      WY_TEST_CHECK_EQ(meta.owner, type);
    }
    for (uint32_t event : common_events) {
      wy_metadata meta = {};
      WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, type, event, &meta), WY_OK);
      WY_TEST_CHECK_EQ(meta.owner, type);
    }
    for (uint32_t action : common_actions) {
      wy_metadata meta = {};
      WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, type, action, &meta), WY_OK);
      WY_TEST_CHECK_EQ(meta.owner, type);
    }
    for (uint32_t query : common_queries) {
      wy_metadata meta = {};
      WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, type, query, &meta), WY_OK);
      WY_TEST_CHECK_EQ(meta.owner, type);
    }
    wy_metadata missing = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, type, 0xF000, &missing), WY_ERR_NOT_FOUND);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, type, 0xF000, &missing), WY_ERR_NOT_FOUND);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, type, 0xF000, &missing), WY_ERR_NOT_FOUND);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, type, 0xF000, &missing), WY_ERR_NOT_FOUND);
  }
  wy_metadata missing = {};
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 31, WY_PROP_OPACITY, &missing), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 31, WY_EVENT_FOCUS_CHANGED, &missing),
                   WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_ANCHOR, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.owner, 30u);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_COLLISION_PADDING, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.value_kind, static_cast<uint32_t>(WY_VALUE_F64));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_ARROW_SIZE, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.value_kind, static_cast<uint32_t>(WY_VALUE_F64));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_MATCH_ANCHOR_WIDTH, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.value_kind, static_cast<uint32_t>(WY_VALUE_BOOL));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_OVERLAY_RTL, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_OVERLAY_Z, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.value_kind, static_cast<uint32_t>(WY_VALUE_I64));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_CLOSE_ON_FOCUS_LOSS, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_SCROLL_LOCK, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_RETURN_FOCUS_FALLBACK, &missing),
                   WY_OK);
  WY_TEST_CHECK_EQ(missing.value_kind, static_cast<uint32_t>(WY_VALUE_HANDLE));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_LAST_DISMISS_REASON, &missing), WY_OK);
  WY_TEST_CHECK((missing.flags & WY_META_FLAG_READ_ONLY) != 0);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_OVERLAY_INERT, &missing), WY_OK);
  WY_TEST_CHECK((missing.flags & WY_META_FLAG_READ_ONLY) != 0);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, 30, WY_ACTION_DISMISS_REASON, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, 30, WY_QUERY_OVERLAY_LAYER, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.value_kind, static_cast<uint32_t>(WY_VALUE_UNKNOWN));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, 30, WY_QUERY_OVERLAY_PLACEMENT, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 30, WY_EVENT_DISMISS_REQUESTED, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_LIFECYCLE));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 30, WY_PROP_TRIGGER, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.value_kind, static_cast<uint32_t>(WY_VALUE_HANDLE));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, 30, WY_ACTION_ATTACH_TRIGGER, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, 30, WY_ACTION_DETACH_TRIGGER, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 30, WY_EVENT_TRIGGER_CHANGED, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_LIFECYCLE));
  const uint32_t composite_props[] = {
      WY_PROP_COMPOSITE_ORIENTATION,      WY_PROP_COMPOSITE_LOOP,
      WY_PROP_COMPOSITE_SELECTION_MODE,   WY_PROP_COMPOSITE_FOLLOW_FOCUS,
      WY_PROP_COMPOSITE_FOLLOW_SELECTION, WY_PROP_COMPOSITE_RTL,
      WY_PROP_COMPOSITE_TYPEAHEAD,        WY_PROP_COMPOSITE_PAGE_STRIDE,
      WY_PROP_COMPOSITE_ACTIVE_INDEX};
  for (uint32_t prop : composite_props) {
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 22, prop, &missing), WY_OK);
    WY_TEST_CHECK_EQ(missing.owner, 22u);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 2, prop, &missing), WY_ERR_NOT_FOUND);
  }
  const uint32_t composite_actions[] = {
      WY_ACTION_COMPOSITE_SET_ACTIVE, WY_ACTION_COMPOSITE_HOME,       WY_ACTION_COMPOSITE_END,
      WY_ACTION_COMPOSITE_PAGE_UP,    WY_ACTION_COMPOSITE_PAGE_DOWN,  WY_ACTION_COMPOSITE_TYPEAHEAD,
      WY_ACTION_COMPOSITE_SELECT,     WY_ACTION_COMPOSITE_SELECT_ALL, WY_ACTION_CLEAR_SELECTION};
  for (uint32_t action : composite_actions) {
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, 22, action, &missing), WY_OK);
    WY_TEST_CHECK_EQ(missing.owner, 22u);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, 2, action, &missing), WY_ERR_NOT_FOUND);
  }
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 22, WY_EVENT_COMPOSITE_ACTIVE_CHANGED, &missing),
                   WY_OK);
  WY_TEST_CHECK_EQ(missing.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_FOCUS));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 22, WY_EVENT_COMPOSITE_SELECTION_CHANGED, &missing),
                   WY_OK);
  WY_TEST_CHECK_EQ(missing.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_SELECTION));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, 22, WY_QUERY_COMPOSITE_STATE, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, 22, WY_QUERY_COMPOSITE_ITEM, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, 2, WY_QUERY_COMPOSITE_STATE, &missing),
                   WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 22, WY_PROP_COMPOSITE_ITEM_KEY, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.value_kind, static_cast<uint32_t>(WY_VALUE_U64));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 2, WY_PROP_SELECTED, &missing), WY_OK);
  const uint32_t trigger_overlay_types[] = {20, 21, 30};
  for (uint32_t type : trigger_overlay_types) {
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, type, WY_PROP_TRIGGER, &missing), WY_OK);
    WY_TEST_CHECK_EQ(missing.owner, type);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, type, WY_ACTION_ATTACH_TRIGGER, &missing), WY_OK);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, type, WY_ACTION_DETACH_TRIGGER, &missing), WY_OK);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, type, WY_EVENT_TRIGGER_CHANGED, &missing), WY_OK);
  }
  for (uint32_t type : {19u, 28u}) {
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, type, WY_PROP_TRIGGER, &missing),
                     WY_ERR_NOT_FOUND);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, type, WY_ACTION_ATTACH_TRIGGER, &missing),
                     WY_ERR_NOT_FOUND);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, type, WY_ACTION_DETACH_TRIGGER, &missing),
                     WY_ERR_NOT_FOUND);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, type, WY_EVENT_TRIGGER_CHANGED, &missing),
                     WY_ERR_NOT_FOUND);
  }
  const uint32_t shared_overlay_types[] = {19, 20, 21, 28, 30};
  const uint32_t shared_overlay_props[] = {
      WY_PROP_OVERLAY_Z,           WY_PROP_CLOSE_ON_FOCUS_LOSS,
      WY_PROP_SCROLL_LOCK,         WY_PROP_RETURN_FOCUS_FALLBACK,
      WY_PROP_LAST_DISMISS_REASON, WY_PROP_OVERLAY_INERT};
  for (uint32_t type : shared_overlay_types) {
    for (uint32_t prop : shared_overlay_props) {
      WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, type, prop, &missing), WY_OK);
      WY_TEST_CHECK_EQ(missing.owner, type);
    }
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, type, WY_EVENT_DISMISS_REQUESTED, &missing), WY_OK);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, type, WY_ACTION_DISMISS_REASON, &missing), WY_OK);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, type, WY_QUERY_OVERLAY_LAYER, &missing), WY_OK);
    if (type != 30) {
      WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, type, WY_PROP_COLLISION_PADDING, &missing),
                       WY_ERR_NOT_FOUND);
      WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, type, WY_QUERY_OVERLAY_PLACEMENT, &missing),
                       WY_ERR_NOT_FOUND);
    }
  }
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 29, WY_PROP_MEDIA_SOURCE, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.owner, 29u);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 29, WY_COMPONENT_EVENT_MEDIA_ERROR, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_MEDIA));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 2, WY_PROP_VALUE, &missing), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 26, WY_PROP_MSAA, &missing), WY_OK);
  WY_TEST_CHECK_EQ(missing.owner, 26u);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 26, 0x0C02, &missing), WY_ERR_NOT_FOUND);

  wy_metadata meta = {};
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 2, WY_PROP_LABEL, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_STR));
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) != 0);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 2, WY_PROP_VISIBLE, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) == 0);

  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 2, WY_EVENT_ACTIVATED, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_ACTIVATION));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 13, WY_EVENT_FOCUS_CHANGED, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_FOCUS));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 2, WY_COMPONENT_EVENT_ANIMATION_COMPLETED, &meta),
                   WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_LIFECYCLE));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 8, WY_COMPONENT_EVENT_POINTER_DOWN, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_POINTER));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 8, WY_COMPONENT_EVENT_KEY_DOWN, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_KEY));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 8, WY_COMPONENT_EVENT_TEXT_INPUT, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_TEXT));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 8, WY_COMPONENT_EVENT_TEXT_CANDIDATES, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_INPUT_TEXT));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 27, WY_COMPONENT_EVENT_TERM_OUTPUT, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_TERM));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 4, WY_EVENT_INDETERMINATE_CHANGED, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_VALUE));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 2, WY_EVENT_LAYOUT_CHANGED, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_LIFECYCLE));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 14, WY_EVENT_INDETERMINATE_CHANGED, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_VALUE));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_EVENT, 12, WY_EVENT_SELECTION_CHANGED, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.event_class, static_cast<uint32_t>(WY_EVENT_CLASS_SELECTION));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 10, WY_PROP_SCROLLBAR_THUMB_COLOR, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_COLOR));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 11, WY_PROP_SCROLLBAR_RADIUS, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_F64));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 4, WY_PROP_INDICATOR_COLOR, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_COLOR));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 7, WY_PROP_THUMB_SIZE, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_F64));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_PROPERTY, 6, WY_PROP_CONTROL_SIZE, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_I64));

  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, 2, WY_ACTION_ACTIVATE, &meta), WY_OK);
  WY_TEST_CHECK_EQ(meta.value_kind, static_cast<uint32_t>(WY_VALUE_NONE));
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ACTION, 12, WY_ACTION_SELECT_INDEX, &meta), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, 2, WY_QUERY_SLOTS, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) == 0);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_QUERY, 8, WY_QUERY_COMPOSITION, &meta), WY_OK);
  WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) != 0);
}

void TestStyleA11yCapabilitiesAndDomains() {
  const char* style_properties[10] = {"color",   "background", "border",     "radius",  "shadow",
                                      "opacity", "cursor",     "typography", "spacing", "layout"};
  const char* style_states[7] = {"normal", "hover",    "pressed", "disabled",
                                 "focus",  "selected", "error"};
  const char* roles[20] = {"none",    "generic",   "button",     "checkbox", "radio",
                           "switch",  "slider",    "text_input", "label",    "image",
                           "list",    "list_item", "dialog",     "progress", "group",
                           "tooltip", "status",    "alert",      "menu",     "menu_item"};
  const char* features[11] = {"component_runtime",
                              "content_registry",
                              "style_primitives",
                              "text_input",
                              "component_subscriptions",
                              "2d_animation",
                              "diagnostics",
                              "3d",
                              "context_post",
                              "app_subscriptions",
                              "app_defined_types"};
  const char* animation_caps[6] = {"transform",      "camera",   "material",
                                   "reduced_motion", "timeline", "callback"};
  const char* resources[7] = {"mesh",     "material", "texture",      "camera",
                              "instance", "light",    "render_target"};
  const char* domains[17] = {"abi",      "argument",  "state",     "memory",      "io",   "gpu",
                             "platform", "component", "query",     "resource",    "a11y", "style",
                             "data",     "dialog",    "animation", "diagnostics", "3d"};

  uint32_t count = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_STYLE_PROPERTY, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 10u);
  CheckCatalogParity(WY_REGISTRY_STYLE_PROPERTY, 0);
  for (uint32_t id = 1; id <= 10; ++id) {
    wy_metadata meta = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_STYLE_PROPERTY, 0, id, &meta), WY_OK);
    WY_TEST_CHECK(StrText(meta.name) == style_properties[id - 1]);
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) == 0);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_STYLE_PROPERTY, 12, id, &meta), WY_OK);
    WY_TEST_CHECK_EQ(meta.owner, 12u);
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) != 0);
  }
  wy_metadata missing = {};
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_STYLE_PROPERTY, 0, 11, &missing), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_STYLE_PROPERTY, 26, 1, &missing), WY_OK);
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_STYLE_PROPERTY, 31, 1, &missing), WY_ERR_NOT_FOUND);
  CheckCatalogParity(WY_REGISTRY_STYLE_STATE, 0);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_STYLE_STATE, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 7u);
  for (uint32_t id = 1; id <= 7; ++id) {
    wy_metadata meta = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_STYLE_STATE, 0, id, &meta), WY_OK);
    WY_TEST_CHECK(StrText(meta.name) == style_states[id - 1]);
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_STYLE_STATE, 12, id, &meta), WY_OK);
    WY_TEST_CHECK((meta.flags & WY_META_FLAG_TYPE_SPECIFIC) != 0);
  }
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_STYLE_STATE, 0, 8, &missing), WY_ERR_NOT_FOUND);

  CheckCatalogParity(WY_REGISTRY_A11Y_ROLE, 0);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_A11Y_ROLE, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 20u);
  for (uint32_t id = 0; id <= 19; ++id) {
    wy_metadata meta = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_A11Y_ROLE, 0, id, &meta), WY_OK);
    WY_TEST_CHECK(StrText(meta.name) == roles[id]);
  }
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_A11Y_ROLE, 0, 20, &missing), WY_ERR_NOT_FOUND);

  CheckCatalogParity(WY_REGISTRY_FEATURE, 0);
  CheckCatalogParity(WY_REGISTRY_CAPABILITY, 0);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_FEATURE, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 11u);
  uint32_t capability_count = 0;
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_CAPABILITY, 0, &capability_count), WY_OK);
  WY_TEST_CHECK_EQ(capability_count, 11u);
  const bool expected_supported[11] = {true,  true, true,  true,  true, true,
                                       false, true, false, false, false};
  for (uint32_t bit = 0; bit <= 10; ++bit) {
    wy_metadata meta = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_FEATURE, 0, bit, &meta), WY_OK);
    WY_TEST_CHECK(StrText(meta.name) == features[bit]);
    const bool reserved = (meta.flags & WY_META_FLAG_RESERVED) != 0;
    WY_TEST_CHECK_EQ(reserved, !expected_supported[bit]);
    WY_TEST_CHECK_EQ(wy_abi_supports(bit), expected_supported[bit] ? 1 : 0);
    wy_metadata capability = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_CAPABILITY, 0, bit, &capability), WY_OK);
    WY_TEST_CHECK_EQ(capability.flags, meta.flags);
    WY_TEST_CHECK(StrText(capability.name) == StrText(meta.name));
  }
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_FEATURE, 0, 11, &missing), WY_ERR_NOT_FOUND);

  CheckCatalogParity(WY_REGISTRY_ANIMATION_CAPABILITY, 0);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_ANIMATION_CAPABILITY, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 6u);
  for (uint32_t id = 1; id <= 6; ++id) {
    wy_metadata meta = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ANIMATION_CAPABILITY, 0, id, &meta), WY_OK);
    WY_TEST_CHECK(StrText(meta.name) == animation_caps[id - 1]);
    const bool current = id == 1 || id == 4 || id == 5 || id == 6;
    WY_TEST_CHECK_EQ((meta.flags & WY_META_FLAG_RESERVED) != 0, !current);
  }
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_ANIMATION_CAPABILITY, 0, 7, &missing), WY_ERR_NOT_FOUND);

  CheckCatalogParity(WY_REGISTRY_RESOURCE_3D, 0);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_RESOURCE_3D, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 7u);
  for (uint32_t id = 1; id <= 7; ++id) {
    wy_metadata meta = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_RESOURCE_3D, 0, id, &meta), WY_OK);
    WY_TEST_CHECK(StrText(meta.name) == resources[id - 1]);
    WY_TEST_CHECK_EQ((meta.flags & WY_META_FLAG_RESERVED) != 0, id >= 6);
  }
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_RESOURCE_3D, 0, 8, &missing), WY_ERR_NOT_FOUND);

  CheckCatalogParity(WY_REGISTRY_DOMAIN, 0);
  WY_TEST_CHECK_EQ(wy_registry_count(WY_REGISTRY_DOMAIN, 0, &count), WY_OK);
  WY_TEST_CHECK_EQ(count, 17u);
  for (uint32_t id = 1; id <= 17; ++id) {
    wy_metadata meta = {};
    WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_DOMAIN, 0, id, &meta), WY_OK);
    WY_TEST_CHECK(StrText(meta.name) == domains[id - 1]);
  }
  WY_TEST_CHECK_EQ(GetMeta(WY_REGISTRY_DOMAIN, 0, 18, &missing), WY_ERR_NOT_FOUND);
}

struct SlotCapture {
  uint32_t calls = 0;
  uint32_t count = 0;
  uint32_t ids[2] = {0, 0};
  wy_component children[2] = {0, 0};
  std::string names[2];
  uint64_t data_size = 0;
  bool value_handles = false;
};

int32_t WY_CALL CaptureSlots(void* user, const wy_query_item* item) {
  auto* capture = static_cast<SlotCapture*>(user);
  if (item == nullptr || item->query_id != WY_QUERY_SLOTS) {
    return WY_ERR_QUERY;
  }
  if (capture->calls < 2 && item->data != nullptr && item->data_size >= sizeof(wy_slot)) {
    const auto* slot = static_cast<const wy_slot*>(item->data);
    capture->ids[capture->calls] = slot->slot_id;
    capture->children[capture->calls] = slot->child;
    const wy_str& name = slot->name;
    capture->names[capture->calls] =
        name.data == nullptr ? std::string() : std::string(name.data, name.len);
  }
  capture->data_size = item->data_size;
  capture->count = item->count;
  capture->value_handles = item->value.kind == WY_VALUE_HANDLE;
  ++capture->calls;
  return WY_OK;
}

int32_t WY_CALL StopAfterFirstSlot(void* user, const wy_query_item* item) {
  auto* calls = static_cast<uint32_t*>(user);
  if (item == nullptr) {
    return WY_ERR_QUERY;
  }
  ++*calls;
  return WY_QUERY_STOP;
}

int32_t WY_CALL AbortSlots(void* user, const wy_query_item* item) {
  (void)item;
  (void)user;
  return WY_ERR_QUERY;
}

struct SlotListCapture {
  struct Entry {
    uint32_t id = 0;
    wy_component child = 0;
    std::string name;
  };
  Entry entries[8] = {};
  uint32_t calls = 0;
  uint32_t count = 0;
};

int32_t WY_CALL CaptureSlotList(void* user, const wy_query_item* item) {
  auto* capture = static_cast<SlotListCapture*>(user);
  if (capture == nullptr || item == nullptr || item->data == nullptr ||
      item->data_size < sizeof(wy_slot)) {
    return WY_ERR_QUERY;
  }
  const auto* slot = static_cast<const wy_slot*>(item->data);
  if (capture->calls < 8) {
    capture->entries[capture->calls].id = slot->slot_id;
    capture->entries[capture->calls].child = slot->child;
    capture->entries[capture->calls].name =
        slot->name.data == nullptr ? std::string() : std::string(slot->name.data, slot->name.len);
  }
  capture->count = item->count;
  ++capture->calls;
  return WY_OK;
}

bool ReadSlots(wy_context* ctx, wy_component host, SlotListCapture* out) {
  *out = SlotListCapture{};
  return wy_component_query(ctx, host, WY_QUERY_SLOTS, nullptr, 0, CaptureSlotList, out) == WY_OK;
}

struct SlotEventLog {
  int count = 0;
  uint32_t event_ids[8] = {};
  int64_t payloads[8] = {};
  int32_t indices[8] = {};
};

int32_t WY_CALL CaptureSlotEvents(void* user, const wy_component_event* event) {
  auto* log = static_cast<SlotEventLog*>(user);
  if (log == nullptr || event == nullptr || event->event_id != WY_EVENT_SLOT_CHANGED) {
    return WY_EVENT_CONTINUE;
  }
  if (log->count < 8) {
    log->event_ids[log->count] = event->event_id;
    log->payloads[log->count] = event->payload.i64;
    log->indices[log->count] = event->index;
  }
  ++log->count;
  return WY_EVENT_CONTINUE;
}

wy_value SlotIdValue(int64_t slot_id) { return wy_value_i64(slot_id); }

void TestDynamicSlotLifecycle() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  auto create = [&](uint32_t type_id, wy_component parent) {
    wy_component_desc desc = wy_component_desc_zero();
    desc.type_id = type_id;
    desc.parent = parent;
    wy_component component = 0;
    WY_TEST_CHECK_EQ(wy_component_create(ctx, &desc, &component), WY_OK);
    return component;
  };
  const wy_component host = create(WY_TYPE_CONTAINER, root);
  const wy_component other_host = create(WY_TYPE_CONTAINER, root);
  const wy_component child1 = create(WY_TYPE_TEXT, root);
  const wy_component child2 = create(WY_TYPE_TEXT, root);
  const wy_component child3 = create(WY_TYPE_TEXT, root);
  const wy_component child4 = create(WY_TYPE_TEXT, root);
  SlotEventLog events;
  wy_subscription subscription = 0;
  WY_TEST_CHECK_EQ(wy_component_subscribe_event(ctx, host, WY_EVENT_SLOT_CHANGED, CaptureSlotEvents,
                                                &events, &subscription),
                   WY_OK);
  auto attach = [&](wy_component target_host, int64_t slot_id, wy_component child, const char* name,
                    bool with_name) {
    wy_value args[3] = {SlotIdValue(slot_id), wy_value_handle(child),
                        wy_value_str(name, static_cast<uint32_t>(std::strlen(name)))};
    return wy_component_invoke(ctx, target_host, WY_ACTION_SLOT_ATTACH, args, with_name ? 3u : 2u,
                               nullptr);
  };
  auto detach = [&](wy_component target_host, int64_t slot_id) {
    wy_value arg = SlotIdValue(slot_id);
    return wy_component_invoke(ctx, target_host, WY_ACTION_SLOT_DETACH, &arg, 1, nullptr);
  };
  auto parent_of = [&](wy_component component) {
    wy_component parent = 0;
    (void)wy_component_query(
        ctx, component, WY_QUERY_PARENT, nullptr, 0,
        [](void* user, const wy_query_item* item) -> wy_status {
          *static_cast<wy_component*>(user) = item->value.handle;
          return WY_QUERY_STOP;
        },
        &parent);
    return parent;
  };

  WY_TEST_CHECK_EQ(attach(host, 0, child1, "head", true), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(attach(host, -1, child1, "head", true), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(attach(host, static_cast<int64_t>(UINT32_MAX) + 1, child1, "head", true),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value wrong_kind[2] = {SlotIdValue(1), wy_value_i64(1)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, host, WY_ACTION_SLOT_ATTACH, wrong_kind, 2, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value wrong_name[3] = {SlotIdValue(1), wy_value_handle(child1), wy_value_i64(3)};
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, host, WY_ACTION_SLOT_ATTACH, wrong_name, 3, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  wy_value clear_arg = SlotIdValue(1);
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, host, WY_ACTION_SLOT_CLEAR, &clear_arg, 1, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(attach(host, 1, host, "self", true), WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(attach(host, 1, root, "ancestor", true), WY_ERR_INVALID_ARGUMENT);
  const wy_component stale = create(WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, stale), WY_OK);
  WY_TEST_CHECK_EQ(attach(host, 1, stale, "stale", true), WY_ERR_INVALID_HANDLE);
  WY_TEST_CHECK_EQ(detach(host, 9), WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(attach(host, 1, child1, "head", true), WY_OK);
  events.count = 0;

  // Empty slot, replace, idempotent re-attach and deterministic order.
  WY_TEST_CHECK_EQ(attach(host, 10, 0, "empty", true), WY_OK);
  WY_TEST_CHECK_EQ(events.count, 1);
  WY_TEST_CHECK_EQ(events.payloads[0], 10);
  WY_TEST_CHECK_EQ(events.indices[0], 1);
  SlotListCapture slots;
  WY_TEST_CHECK(ReadSlots(ctx, host, &slots));
  WY_TEST_CHECK_EQ(slots.calls, 2u);
  WY_TEST_CHECK_EQ(slots.entries[0].id, 1u);
  WY_TEST_CHECK_EQ(slots.entries[0].child, child1);
  WY_TEST_CHECK_EQ(slots.entries[1].id, 10u);
  WY_TEST_CHECK_EQ(slots.entries[1].child, 0u);
  WY_TEST_CHECK(slots.entries[1].name == "empty");

  events.count = 0;
  WY_TEST_CHECK_EQ(attach(host, 1, child1, "head", true), WY_OK);
  WY_TEST_CHECK_EQ(events.count, 0);
  WY_TEST_CHECK_EQ(attach(host, 1, child3, "replaced", true), WY_OK);
  WY_TEST_CHECK_EQ(events.count, 1);
  WY_TEST_CHECK_EQ(events.payloads[0], 1);
  WY_TEST_CHECK_EQ(events.indices[0], 0);
  WY_TEST_CHECK(ReadSlots(ctx, host, &slots));
  WY_TEST_CHECK_EQ(slots.entries[0].child, child3);
  WY_TEST_CHECK(slots.entries[0].name == "replaced");
  WY_TEST_CHECK_EQ(parent_of(child1), host);
  WY_TEST_CHECK(wy_component_is_valid(ctx, child1) == 1);

  // Same child moves from another host slot to this host and cannot occupy two
  // slots on one host.
  WY_TEST_CHECK_EQ(attach(other_host, 5, child4, "remote", true), WY_OK);
  SlotListCapture other_slots;
  WY_TEST_CHECK(ReadSlots(ctx, other_host, &other_slots));
  WY_TEST_CHECK_EQ(other_slots.calls, 1u);
  events.count = 0;
  WY_TEST_CHECK_EQ(attach(host, 20, child4, "moved", true), WY_OK);
  WY_TEST_CHECK_EQ(events.count, 1);
  WY_TEST_CHECK_EQ(events.payloads[0], 20);
  WY_TEST_CHECK_EQ(parent_of(child4), host);
  WY_TEST_CHECK(ReadSlots(ctx, other_host, &other_slots));
  WY_TEST_CHECK_EQ(other_slots.calls, 0u);
  WY_TEST_CHECK_EQ(attach(host, 21, child4, "second", true), WY_OK);
  WY_TEST_CHECK(ReadSlots(ctx, host, &slots));
  int child4_slots = 0;
  for (uint32_t index = 0; index < slots.calls; ++index) {
    if (slots.entries[index].child == child4) {
      ++child4_slots;
    }
  }
  WY_TEST_CHECK_EQ(child4_slots, 1);
  WY_TEST_CHECK_EQ(events.count, 2);
  WY_TEST_CHECK_EQ(events.payloads[1], 21);

  // Detach/clear never destroy children; child destroy removes its slot record.
  events.count = 0;
  WY_TEST_CHECK_EQ(detach(host, 21), WY_OK);
  WY_TEST_CHECK_EQ(events.count, 1);
  WY_TEST_CHECK_EQ(events.payloads[0], 21);
  WY_TEST_CHECK_EQ(events.indices[0], -1);
  WY_TEST_CHECK(wy_component_is_valid(ctx, child4) == 1);
  WY_TEST_CHECK_EQ(parent_of(child4), host);
  WY_TEST_CHECK_EQ(detach(host, 21), WY_ERR_NOT_FOUND);
  events.count = 0;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, host, WY_ACTION_SLOT_CLEAR, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(events.count, 1);
  WY_TEST_CHECK_EQ(events.payloads[0], 0);
  WY_TEST_CHECK_EQ(events.indices[0], -1);
  WY_TEST_CHECK(ReadSlots(ctx, host, &slots));
  WY_TEST_CHECK_EQ(slots.calls, 0u);
  WY_TEST_CHECK(wy_component_is_valid(ctx, child3) == 1);
  events.count = 0;
  WY_TEST_CHECK_EQ(wy_component_invoke(ctx, host, WY_ACTION_SLOT_CLEAR, nullptr, 0, nullptr),
                   WY_OK);
  WY_TEST_CHECK_EQ(events.count, 0);

  WY_TEST_CHECK_EQ(attach(host, 30, child2, "destroyed-child", true), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, child2), WY_OK);
  WY_TEST_CHECK(ReadSlots(ctx, host, &slots));
  WY_TEST_CHECK_EQ(slots.calls, 0u);

  // Host destroy destroys its children and records vanish with the host.
  const wy_component temp_host = create(WY_TYPE_CONTAINER, root);
  const wy_component temp_child = create(WY_TYPE_TEXT, root);
  WY_TEST_CHECK_EQ(attach(temp_host, 40, temp_child, "temp", true), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, temp_host), WY_OK);
  WY_TEST_CHECK(wy_component_is_valid(ctx, temp_host) == 0);
  WY_TEST_CHECK(wy_component_is_valid(ctx, temp_child) == 0);

  WY_TEST_CHECK_EQ(wy_component_unsubscribe(ctx, subscription), WY_OK);
  wy_context_destroy(ctx);
}

void TestSlotsAndQueries() {
  wy_context* ctx = MakeContext();
  WY_TEST_CHECK(ctx != nullptr);
  if (ctx == nullptr) {
    return;
  }
  const wy_component root = wy_context_root(ctx);
  wy_component_desc create = wy_component_desc_zero();
  create.type_id = WY_TYPE_TEXT;
  create.parent = root;
  wy_component child_a = 0;
  wy_component child_b = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &create, &child_a), WY_OK);
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &create, &child_b), WY_OK);
  wy_slot slots[2] = {};
  slots[0].struct_size = WY_SLOT_MIN_SIZE;
  slots[0].slot_id = 41;
  slots[0].child = child_a;
  slots[0].name = wy_str{4, WY_STR_BORROWED, "head"};
  slots[1].struct_size = WY_SLOT_MIN_SIZE;
  slots[1].slot_id = 42;
  slots[1].child = child_b;
  slots[1].name = wy_str{4, WY_STR_BORROWED, "body"};
  wy_component_desc host_desc = wy_component_desc_zero();
  host_desc.type_id = WY_TYPE_CONTAINER;
  host_desc.parent = root;
  host_desc.slots = slots;
  host_desc.slot_count = 2;
  wy_component host = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &host_desc, &host), WY_OK);

  SlotCapture capture;
  WY_TEST_CHECK_EQ(
      wy_component_query(ctx, host, WY_QUERY_SLOTS, nullptr, 0, CaptureSlots, &capture), WY_OK);
  WY_TEST_CHECK_EQ(capture.calls, 2u);
  WY_TEST_CHECK_EQ(capture.count, 2u);
  WY_TEST_CHECK_EQ(capture.data_size, static_cast<uint64_t>(sizeof(wy_slot)));
  WY_TEST_CHECK(capture.value_handles);
  WY_TEST_CHECK_EQ(capture.ids[0], 41u);
  WY_TEST_CHECK_EQ(capture.ids[1], 42u);
  WY_TEST_CHECK_EQ(capture.children[0], child_a);
  WY_TEST_CHECK_EQ(capture.children[1], child_b);
  WY_TEST_CHECK(capture.names[0] == "head");
  WY_TEST_CHECK(capture.names[1] == "body");

  uint32_t stopped_calls = 0;
  WY_TEST_CHECK_EQ(
      wy_component_query(ctx, host, WY_QUERY_SLOTS, nullptr, 0, StopAfterFirstSlot, &stopped_calls),
      WY_OK);
  WY_TEST_CHECK_EQ(stopped_calls, 1u);
  WY_TEST_CHECK_EQ(wy_component_query(ctx, host, WY_QUERY_SLOTS, nullptr, 0, AbortSlots, nullptr),
                   WY_ERR_QUERY);
  WY_TEST_CHECK_EQ(wy_component_query(ctx, host, WY_QUERY_SLOTS, nullptr, 0, nullptr, nullptr),
                   WY_ERR_INVALID_ARGUMENT);
  WY_TEST_CHECK_EQ(
      wy_component_query(ctx, host, WY_QUERY_IME_AREA, nullptr, 0, CaptureSlots, &capture),
      WY_ERR_NOT_FOUND);
  WY_TEST_CHECK_EQ(wy_component_query(ctx, 0, WY_QUERY_SLOTS, nullptr, 0, CaptureSlots, &capture),
                   WY_ERR_INVALID_HANDLE);

  wy_component_desc button_desc = wy_component_desc_zero();
  button_desc.type_id = WY_TYPE_BUTTON;
  button_desc.parent = root;
  wy_component created_button = 0;
  WY_TEST_CHECK_EQ(wy_component_create(ctx, &button_desc, &created_button), WY_OK);
  SlotCapture empty_capture;
  WY_TEST_CHECK_EQ(wy_component_query(ctx, created_button, WY_QUERY_SLOTS, nullptr, 0, CaptureSlots,
                                      &empty_capture),
                   WY_OK);
  WY_TEST_CHECK_EQ(empty_capture.calls, 0u);

  WY_TEST_CHECK_EQ(wy_component_destroy(ctx, child_a), WY_OK);
  SlotCapture after_destroy;
  WY_TEST_CHECK_EQ(
      wy_component_query(ctx, host, WY_QUERY_SLOTS, nullptr, 0, CaptureSlots, &after_destroy),
      WY_OK);
  WY_TEST_CHECK_EQ(after_destroy.calls, 1u);
  WY_TEST_CHECK_EQ(after_destroy.count, 1u);
  WY_TEST_CHECK_EQ(after_destroy.ids[0], 42u);
  WY_TEST_CHECK_EQ(after_destroy.children[0], child_b);
  WY_TEST_CHECK(after_destroy.names[0] == "body");
  wy_context_destroy(ctx);
}

}  // namespace

int main() {
  TestAbiIdentity();
  TestTypesAndReservedMetadata();
  TestPropertyEventActionQueryCatalogs();
  TestStyleA11yCapabilitiesAndDomains();
  TestDynamicSlotLifecycle();
  TestSlotsAndQueries();
  if (wenyi_test::Failures() != 0) {
    std::fprintf(stderr, "cabi registry failures: %d\n", wenyi_test::Failures());
    return 1;
  }
  std::printf(
      "cabi registry ok: ABI identity, 30 live types (View3D 26, Term 27, ContextMenu 28, "
      "MediaView 29, Popup 30), catalogs, slots\n");
  return 0;
}
