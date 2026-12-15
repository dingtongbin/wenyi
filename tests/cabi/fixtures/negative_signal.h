// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
/* Planted negative fixture: Qt/QObject/signal-slot surface must fail CABI-004. */
typedef struct QObject QObject;
WY_API void wy_signal_connect(QObject* object, const char* signal_name);
WY_API void qt_signal_emit(QObject* object);
