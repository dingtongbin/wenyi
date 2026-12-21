# wenyi Android host (partial)

This directory contains the Android host integration for wenyi:

- `CMakeLists.txt` at the repository root discovers SDL3 and builds `libwenyi.so`
  for Android via the `android` / `android-x86_64` CMake presets.
- `cmake/android-toolchain.cmake` is the CMake preset toolchain wrapper that
  resolves the NDK (pinned to `28.2.13676358` when discovered under
  `ANDROID_HOME`).
- `platform/android/` is a minimal Gradle application shell around SDL3's
  `SDLActivity` Java bridge and a public-API capability/local E2E probe native
  entry point (`libmain.so` -> `SDL_main`) that runs the shared View3D type 26 +
  MediaView type 29 probe scene (`tests/e2e/e2e_scene.*`) and packages the
  test-only external media-core fixture as `libwenyi_media_core.so`.
- The native platform adapter is the existing SDL3 adapter in
  `src/adapters/sdl3/`, compiled for `__ANDROID__` with the Android profile in
  `src/adapters/android/android_platform_support.*`: platform id `android`,
  `PlatformKind::kAndroid`, touch/multi-touch/pressure/pen/gesture input,
  trapped back button -> `WY_KEY_ESCAPE`, Android system-font fallback list,
  normalized SDL queued lifecycle events (focus/background/suspend/restore/
  quit), and explicit not-wired accessibility contract hooks.

## Current status: `partial`, not a support pass

Android is **not** a passing platform row. The full evidence required by
[`docs/PLATFORM_SUPPORT.md`](../../docs/PLATFORM_SUPPORT.md) is not present.

Measured on the Windows development host (2026-12-19):

| Item | Finding |
| --- | --- |
| SDK root | `D:\tools\android-sdk` (`ANDROID_HOME`) |
| Platforms | `android-34`, `android-35`, `android-36`, `android-37.0` |
| Build tools | `35.0.0`, `36.0.0` |
| NDK | `27.0.12077973`, `28.2.13676358` (preset/Gradle pin `28.2.13676358`) |
| SDK CMake | `3.22.1` (used by Gradle externalNativeBuild) |
| Emulator | `37.1.11`; WHPX acceleration operational (`emulator-check accel`) |
| System image | none preinstalled; `system-images;android-35;default;x86_64` was installed locally with `sdkmanager` for emulator testing |
| AVD | `wenyi_api35` created locally with `avdmanager` (not in the repo) |
| Default JDK | `C:\Program Files\Eclipse Adoptium\jdk-8.0.504.1-hotspot`; `sdkmanager`/`avdmanager` fail on it with `UnsupportedClassVersionError` (class version 61 needs Java 17+) |
| Usable JDK | Android Studio JBR OpenJDK 25.0.2 at `D:\tools\android\jbr`; used for Gradle, `sdkmanager` and `avdmanager` |
| Gradle / AGP | Gradle 9.1.0 cached under `D:\tools\gradle-home`; Android Gradle Plugin 9.0.1 |
| Connected devices | none (`adb devices` empty before emulator boot) |
| SDL3 | MSYS2 SDL3 3.4.14 is host-only; Android builds use an external SDL3 source tree (`release-3.4.14`, zlib license) supplied through `WY_SDL3_SOURCE_DIR`, cloned locally into `build/android-deps/SDL` (ignored, not committed) |

The first Gradle dependency resolution needs network/cache access for the
Android Gradle Plugin; no Android-specific plugin is vendored in the repo.

## Building `libwenyi.so`

Set `WY_SDL3_SOURCE_DIR` to an SDL3 source tree (tag `release-3.4.14` was
tested), then use the cross presets:

```powershell
$env:WY_SDL3_SOURCE_DIR = 'D:/code/wenyi/build/android-deps/SDL'
cmake --preset android
cmake --build --preset android -j 8

cmake --preset android-x86_64
cmake --build --preset android-x86_64 -j 8
```

Expected artifacts (measured):

```text
build/android/libwenyi.so                AArch64, 43,049,080 bytes
build/android/_deps/sdl3/libSDL3.so      AArch64, 11,478,624 bytes
build/android-x86_64/libwenyi.so         x86_64, 42,145,072 bytes
build/android-x86_64/_deps/sdl3/libSDL3.so x86_64, 11,719,408 bytes
```

