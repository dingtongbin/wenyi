// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/* Planted negative fixture: live 3D and term symbols must fail CABI-004. */
#define WY_TYPE_VIEW3D 26
WY_API wy_node wy3d_view_create(void);
WY_API int wy_term_create(void);
