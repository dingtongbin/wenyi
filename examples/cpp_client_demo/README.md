# C++ client API browser

Official demo for the public wenyi API surface:

- `wenyi::client` — thin RAII C++17 wrapper over the public C ABI, including the
  123-function application runtime tier and optional diagnostics wrapper;
- `wenyi::ui` — composable retained UI plus runtime-backed `State<T>`/`bind_*`.

The demo is a complete API browser, not a component gallery. A top navigation
bar provides the project GitHub link and an English/Chinese language switch
(English by default). The left sidebar is a compact category navigator built
from native `ScrollView` + `Button` components. Pages show one language at a
time: the Overview page lists every category with its count and summary, and
opening a category page renders every entry inline with the selected-language
summary, public signature list and a live native demo where the API is
demonstrable. APIs that cannot be demonstrated as controls (Canvas, most
runtime/diagnostics calls, low-level client types) get an inline API-only
introduction. Two additive C ABI capability probes have live native
`Text`/`Button` demos (`wy_app_supports`, `wy_diagnostics_schema_version`); all
other runtime and diagnostics entries are marked API-only honestly.

The catalog is static and generated from the public headers by
`tools/generate_demo_api_catalog.py`. It currently contains 537 entries across
33 category records (Overview plus 32 category pages): 374 C ABI exports
(200 app = 152 core + 48 component, 123 app runtime, 51 diagnostics), 137 public
C++ client/UI types (118 classes/structs + 19 enums), 972 public methods
(owner/name) and 25 public free functions. Forty entries have live demo
branches: the original 38 UI demos plus the two additive C ABI probes. The
five C++ client runtime categories cover App Runtime (15), App Components (13),
App Pages (15), App Windows & Tasks (8) and Diagnostics (2).

`tools/check_demo_api_coverage.py` compares the catalog with every `WY_API`
export in `wenyi.h`, `wenyi_components.h`, `wenyi_app.h` and
`wenyi_diagnostics.h`, every public C++ client/UI type, every public method
(owner-page or verified on a documented base page), and every public free
function outside namespace detail. It also checks category metadata, bilingual
entry/category descriptions, category-only navigation, demo branches and
duplicate catalog/branch identifiers, and runs as CTest
`wenyi_demo_api_coverage`.

The demo uses only public `wenyi::ui` elements and `wenyi::client` value types.
It creates no raw nodes, performs no custom drawing, imports no SDL/Win32, and
adds no local palette, theme, card, shadow or animation.

## Run

Built by the top-level `CMakeLists.txt`:

```sh
build/dev/wenyi_cpp_client_demo
build/dev/wenyi_cpp_client_demo --headless --frames 3 \
  --capture api_browser.bmp --tree api_browser.json
build/dev/wenyi_cpp_client_demo --headless --frames 3 --scroll-probe
build/dev/wenyi_cpp_client_demo --headless --frames 3 --scroll 600
```

`--scale` sets physical pixels per logical unit (`0` keeps the default;
headless captures use `1.0`/`1.5`). `--renderer auto|gpu|software` selects the
renderer for a headless run; an interactive run still defaults to the GPU.
`--gpu-driver <name>` selects the GPU backend (for example `d3d12` or `vulkan`);
the default follows the framework's Vulkan/SPIR-V GPU path, `--gpu-driver d3d12`
uses the lower-memory native D3D12 path, and `--renderer software` uses the CPU
backend.
`--category <name-or-entry-id>` opens a category page; an ASCII entry id is the
portable key when the Windows command-line code page cannot carry the category
name's middle dot. `--language en|zh` selects the initial page language
(default `en`).

The catalog is validated by `wenyi_demo_api_coverage`; headless capture and
scroll probes are available as CTest targets.

## Interactions

- Use the top navigation bar's language button to switch the whole page
  between English and Chinese (all visible page text follows the selection).
- Activate the top navigation bar's GitHub icon to open the project page.
- Activate a sidebar category to open that category page.
- The Overview page lists every category with counts and summaries; activate a
  category there to open it.
- A category page renders every entry in that category inline. Demo entries each
  own independent state, so interacting with one does not change another.
- Demo pages use the normal component behavior: buttons activate, inputs accept
  text, form controls change state, lists select, scroll views scroll, and
  modal/notification/tooltip/overlay pages use native overlay behavior.
- The catalog summary reports `clicks`, `name` and `progress` state.