The presets set `WY_BUILD_SHARED=ON`, disable host tests/benchmarks/examples,
`WY_BUILD_EXTENSIONS=OFF`, use the bundled FreeType/stb text path
(`WY_USE_SYSTEM_FREETYPE=OFF`, `WY_USE_SYSTEM_HARFBUZZ=OFF`) because host
pkg-config libraries cannot link into Android, and require SDL3 for the GPU
and window adapter.

If `WY_SDL3_SOURCE_DIR` is omitted, the Android CMake path falls back to
`find_package(SDL3 CONFIG)` (an Android SDL3 CMake package supplied via
`SDL3_DIR` / `CMAKE_PREFIX_PATH`).

## Building the debug APK

Create the untracked `platform/android/local.properties` (forward slashes are
safe):

```properties
sdk.dir=D:/tools/android-sdk
sdl3.source.dir=D:/code/wenyi/build/android-deps/SDL
```

Then run Gradle 9.1.0 (or a wrapper of the same version) with a JDK 17+ and
`ANDROID_HOME`. The host's default `JAVA_HOME` is JDK 8, so point it at JBR:

```powershell
$env:JAVA_HOME = 'D:\tools\android\jbr'
$env:ANDROID_HOME = 'D:\tools\android-sdk'
$env:GRADLE_USER_HOME = 'D:\tools\gradle-home'
cd platform/android
& 'D:\tools\gradle-home\wrapper\dists\gradle-9.1.0-all\2x09zxy9y9fz2e9j6blrf3xag\gradle-9.1.0\bin\gradle.bat' assembleDebug
```

`-Pwenyi.abis=x86_64` or `-Pwenyi.abis=arm64-v8a` restricts the package ABIs
(default `arm64-v8a,x86_64`). The Java sources of SDLActivity are compiled from
`<sdl3.source.dir>/android-project/app/src/main/java`; the native CMake build
is `platform/android/app/src/main/cpp/CMakeLists.txt`.

Measured output (2026-12-21 x86_64-only E2E probe build with SDL3
release-3.4.14 cloned into the ignored `build/android-deps/SDL`):

```text
platform/android/app/build/outputs/apk/debug/app-debug.apk
8,390,650 bytes
SHA-256 79F7787951852FB69B33128CB61B0156A4219EDAB5CBF724E2B31D2F1F0B3CB2
lib/x86_64/{libSDL3.so,libwenyi_media_core.so,libmain.so,libwenyi.so}
```

`libwenyi_media_core.so` is the test-only deterministic media-core fixture
packaged only in this probe APK; it is never linked into `libwenyi` or any
product target. The earlier 2026-12-19 full-ABI debug APK (arm64-v8a +
x86_64, 8,624,351 bytes,
`BD3407FE03FBCC6A59647AB7254F3E11FAC93ECB7C94D124EBC65EAF5501AF85`) contained
`{libSDL3.so,libmain.so,libwenyi.so}` per ABI.

This is a debuggable verification APK. Release signing, an AAB, and release
consumer packaging are not implemented.

## Emulator verification (emulator only; not real device)

The AVD `wenyi_api35` is Android 15 x86_64 (`1080x2400` at density `420`,
content scale `2.62`). Emulator evidence is explicitly emulator-only and does
not satisfy the real-device gate.

### Local E2E probe extension (2026-12-21, emulator only)

The probe native entry point now runs the shared public-API E2E scene
(`tests/e2e/e2e_scene.cpp`): a View3D type 26 cube with mesh/material/instance,
camera, ray pick and touch pick plus a MediaView type 29 using the packaged
test-only fixture core (`wenyi-media-test-core`) for playback, seeking, frame
pixel checks, transport controls, keyboard controls and stopped background,
followed by a missing-core fallback check. The probe APK was built x86_64-only
with the commands above, and `cmake --preset android-x86_64` with
`WY_SDL3_SOURCE_DIR=<worktree>/build/android-deps/SDL` also built the x86_64
`libwenyi.so` preset artifacts.

Emulator launch command (process command line observed with `-no-audio`, and
no audio output device is opened; the fixture core's shared-library NEEDED
entries are only `libm.so`, `libdl.so`, `libc.so`; app logcat contains no
AudioTrack/AAudio/OpenSL/AudioFlinger usage):

