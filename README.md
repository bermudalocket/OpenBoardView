# OpenBoardView (Fork) [![Build Status](../../actions/workflows/make_packages.yml/badge.svg?event=push)](../../actions/)

A public fork of [OpenBoardView/OpenBoardView](https://github.com/OpenBoardView/OpenBoardView) (based on upstream `9.95.2`), hosted at [github.com/bermudalocket/OpenBoardView](https://github.com/bermudalocket/OpenBoardView).

OpenBoardView is a cross-platform C++17 / SDL2 / Dear ImGui / SQLite3 PCB board viewer—originally intended as a replacement for Test_Link and Landrex—extended in this fork with persistent board editing, revisions, BOM metadata, component classification, user-added footprints/BGAs, fine-tune pad editing, net coloring, and JSON/KiCad export.

> **Note:** The former serial multimeter integration and its hardware-backed UI have been removed in this fork.

[![Walkthrough of OpenBoardView R7.2](http://img.youtube.com/vi/6CrNRo1UP5g/0.jpg)](http://www.youtube.com/watch?v=6CrNRo1UP5g "OpenBoardView R7.2 demonstration, with voice-over")

![OpenBoardView board view](asset/screenshot.png)

![Common net pin halo](asset/screenshot-halo.png)

![Part searching](asset/screenshot-partsearch.png)

---

## Features

### Fork Additions

- **Persistent SQLite board editing & schema migrations** — Edits, metadata, geometry, and session state are saved in a per-board SQLite sidecar (`<board>_<ext>.sqlite3`, e.g., `board.brd` → `board_brd.sqlite3`). Databases are created lazily on first write, include idempotent migrations up to `PRAGMA user_version = 16`, and fall back to read-only access for existing databases with schema `>= 13`.
- **Undo/redo** — Closure-based undo/redo stack (up to 100 entries) with `Ctrl+Z` / `Ctrl+Y` (or `Ctrl+Shift+Z`), status banners, and write-error reporting that keeps failed actions retryable.
- **Revisions & per-revision state** — Manage board revisions via **File → Board Revisions...** or the **Revision** menu. Override component values, pin-net assignments, population status (DNP / copper bypassed), and visibility per revision.
- **Unified Quick Edit & docked sidebar** — Right-clicking a component, pin, net, or annotation opens a single **Quick Edit** modal combining details, footprint geometry, net/pin actions, and annotations. A docked left sidebar provides **Part List**, **Net List**, **Components By Size**, and **Issues** tabs.
- **BOM metadata** — Store reusable part templates, metadata, and pin details in the SQLite sidecar and browse/apply them from the **BOM** tab in the right info pane.
- **Component classification** — Expanded component types (including diode variants such as Schottky, Zener, TVS, photodiode, varactor, PIN, and LED; inductor/filter subtypes including RF inductor, ferrite bead, diplexer, filter ferrite bead, and RF choke) plus transistor subtypes (**NPN**, **PNP**, **NMOS**, **PMOS**, **Pre-biased NPN**, **Pre-biased PNP**, or custom) with **R1**/**R2** resistor notation for pre-biased BJTs.
- **User-added components, footprints & BGAs** — Create new boards (**File → New Board...**), place custom footprints (with package, QFN, and FBGA presets via **File → Add Component...**), duplicate components with or without pins/nets, resize the board outline (**File → Resize Board...**), and draw daughterboard outlines or reference shapes (**File → Reference Shapes...**).
- **Component snapping** — Edge and alignment snap guides assist when moving components on the board.
- **Fine-tune pad editing** — Interactive per-component pad editor supporting drag snapping, pin alignment, respacing, JEDEC presets, and FBGA grid extension. User-facing dimensions are exposed in millimeters (mm); internal board coordinates remain in mils (`1 mil = 0.0254 mm`).
- **Test-pad splitting** — Split 2-pin components/test pads with **Split into two test pads**, persisted in `test_pad_splits`.
- **Temporary pad connections** — Link pairs of pads without overwriting their underlying net assignments (persisted in `pad_connections` and exported to JSON).
- **Net coloring & duplicate-net handling** — Assign custom per-net colors, generate color gradients with the Auto-Color dialog, merge nets, and classify nets automatically during **Duplicate with pins** to decide which nets are preserved vs. renamed.
- **JSON v2 & subgraph export** — Export full boards as JSON schema version 2 (**File → Export Board as JSON...**) or circuit subgraphs as `openboardview_subgraph` schema version 1.
- **KiCad IC symbol/schematic export** — Generate a reusable `.kicad_sym` library, project `sym-lib-table`, and `.kicad_sch` schematic for a selected IC and open it directly in `eeschema`.
- **C++17 build & headless unit tests** — Targets C++17 with an optional headless `obv_tests` suite (20 `Test*` suites) runnable via CTest without SDL graphics or Dear ImGui rendering.

### Core Viewing Features

- Annotations (stored per board in the SQLite sidecar)
- Realistic part, pin, and irregular outline rendering (including connectors and non-orthogonal passives)
- Drag-and-drop file opening and recently used file history
- Adjustable DPI for HiDPI / 2K / 4K displays
- Multiple concurrent instances
- External PDF schematic bridge (Evince on Linux, SumatraPDF on Windows)

---

## Prerequisites

### macOS

```sh
brew install cmake sdl2
```

If `build.sh` fails with:

```text
urllib.error.URLError: <urlopen error [SSL: CERTIFICATE_VERIFY_FAILED] certificate verify failed: unable to get local issuer certificate (_ssl.c:997)>
```

run `/Applications/Python3.x/Install Certificates.command`.

### Ubuntu

```sh
apt-get install git build-essential cmake libsdl2-dev libgtk-3-dev
```

### Fedora

```sh
dnf install @development-tools
dnf install SDL2-devel gtk3-devel fontconfig-devel cmake
```

*(Python 3 is also required at build time to generate the GenCAD grammar header, and at runtime for KiCad IC export.)*

---

## Building & Installation

1. **Clone the repository**

   ```sh
   git clone --recursive https://github.com/bermudalocket/OpenBoardView.git
   cd OpenBoardView
   ```

2. **Build**

   ```sh
   ./build.sh
   ```

   Useful `./build.sh` flags:
   - `--debug` — build a debug configuration
   - `--recompile` — delete the selected build directory before rebuilding
   - `--no-fast` — force Unix Makefiles in `release_build/` or `debug_build/`

   On native Linux builds, `./build.sh` automatically uses Ninja, `ccache`, and `mold` (when all three are installed) in `build-fast/` or `build-fast-debug/`, installing into `./bin/openboardview`.

3. **Sign the macOS bundle** *(macOS only)*

   ```sh
   codesign --force --deep --sign - ./openboardview.app
   ```

4. **Run**

   ```sh
   ./bin/openboardview
   ```

   or:

   ```sh
   ./openboardview.sh
   ```

   or on macOS:

   ```sh
   open ./openboardview.app
   ```

### Incremental Builds & Tests

The headless unit test target `obv_tests` is enabled by default (`OBV_BUILD_TESTS=ON`):

```sh
# Build and run the full headless test suite (using build-fast/)
cmake --build build-fast --target obv_tests
ctest --test-dir build-fast --output-on-failure

# Run a single test suite by substring (or list all suites)
./build-fast/src/openboardview/obv_tests --list
./build-fast/src/openboardview/obv_tests FineTune

# Incremental app rebuild without reconfiguring or reinstalling
cmake --build build-fast --target openboardview
```

If you used a different build directory (such as `release_build/` or `debug_build/`), substitute that directory name in the commands above. To configure manually with CMake without `./build.sh`:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target openboardview obv_tests
ctest --test-dir build --output-on-failure
```

---

## Usage & Keyboard Shortcuts

Default bindings (customizable in Keyboard Preferences and persisted in `obv.conf`):

| Shortcut | Action |
| --- | --- |
| `Ctrl+O` | Open file select dialog |
| `Ctrl+Q` | Quit |
| `Ctrl+Z` | Undo last edit |
| `Ctrl+Y` / `Ctrl+Shift+Z` | Redo last edit |
| `/`, `Ctrl+F` | Search for component or net |
| `ESC` | Close dialog/popup, or clear search results and highlighted items |
| `w` / `a` / `s` / `d`, Numpad `8`/`4`/`2`/`6`, Click-drag | Pan viewport over board |
| `x`, Numpad `5` | Reset zoom and center |
| Mouse scroll, `-` / `=`, Numpad `-` / `+` | Zoom out / in |
| `Space`, Middle mouse click | Flip board |
| `m` | Mirror board across Y-axis |
| `r`, `.`, Numpad `Del` | Rotate clockwise |
| `,`, Numpad `0` | Rotate counter-clockwise |
| `p` | Toggle pin display |
| `i` | Show / hide information panel |
| `k` | Select Part List |
| `l` | Select Net List |

---

## Set Component Values by Revision

Right-click a component on the board or in the **Part List** to open **Quick Edit**.

1. Use the component details section to edit values, component type, identification, and population status, and the **Footprint** section for movement, rotation, and package sizes.
2. Choose a revision under **Value for**.
3. **Board default** supplies the value shown in the combined view and in any revision without a saved override.
4. Click **Use board default** to clear the override for the selected revision.

Saved per-revision overrides are exported under `revision_values` in the board JSON export (and revision-specific population states under `revision_states`).

---

## Export a Board as JSON (Schema v2)

Open a board and choose **File → Export Board as JSON...**. The default path appends `.json` to the board filename. Schema version 2 captures the circuit across both sides and all revisions:

- `revisions` — list of board revision names.
- `components` — object indexed by original reference designator. Each entry includes `original_refdes`, current `refdes`, `type`, `dnp` (plus optional `copper_bypassed`), saved metadata (`manufacturer`, `manufacturer_code`, `ic_name`, `top_mark`, `revision`, `tolerance`, `max_voltage_v`, value, `diode_direction`), any named `package`, optional `revision_values`, `revision_diode_directions`, and `revision_states`, and an ordered `pins` array (for ICs, this is the pinout or ballout).
- `nets` — object keyed by original net name, recording `original_name`, current `name`, `custom_name`, power/ground flags, saved voltages/colors, and `merged_nets`. Disconnected pins have a `null` `net`.
- `test_pads` — standalone test contacts using the same net keys.
- `pad_connections` — saved temporary pad connections with `first` and `second` endpoints (`component` + zero-based `pin_index`, or zero-based `test_pad_index` into `test_pads`). These links preserve the pins' existing net assignments.

### Transistor Subtypes & Pin Functions

- In **Quick Edit** for a transistor, select a preset subtype (**NPN**, **PNP**, **NMOS**, **PMOS**, **Pre-biased NPN**, **Pre-biased PNP**) or enter a custom subtype. The saved subtype is drawn on the footprint.
- For a pre-biased BJT, enter **R1 (input to base)** or **R2 (base to emitter)** in resistor notation such as `4.7k` and click **Apply resistor values**. The JSON export includes `transistor_subtype` and any entered `transistor_r1` / `transistor_r2`.
- Use **Set Function** in the pin context menu to label terminals (e.g., gate, source, drain). Exports preserve these labels alongside original and current pin numbers.

*(Subgraph JSON exports use `schema: "openboardview_subgraph"` and `schema_version: 1` with `geometry_units: "mil"`.)*

---

## Export an IC to KiCad

1. Select an IC and click **Export to KiCad** in **Component Info** (right info pane).
2. Inspect the preview showing pad numbers and pin names. Saved pin functions take precedence over board pin names and net names; all exported pins use the KiCad electrical type *unspecified*.
3. Choose the parent folder (defaults to beside the board file) and click **Export and open in KiCad**.

Each export creates a new folder containing:
- `symbol.kicad_sch` — schematic with the IC placed
- `symbol.kicad_sym` — reusable symbol library (`OpenBoardView`)
- `sym-lib-table` — project library table referencing `symbol.kicad_sym`
- `symbol.kicad_pro` — KiCad project file

The exporter (`utilities/kicad_export.py`, bundled alongside the built binary) uses Python 3 and `eeschema`:
- With **KiCad 11** (including `10.99` development builds) and compatible `kicad-python` bindings installed in that Python interpreter, it places the symbol through the KiCad schematic API and falls back to the generated schematic if the API is unavailable.
- **KiCad 9 and 10** open the generated schematic directly.
- On Linux, ensure `python3`, `eeschema`, and `kicad-cli` are on `PATH`.

---

## Developer & Architecture Docs

- [`AGENTS.md`](AGENTS.md) — contributor and coding-agent conventions, navigation workflow, and build/test commands.
- [`ARCHITECTURE.md`](ARCHITECTURE.md) — subsystem map, entity ownership, SQLite schema, rendering, input/dialog lifecycle, undo/redo, and invariants.
- [`TASK_MAP.md`](TASK_MAP.md) — task-to-file routing and cross-cutting synchronization checklists.
- [`utilities/repo_index.py`](utilities/repo_index.py) — local deterministic symbol, translation-unit, include, schema, and test query CLI.

---

## License

Licensed under the MIT License. See [`LICENSE`](LICENSE) for full text.

Copyright (c) 2016 Chloridite and OpenBoardView contributors.
