// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
package org.wenyi.android;

import org.libsdl.app.SDLActivity;

/**
 * Android host Activity for the wenyi capability probe.
 *
 * SDLActivity owns the SurfaceView, touch/pen/mouse/key dispatch, soft keyboard
 * input connection, clipboard, dark-mode and lifecycle JNI hooks, and starts
 * the native entry point in libmain.so (SDL_main) with libSDL3.so.
 *
 * The native window, input normalization, IME contract, renderer selection and
 * software fallback live in wenyi's platform adapter; this class intentionally
 * adds no second input or lifecycle path. A future AccessibilityNodeProvider
 * bridge will be attached here through the adapter's accessibility contract.
 */
public class WenyiActivity extends SDLActivity {
}
