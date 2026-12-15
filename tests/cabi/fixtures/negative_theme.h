// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/* Planted negative fixture: component theme ABI must fail CABI-004. */
WY_API wy_theme* wy_component_get_theme(wy_component component);
WY_API wy_status wy_component_set_theme(wy_component component, const wy_theme* theme);
WY_API uint32_t wy_theme_token_count(void);
