// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Modern composable C++ client framework for wenyi.
//
// Layer 1: wenyi::client is a thin RAII wrapper over wenyi.h and
//          wenyi_components.h.
// Layer 2: wenyi::ui is a client-owned composable UI layer with a small
//          reactive state API.
//
// There is no IR, VDOM, QML/TS/Qt signal layer and no component design-system
// ABI.

#include "wenyi/ui/app.hpp"
#include "wenyi/ui/controls.hpp"
#include "wenyi/ui/data.hpp"
#include "wenyi/ui/display.hpp"
#include "wenyi/ui/element.hpp"
#include "wenyi/ui/form.hpp"
#include "wenyi/ui/layout.hpp"
#include "wenyi/ui/media.hpp"
#include "wenyi/ui/options.hpp"
#include "wenyi/ui/overlays.hpp"
#include "wenyi/ui/reactive.hpp"
#include "wenyi/ui/scroll.hpp"
#include "wenyi/ui/term.hpp"
#include "wenyi/ui/ui_context.hpp"
#include "wenyi/ui/visual.hpp"
