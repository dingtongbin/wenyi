// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Thin C ABI client layer. This is the only include a client needs to use
// wenyi's public C surface from C++ without the legacy core C++ facade.
// Diagnostics remain an explicit optional include: wenyi/client/diagnostics.hpp.

#include "wenyi/client/app_component.hpp"
#include "wenyi/client/app_page.hpp"
#include "wenyi/client/app_runtime.hpp"
#include "wenyi/client/app_window.hpp"
#include "wenyi/client/canvas.hpp"
#include "wenyi/client/component.hpp"
#include "wenyi/client/context.hpp"
#include "wenyi/client/events.hpp"
#include "wenyi/client/scene.hpp"
#include "wenyi/client/status.hpp"
#include "wenyi/client/style.hpp"
#include "wenyi/client/types.hpp"
#include "wenyi/client/window.hpp"