```text
D:\tools\android-sdk\emulator\emulator.exe -avd wenyi_api35 -no-window -no-audio -no-boot-anim -no-snapshot -gpu host
adb install -r platform/android/app/build/outputs/apk/debug/app-debug.apk
adb shell am start -W -n org.wenyi.android/.WenyiActivity
```

Logcat evidence (`build/e2e_evidence/android/launch_logcat_full.txt`, ignored):

```text
wenyi-probe: scene_media_backend_available=PASS (available=1 name=wenyi-media-test-core)
wenyi-probe: layout viewport=411.00x914.00 view3d=[12.00,12.00,387.00,546.60] media=[12.00,570.60,387.00,239.40]
wenyi-probe: stats platform=android backend=gpu driver=SDL3 GPU (Vulkan/SPIR-V) renderer=1 pixel=1080x2400 logical=411x914 scale=2.62 presents=7 requested=7 software_presents=0 readbacks=0 passed=122 failed=0
wenyi-probe: first_frame platform=android backend=gpu driver=SDL3 GPU (Vulkan/SPIR-V) renderer=1 input=0x3f services=0x3d fonts=0x1 pixel=1080x2400 logical=411x914 layout=411x914 scale=2.62 presents=7 software=0
wenyi-probe: e2e result=PASS unavailable=1 scene_built=1 scene_checked=1 checks=125 failed=0
```

The unavailable-core fallback checks (missing override -> explicit
`WY_ERR_UNSUPPORTED` backend-unavailable event, ERROR state, play rejected)
passed before default discovery loaded the APK's `libwenyi_media_core.so`.
Default discovery was fixed for Android/non-Windows loaders: `/proc/self/exe`
points at zygote `app_process`, so the loader now falls back to the bare soname
after the executable-directory candidate. View3D and MediaView also now accept
touch/pen primary pointer-down (button 0) in addition to the mouse left button;
previously real Android touch events were rejected by both components. Unit
regressions cover touch/pen pick, transport play/pause and track drag.

Real touch/back evidence:

- `adb shell input tap 540 877` (View3D center) -> `pointer_down id=2 type=1
  x=205.5 y=334.2 pressure=1.00` and `pick_event count=2
  instance=4294967297`, then `pointer_up`.
- `adb shell input tap 79 2208` (MediaView play control) -> `media_state
  state=2 position=100` (playing, frames advance); a second tap ->
  `media_state state=3 position=1236` (paused). `adb shell input tap 152 2208`
  (mute) produced a screenshot with the mute-slash transport icon.
- `adb shell input keyevent 4` (back) -> `key_down key=27` ->
  `back/escape requested quit` -> `shutdown ... presents=84 software=0` and the
  Activity finished (launcher resumed).
- Screenshots/logs under ignored `build/e2e_evidence/android/`:
  `launch.png`, `tap_view3d.png`, `playing.png`, `paused.png`, `muted.png`,
  `tap_view3d_logcat.txt`, `tap_play_logcat.txt`, `tap_pause_logcat.txt`,
  `back_logcat.txt`, `emulator_cmdline_observed.txt`; capture hash/color lines
  are in `launch_logcat_full.txt` (e.g. final 1080x2400 capture hash
  `0xd97739797fe739f3`, View3D center `(40,190,120,255)`, MediaView center
  `(60,170,200,255)`).

This is **emulator-only** evidence for the local x86_64 API 35 run; it does
not replace or extend the earlier single real-device evidence below, and the
Android row remains `partial`.

### GPU / Vulkan path

```powershell
emulator -avd wenyi_api35 -no-window -no-audio -no-boot-anim -no-snapshot -gpu host
adb install -r platform/android/app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n org.wenyi.android/.WenyiActivity
```

Logcat (`build/android_evidence/emulator_gpu_launch.logcat.txt`):

```text
wenyi-probe: first_frame platform=android backend=gpu driver=SDL3 GPU (Vulkan/SPIR-V)
renderer=1 input=0x3f services=0x3d fonts=0x1 pixel=1080x2400 logical=411x914
layout=411x914 scale=2.62 presents=1 software=0
```

