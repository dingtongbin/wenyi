// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

// Small, local component options. These are not design tokens and are not
// globally configurable; a component kit may use its own values.

namespace wenyi::ui {

enum class ControlSize { kSmall, kMedium, kLarge };
enum class ButtonVariant { kSolid, kSoft, kOutline, kGhost };
enum class TextRole { kCaption, kBody, kTitle, kDisplay };

}  // namespace wenyi::ui
