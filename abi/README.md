# Public API lock

The current release version is **0.1.0**. `abi/wenyi.api.lock.json` is the
public API/ABI drift-detection snapshot; `abi/wenyi.api.txt` is the readable
declaration list generated from it.

The lock records:

- product version (`0.1.0`);
- public header hashes for `wenyi.h`, `wenyi_3d.h`, `wenyi_media_core.h`,
  `wenyi_components.h`, `wenyi_app.h`, `wenyi_diagnostics.h`,
  `wenyi_platform.h`, `wenyi_backend.h` and `wenyi.hpp`;
- the 201-function app C surface (153 core + 48 component exports);
- separate application runtime, diagnostics, platform, backend and 3D
  (`wy3d_`) resource tiers;
- the separate optional external media-core plugin tier (one
  `wy_media_core_get_api` entry point, dynamically loaded by MediaView type 29
  and never counted in the 201-symbol app surface);
- 64-bit and 32-bit public structure layouts.

The machine-readable component contract is `schemas/component.schema.json`.
Diagnostics schemas are under `schemas/`.

## Check

```sh
python tools/check_api_freeze.py --layout-probe build/dev/wenyi_layout_probe.exe
python tools/check_layout_32.py
```

The same checks run in CTest as `wenyi_api_freeze` and `wenyi_api_freeze_32`.
CI must not run the lock update command.

## Intentional public API change

1. Update the owning public header first:
   - app core: `include/wenyi/wenyi.h`
   - 3D resource tier: `include/wenyi/wenyi_3d.h`
   - optional external media-core plugin tier: `include/wenyi/wenyi_media_core.h`
   - component runtime: `include/wenyi/wenyi_components.h`
   - application runtime: `include/wenyi/wenyi_app.h`
   - diagnostics: `include/wenyi/wenyi_diagnostics.h`
   - platform adapter: `include/wenyi/wenyi_platform.h`
   - render backend: `include/wenyi/wenyi_backend.h`
2. Update the C++ client, examples, consumers and tests for the changed tier.
3. Update public documentation in `manual/` when behavior or usage changes.
4. If a layout changed, regenerate the layout probe with
   `python tools/generate_layout_probe.py`.
5. If public symbols changed, regenerate the ABI symbol probe with
   `python tools/generate_api_symbol_probe.py`.
6. Rebuild `wenyi_layout_probe` and `wenyi_api_symbols`.
7. Regenerate both x64 and x86 lock data:

   ```sh
   python tools/check_layout_32.py --update
   ```

   The 32-bit step reuses the layout probe compiled by a real i686 toolchain and
   preserves both layout snapshots.
8. Review the diff of `abi/wenyi.api.lock.json` and `abi/wenyi.api.txt` and
   include it with the corresponding source, test and documentation changes.

The lock must not be edited by hand. `--update` is a deliberate maintainer
action, not a CI action. The 32-bit gate skips only when no i686 compiler is
installed; it never compares a 32-bit target with the x64 lock.

See [manual/c-abi.md](../manual/c-abi.md) for the public ABI rules and
[manual/issues-and-prs.md](../manual/issues-and-prs.md) for contribution
guidance.