Tap injection (`adb shell input tap 540 900`) logs a touch pointer with id `2`,
type `1`, normalized coordinates `(205.5, 343.0)`, pressure `1.00` on down and
`0.00` on up; back (`adb shell input keyevent 4`) reaches the app as
`key_down key=27` / `back/escape requested quit` and finishes the Activity.
The probe also dumps the diagnostics tree on the first frame; the GPU run
produced a 3,250-byte tree JSON with a root box (`layout [0,0,411,914]`) and
two text nodes (`wenyi Android` and the pointer/key/text counter).
Artifacts: `emulator_gpu_launch.logcat.txt`, `emulator_gpu_touch.logcat.txt`,
`emulator_gpu_back.logcat.txt`, `emulator_gpu_tree.json`,
`emulator_gpu_final_initial.png`, `emulator_gpu_initial.png`,
`emulator_gpu_touch.png` under `build/android_evidence/`.

### Software fallback path

Disabling guest Vulkan in the emulator (`-gpu swiftshader_indirect -feature
-Vulkan`) makes SDL3 GPU initialization fail so the context selects the
software backend, which still presents through the SDL window framebuffer
(a GLES texture framebuffer). Logcat
(`build/android_evidence/emulator_final_launch.logcat.txt`):

```text
wenyi-probe: first_frame platform=android backend=software driver=software
renderer=2 input=0x3f services=0x3d fonts=0x1 pixel=1080x2400 logical=411x914
layout=411x914 scale=2.62 presents=1 software=1
```

The same run verified: touch down/up, Home/background then resume
(`window_event` focus lost -> minimized -> focus gained -> restored), rotation
from `1080x2400` to `2400x1080` (`surfaceChanged`, `window_event type=8`), and
hardware back -> `key=27` Escape -> clean shutdown/Activity finish. Its first
frame also produced `emulator_final_tree.json` (same 3-node tree, 3,250 bytes).
Artifacts: `emulator_final_*.logcat.txt`, `emulator_final_*.png` and
`emulator_final_tree.json` under `build/android_evidence/`.

Note: running the emulator with SwiftShader Vulkan enabled crashed the
emulator 37.1.11 host process after `SDLGPU` created its Vulkan device/instance;
the `-gpu host` run above is the successful emulator GPU path. That emulator
host crash is not a real-device result.

## Real-device verification (2026-12-19, partial)

A real Android 16 device was attached over adb:

```text
adb serial 10AD8R04UC00230
vivo V2301A (PD2301), Android 16 (SDK 36), arm64-v8a
1260x2800, density 560 (3.50 scale), 104px top display cutout
```

Evidence is stored locally under `build/android_evidence/real_device/`
(ignored build output; not a release artifact).

Core probe APK (`platform/android`, arm64-v8a only, 4,680,725 bytes):

```text
first_frame platform=android backend=gpu driver=SDL3 GPU (Vulkan/SPIR-V)
renderer=1 input=0x3f services=0x3d fonts=0x1
pixel=1260x2800 logical=360x800 layout=360x800 scale=3.50 presents=1 software=0
```

- Touch: tap produced `pointer_down/up id=2 type=1 x=180.1 y=400.1
  pressure=1.00/0.00`; a post-resume tap produced `x=180.1 y=428.7`.
- Rotation: lock 1 produced `window_event type=8 width=2800 height=1260`, and
  lock 0 restored `1260x2800`.
- Back: `key_down key=27` -> `back/escape requested quit` -> clean shutdown
  (`presents=13 software=0`).
- Home/resume originally exposed a real-device bug: the first resumed GPU
  present returned `WY_ERR_GPU` (`GPU presentation failed`) because SDL3
  recreated the Android surface/swapchain and returned a null swapchain texture
  once, and restored/exposed events did not request a repaint when metrics were
  unchanged. Fixed in core (`gpu_renderer.cpp` swapchain retry for visible
  windows; `window.cpp` restored/maximized/exposed request a repaint) and
  covered by `wenyi_window_tests --fake-only`. After the fix, resume repaints
  and touch input works on the real device.

Go binding harness APK (`examples/androidapp`, built from the `go-wenyi`
workspace, arm64-v8a only, 4,465,609 bytes):

