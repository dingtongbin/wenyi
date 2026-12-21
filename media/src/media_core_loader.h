// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

#include "wenyi/wenyi_media_core.h"

namespace wenyi::media {

struct MediaCoreLoadResult {
  bool available = false;
  const wy_media_core_api* api = nullptr;
  std::string backend_name;
  std::string error;
};

// Lazy process-lifetime loader for the optional external media core. The
// first call probes WENYI_MEDIA_CORE (exclusive when set) or safe executable-
// directory default names, validates the plugin ABI/function table and caches
// a successful handle. Failed attempts are not cached, so a later MediaView
// reload can retry after the environment changes. Owner-thread only.
const MediaCoreLoadResult& LoadMediaCore();

}  // namespace wenyi::media
