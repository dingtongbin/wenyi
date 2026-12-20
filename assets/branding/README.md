# wenyi branding assets

The wenyi mark is a solid green **W** on white. Its upper outer arms extend
horizontally outward, the central peak is raised, and the left valley sits
noticeably higher than the right valley. The sharp miter outline is softened
with a small `12`-unit corner fillet so the tips stay crisp without looking
needle-sharp. The artwork is a single solid-color vector path with no gradient,
shadow, tile, font dependency or bitmap tracing.

## Files

| File | Use |
| --- | --- |
| `wenyi-mark.svg` | Primary logo: green W on a white 512x512 artboard |
| `wenyi-mark-transparent.svg` | Green W with a transparent background, tight bounds |
| `wenyi.ico` | Windows icon from 16, 24, 32, 48, 64, 128 and 256 px white-bg exports |
| `wenyi-brand-sheet.png` | Visual overview across icon sizes |
| `png/` | White-background PNG exports (16 to 1024 px) plus a transparent 1024 px mark |

## Exact geometry

- Artboard: `512 x 512`, white `#FFFFFF`.
- Mark color: green `#0A9F5A`.
- Construction: `56`-unit stroke around the centerline below, square arm ends,
  miter outline, then `12`-unit quadratic fillets on convex corners.
- Centerline control points in centered coordinates (origin at `256,256` before
  visual centering, y down):

```text
(-184,-61) -> (-126,-61) -> (-62,47) -> (0,-97) -> (62,97) -> (126,-61) -> (184,-61)
```

The resulting outer bounds are `424 x 325.494` units (aspect ratio `1.3026`),
centered with `44` units of horizontal margin and `93.253` units of vertical
margin. The left valley centerline is 50 units higher than the right valley
centerline; the central peak centerline rises 36 units above the horizontal arm
centerline.

## Usage rules

- Use `wenyi-mark.svg` or `wenyi.ico` on the white background; keep the green
  solid and do not add gradients, outlines, shadows or rotation.
- Use `wenyi-mark-transparent.svg` when placing the mark on another clean light
  surface. Keep clear space around the mark of at least 24 units (about 5% of
  the artboard).
- Minimum icon size is 16 px; prefer 32 px or larger for taskbar and app icons.
- Do not stretch or crop the mark; use the vector source when a different pixel
  size is needed.

## Provenance and license

The mark is original wenyi vector artwork generated from the exact geometric
parameters above. SVG files are the editable masters; the PNG exports and
Windows ICO are rendered from them.

SPDX-License-Identifier: Apache-2.0