- Launched on the same device with `libwenyi.so` resolved from the APK native
  library directory; Vulkan/SPIR-V rendering, the focused text input and the
  on-device soft keyboard were visible.
- `adb shell input text hello` / `abc` updated the input; after HOME/resume the
  frame repainted, the input text and keyboard/candidate bar remained active,
  and a subsequent rotation rendered in landscape. Screenshots:
  `go_fresh_abc.png`, `go_resume_abc_def.png`, `go_fixed_rotation2.png`.
- Go binding harness in `go-wenyi` is a separate probe; the full
  `go-wenyi-vant` mobile gallery was also packaged and launched on the real
  device (`go-wenyi-vant/examples/androidapp`, arm64-v8a debug APK 5.2 MB):
  Vulkan/SPIR-V rendering, touch navigation, the on-device soft keyboard and
  Chinese UI copy render. The first launch exposed a core font-fallback bug in
  stb-only (Android) builds: fallback font files were never loaded, so CJK
  text drew as `?`. Fixed by loading TrueType system fallback faces through
  stb_truetype in `src/text/font.cpp` and adding the vivo TrueType fallback
  candidates (`DroidSansFallbackBBK.ttf` etc.) to
  `AndroidSystemFontFallbackCandidates()`; the Vant gallery now renders
  Chinese via the on-device fallback font. Evidence screenshots:
  `vant_home2.png`, `vant_components.png`, `vant_resume.png`,
  `vant_rotation.png`.
- Mobile interaction fixes (emulator x86_64 API 35, clean debug APK, 2026-12-19):
  pointer/touch drag scrolling for native `ScrollArea`/`List`, click
  cancellation after drag slop, wider touch hit target for internal
  scrollbars, backspace/delete/caret/home/end key handling for `Input`/
  `TextArea` (UTF-8 codepoint and selection aware), automatic root layout
  insets from SDL safe area plus Android `WindowInsets.Type.ime()` (no public
  app ABI field added; root background keeps the full window), throttled
  inset polling to catch delayed/stale IME callbacks, and focused-editor
  reveal inside its scroll parent when the keyboard contracts the viewport.
  Emulator evidence: swipe moved the gallery content, tapping the first
  patterns `Input` opened the soft keyboard (`mInputShown=true`), Back hid it
  and the layout restored, tapping the same field reopened it, typing and
  Backspace/Delete updated the field, and a lower `TextArea` scroll-revealed
  above the IME; `build/android_evidence/emulator_mobile_fixes/clean/`.
  Core C ABI and unit tests `wenyi_cabi_communication` and `wenyi_tests` cover
  the pointer/editor-key/inset layout behavior. Real-device rerun of keyboard/
  delete/inset interaction paths remains pending; the prior real-device
  evidence above remains the earlier physical-device evidence.
- Mobile scrollbar and scroll-response changes (2026-12-19): default core
  scrollbar thickness is now 4dp (`ViewConfiguration.SCROLL_BAR_SIZE` on
  Android is 4 dips), half the previous 8dp, keeping the neutral rounded
  transparent-track style and wider touch hit target. ScrollArea offset changes
  no longer call `ApplyStateStyle`/`MarkDirty`/`InvalidateLayout`: immediate
  scrolling is paint-only and scoped to the changed viewport/indicator.
  `ApplyStateStyle` now skips layout invalidation when the computed style is
  unchanged and uses paint-only dirtying for paint-only style changes. Touch
  drags sample velocity and release launches a core-owned inertial fling
  (exponential decay 4.2/s, stop threshold 24 logical px/s) advanced by
  `wy_window_frame(dt)`; the Go `Window.Run` loop drives `WindowFrame` when
  core motion/frame state requires it. Unit/C ABI tests cover paint-only
  scrolling, fling acceleration/cancellation and editor keys.
  Real-device evidence (vivo V2301A): scrollbar thumb width measured 27px
  (old 8dp) -> 13px (new 4dp, density 3.5); `screenrecord` frame extraction
  shows continued decelerating motion after finger release (settled in ~1s);
  a temporary stage diagnostic build showed scroll frames with `layout=0`,
  paint ~150-250us, encode ~1.5-3ms, submit ~0.7ms. Evidence:
  `build/android_evidence/real_device/scroll_smooth/` and
  `build/android_evidence/emulator_mobile_fixes/scroll_smooth/`. Pending
  optimization (explicitly paused): SDL `SDL_WaitForGPUSwapchain` prewait was
  measured at ~17-20ms, keeping scrolling frames around 21-24ms on the 60Hz
  display (~42-48fps); reaching stable 60fps/browser-like present pacing is
  still open.
- Gaps still open for this row: `AccessibilityNodeInfo` bridge, full
  QWERTY/CJK composition commit/candidate assertions, bundled Android
  CJK/RTL/emoji corpus and color emoji, release signing/AAB, CI, 60fps present
  pacing/performance budgets and device-loss/soak.

## Known gaps and blockers (honest `partial` status)

- **Real device**: real-device evidence above covers the core probe and the Go
  binding harness on one arm64 device (`vivo V2301A`, Android 16), including
  Vulkan/SPIR-V rendering, touch, rotation, back and Home/resume after the core
  fix. The row remains `partial` because the release gates below are still
  missing; emulator runs remain explicitly emulator-only.
- **Accessibility**: `AccessibilityNodeInfo` is not wired. The adapter reports
  `a11y_available() == false`; `a11y_attach` calls the contract stub in
  `src/adapters/android/android_platform_support.cpp`, which returns false and
  reports state `kNotWired`. A Java `AccessibilityNodeProvider`/JNI bridge is
  required before enabling it.
- **Safe area / cutouts / keyboard**: core now queries `SDL_GetWindowSafeArea`
  plus Android `WindowInsets.Type.ime()` through the platform adapter and
  applies the insets as implicit root content insets in layout; the scene root
  border box stays full-window for background painting. Insets are polled
  (throttled) and refreshed on SDL safe-area/keyboard events so delayed or
  stale show/hide callbacks do not leave the content squeezed. The frozen app
  C ABI still has no public safe-area field (no ABI change was needed). The
  emulator verifies content starts below system bars and reflows above the
  IME; a physical-device rerun of this new behavior is still pending.
- **Touch, scroll and editing**: `ScrollArea`/`List` accept pointer/touch drag
  scrolling with click cancellation, text editors accept native
  backspace/delete/caret keys and selection erase, and focusing/typing with
  the IME shown reveals the focused field above the keyboard. Scroll offsets
  are paint-only (no full layout pass), the default scrollbar is 4dp, and
  touch release runs a core inertial fling. The emulator verified the input,
  keyboard and inset paths; real-device verification covered the 4dp
  scrollbar, drag scrolling and fling deceleration, while the latest
  input/keyboard/inset paths still await a physical-device rerun. 60fps
  present pacing remains an explicitly paused follow-up.
- **IME**: the adapter wires `SDL_StartTextInputWithProperties`,
  `SDL_StopTextInput`, `SDL_SetTextInputArea` and SDL3 text-input/editing/
  candidate events, and SDLActivity provides the Android `InputConnection`.
  On the real device the soft keyboard, ASCII text input and the candidate bar
  were exercised; full QWERTY/CJK composition commit and candidate selection
  assertions are still not covered.
- **System fonts**: the Android `/system/fonts` fallback candidate list is
  wired and host-tested; the probe reports `fonts=0x1` (at least one fallback
  found on the device), but the bundled CJK/RTL/emoji corpus has not been
  rendered on Android and color emoji rasterization remains unwired.
- **Lifecycle completeness**: focus/background/suspend/restore/quit and
  orientation resize were observed on emulator and real device; device-loss/
  context-recreation soak, multi-window (Android SDL3 supports one window), and
  native drag-drop are not covered.
- **Packaging/CI/perf**: debug APK only (no release signing/AAB/install-consumer
  job), no Android CI job, and no final Android performance budget. First
  stage measurements exist for scroll frames (paint-only layout=0, paint
  ~150-250us, encode ~1.5-3ms, submit ~0.7ms) but SDL swapchain prewait
  (~17-20ms) still limits scrolling to ~42-48fps on the 60Hz device; 60fps
  present pacing is a known paused follow-up.
- Desktop-only routes correctly report unavailable/unsupported on Android:
  custom chrome, window parenting/modal, live resize callbacks, cursor shapes,
  pointer capture and drag/drop.
