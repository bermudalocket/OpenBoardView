# OpenBoardView Architecture

Personal fork of OpenBoardView (upstream `9.95.2`), a C++17 / SDL2 / Dear ImGui / SQLite3 PCB board-viewer extended with persistent board editing, revisions, BOM metadata, user-added components/BGAs, fine-tune pad editing, net coloring, and JSON/KiCad export.

Use `TASK_MAP.md` for task-to-file routing and `python3 utilities/repo_index.py` for live symbol/TU/schema queries.

---

## 1. Subsystem Map & Dependencies

```
main_opengl.cpp (SDL2 event loop, CLI, idle throttling)
 ├── Renderers/ (ImGuiRendererSDL -> GL1 / GL3 backends)
 ├── Platform shims (platform.h, unix.cpp, win32.cpp, osx.mm)
 └── BoardView (root UI & application controller; split across 31 BoardView*.cpp TUs)
      ├── FileFormats/ + Crypto/  ──► BRDFileBase ──► BRDBoard (implements Board)
      ├── Board model & pure logic (Board, ComponentTypes, ComponentFootprint,
      │     ComponentSnap, DuplicateNet, FineTune, NetColor, TransistorClassifier, vectorhulls)
      ├── Persistence (BoardState [4 TUs] + BoardStateSQLite + Annotations)
      ├── Sidebars & Search (PartList, NetList, Searcher, SpellCorrector)
      ├── GUI chrome & prefs (GUI/Config, ColorScheme, Fonts, DPI, BackgroundImage,
      │     GUI/Preferences/*, GUI/Help/*, GUI/widgets, confparse, history)
      ├── Keyboard shortcuts (UI/Keyboard/KeyBindings, KeyBinding, KeyModifiers)
      ├── Exports (BoardViewExport, BoardViewKiCad, KiCadSymbol, utilities/kicad_export.py)
      └── External PDF viewer (PDFBridge/ Evince [GIO] / Sumatra [DDE])
```

### Dependency Boundaries
- **Headless / testable core** (compiled into `obv_tests` without `imgui` or `BoardView`): `Board`, `BoardState*`, `annotations`, `ComponentFootprint`, `ComponentSnap`, `ComponentTypes`, `DuplicateNet`, `FineTune`, `NetColor`, `TransistorClassifier`, `utils`, `vectorhulls`. Note: `Board.h` includes `imgui/imgui.h` for `ImVec2` only; `obv_tests` adds `${IMGUI_INCLUDE_DIRS}` without linking `libimgui.a`.
- **Unidirectional sidebar widgets**: `PartList` and `NetList` hold read-only views and invoke `BoardView` callbacks; they never mutate `Board` or `BoardState` directly.
- **Pimpl dialog states**: `BoardView.h` forward-declares feature UI structs (`AddComponentState`, `BoardResizeState`, `DuplicatePinsDialogState`, `FineTuneState`, `NetColorDialogState`, `ReferenceShapeState`, `KiCadExportDialog`) defined inside their owning `.cpp` files to limit header rebuild fan-out.

---

## 2. Core Data Structures, Ownership & Lifecycle

### Board Entity Graph (`src/openboardview/Board.h`, `BRDBoard.h`)
- `BoardView` owns `std::unique_ptr<BRDFileBase> m_file` and `std::unique_ptr<Board> m_board` (concrete type `BRDBoard`).
- `BRDBoard` owns:
  - `SharedVector<Component> components_` (`std::vector<std::shared_ptr<Component>>`)
  - `SharedVector<Pin> pins_`
  - `SharedVector<Net> nets_`
  - `SharedVector<Point> outline_points_` and `std::vector<std::pair<Point, Point>> outline_segments_`
- Cross-references:
  - `Component::pins` and `Net::pins` hold `std::shared_ptr<Pin>`.
  - `Pin::component` is `std::weak_ptr<Component>` (accessed via `Pin::GetComponent()`) to avoid reference cycles and prevent retained pins from keeping deleted components alive.
  - `Pin::net` is a non-owning raw `Net *` pointing into `Board::Nets()` (or `nullptr` for DNP/detached pins).
- Special synthetic entities created by `BRDBoard`:
  - Dummy component `"..."` (`kComponentTypeDummy`, `Component::is_dummy()`) owns standalone board test pads.
  - Special net `"UNCONNECTED"` (`BRDBoard::kNetUnconnectedPrefix`) groups unconnected pins; `Pin::type` becomes `kPinTypeNotConnected` unless test pad.

### Application & Board Lifecycle
1. **Startup** (`main_opengl.cpp`):
   - `parse_parameters()` -> `SDL_Init` -> load `obv.conf` (`Confparse`) and `obv.history` (`FHistory`).
   - Auto-stage `fhistory.history[0]` if no CLI `-i` file was passed.
   - Create `SDL_Window`, `ImGui::CreateContext()`, `Renderers::initBestRenderer()`, apply display scale, call `app.ConfigParse()`, load `Fonts`.
2. **Board Load** (`BoardView::LoadFile` in `BoardViewFile.cpp`):
   - Read file buffer -> dispatch format parser (`.fz`/`.cae` by extension using keys from `Config`; `.bom`/`.asc`/`.cst` by extension; others via `*File::verifyFormat(buffer)`).
   - `EnsureBoardOutline(*file)` synthesizes a padded bounding box if `< 3` outline points/segments exist.
   - Construct `BRDBoard(file.get())`.
   - `SaveViewState()` on outgoing board -> `BoardState::Load()` on incoming board -> `ResetBoardSessionState()` (cancels all interactive modes, clears undo/redo, resets dialogs/selections/caches, sets `m_closeBoardPopups = true`).
   - Swap `m_boardState`, `m_board`, `m_file` -> `InitializeBoardView()` -> `EPCCheck()` -> `CaptureOriginalBoardOutline()` -> `ApplyBoardOutlineBounds(false)`.
   - `m_annotations.Bind(&m_boardState); m_annotations.Load();`.
   - **`ApplyRenames()`** (`BoardViewEdits.cpp`) hydrates persisted state onto `m_board` in strict order:
     1. Net renames + `ClassifyNetPowerGround`
     2. Net merges (`netMergeSurvivors`, then same-display-name merges so ratsnest pointer-equality holds)
     3. Pin radius fallback (`0.5f` default -> `7.f` mils)
     4. Reconstitute `userComponents` + `userComponentPins` + apply `componentOffsets` (`includePins=false` because user pins are already absolute)
     5. Reconstitute `userBGAs` + apply `componentOffsets` (`includePins=!pinsAreAbsolute`)
     6. Component renames, explicit `componentTypes`, `componentICDetails`, `componentSources`, and refdes self-heal for un-overridden renamed parts
     7. Pin renames (`RestorePinNumbers`)
     8. Per-pin net overrides (`pinNets`; creates missing nets on the fly via `FindOrCreateNetByOriginalName`)
     9. Empty/DNP pins (`pinEmpty` detaches pins from nets)
     10. Native component outlines (`BuildComponentOutline`) + `componentOffsets` (`includePins=true`)
     11. `testPadSplits`
     12. `componentMerges` + `mergedComponentOffsets` (must follow per-pin overrides against original board-file owners)
     13. Permanent `pinDeleted` and `deletedComponents` (must follow splits/merges)
     14. `revisionPinNets` -> `RefreshRevisionPinNets()` -> `RefreshComponentSearch()`
   - Note: `componentSizes` and `pinAlignments` are applied lazily on draw via `PrepareComponentGeometry()` (`BoardViewRendering.cpp`).
   - Load per-board `<board>.conf` (`boardSettings`, `backgroundImage`, `pdfFile`, `pdfBridge.OpenDocument`) -> `CenterView()` -> `RestoreViewState()`.
3. **Shutdown** (`main_opengl.cpp`): `app.SaveViewState()` -> `Renderers::current->shutdown()` -> `ImGui::DestroyContext()` -> `BoardView::~BoardView()` closes `m_annotations` and `m_boardState`.

---

## 3. Persistence Mechanisms & Schemas

### Configuration & History Files
| File | Location | Owner | Purpose |
| --- | --- | --- | --- |
| `obv.conf` | `get_user_dir(UserDir::Config)` | `Confparse`, `Config`, `ColorScheme`, `KeyBindings` | Global preferences, colors, keybindings, decryption keys, quick buttons |
| `obv.history` | `get_user_dir(UserDir::Data)` | `FHistory` (`history.*`) | MRU board file list |
| `<board>.conf` | Beside board file (`.conf` ext) | `BoardSettings`, `BackgroundImage`, `PDFFile` | Per-board background image alignment, schematic PDF path, test-pad defaults |

### Per-Board SQLite Sidecar (`BoardState*`, `BoardStateSQLite.h`, `annotations.*`)
- **Path**: `BoardState::DatabaseFilename(path)` replaces the last `.` in the filename with `_` and appends `.sqlite3` (e.g., `board.brd` -> `board_brd.sqlite3`).
- **Lazy creation & read-only fallback**: `BoardState::Load()` does not create a DB if absent. If the file exists, `Open(false)` tries `SQLITE_OPEN_READWRITE`, falling back to `SQLITE_OPEN_READONLY` (sets `readOnly = true`, allows reading schema `>= 13` without migrating). First write calls `EnsureDatabase(true)` which creates/migrates the DB.
- **SQLite pragmas**: `busy_timeout(5000)`, `PRAGMA foreign_keys = ON`, and (when writable) `journal_mode = WAL`, `synchronous = NORMAL`. Multi-statement writes and migrations wrap in `SAVEPOINT` via `BoardStateSQLite::BeginSavepoint` / `FinishSavepoint`.
- **Schema version**: `PRAGMA user_version = 16` (`kCurrentSchemaVersion` in `BoardStateSchema.cpp`). `Annotations` shares `BoardState`'s `sqlite3 *` handle via `Annotations::Bind(&m_boardState)`.

#### SQLite Table Groups (`BoardStateSchema.cpp`, `BoardStateBOM.cpp`)
- **Identities & merges**: `renames(type, original, alias)`, `net_merge_survivors(absorbed, survivor)`, `component_merges(survivor, absorbed, dx, dy, angle, mirrored)`, `test_pad_splits(source, detached, pin, x, y, radius, retained_x, retained_y)`, `deleted_components`, `pin_deleted`.
- **Component metadata & values**: `component_types`, `measurements`, `revision_component_measurements`, `component_ic_details`, `component_sources`, `transistor_subtypes(component, subtype, r1, r2)`, `capacitor_dielectrics`, `component_max_voltages`, `component_tolerances`, `component_packages`, `component_datasheets`, `datasheet_pin_descriptions`.
- **Pin & net state**: `pin_nets`, `revision_pin_nets`, `pin_functions`, `pin_empty`, `pin_max_voltages`, `pad_connections(owner_a, pin_a, owner_b, pin_b, resolved_net)`, `net_voltages`, `net_colors`.
- **Revisions & visibility**: `board_revisions`, `active_revision(id=1)`, `component_empty(component, state)`, `revision_component_states`, `revision_hidden_components`.
- **Geometry & user entities**: `component_offsets`, `component_sizes(w, h, outline_only, pin_scale, fixed_pins, pin_layout_w, pin_layout_h)`, `aligned_pin_edges(component, pin, edge, u, v, radius)`, `test_pad_outlines`, `test_pad_shapes` (legacy), `board_outline_bounds(id=1)`, `daughterboard_outlines`, `reference_shapes`, `user_components`, `user_bga`, `user_component_pins` (has trigger `manual_pad_position` that clears stale `aligned_pin_edges` on insert).
- **BOM library**: `bom_parts`, `bom_part_pins` (`ON DELETE CASCADE`).
- **Session & notes**: `view_state(id=1)`, `selected_components`, `selected_pin(id=1)`, `annotations` (soft-deleted via `VISIBLE=0`, indexed on `VISIBLE`).

---

## 4. UI Architecture, Rendering, Dialogs & Events

### Frame Loop & Idle Throttling (`main_opengl.cpp`, `BoardViewUpdate.cpp`)
- `main_opengl.cpp` polls SDL events (`SDL_DROPFILE`, 2-finger `SDL_MULTIGESTURE` rotate/pinch-zoom, `SDL_QUIT`) and resets `framesUntilIdle = 30`. When idle (`framesUntilIdle == 0`), the loop sleeps `SDL_Delay(50)` without rendering.
- Each active frame calls `Renderers::current->initFrame()`, `ImGui::NewFrame()`, `app.Update()`, `ImGui::Render()`, `Renderers::current->renderFrame(clear_color)`.
- `BoardView::Update()` layout order:
  1. Close stale popups if `m_closeBoardPopups`
  2. Global shortcuts (`Open`, `Quit`, `PartList`, `NetList`)
  3. Main menu bar (`ImGui::BeginMainMenuBar()`), which also hosts modal dialog calls
  4. Status bar + optional `RenderComponentGeometryWarning()` banner -> `UpdateBoardSurface()`
  5. Board canvas window (`ImGui::Begin("surface", ...)`) -> input dispatch -> `backgroundImage.render()` -> `DrawBoard()` -> interactive overlays/gizmos/guides/resize handles
  6. `RenderOverlay()` (left sidebar `ShowSidebar()`, right info pane `ShowInfoPane()`, preferences/help windows)
  7. `ComponentRepairDialog()` + `HandlePDFBridgeSelection()`

### Canvas Rendering & Caching (`BoardViewRendering.cpp`)
- **Draw-list caching**: `DrawBoard()` renders static board layers into `m_cachedDrawList` split across `NUM_DRAW_CHANNELS` (`kChannelImages`, `kChannelFill`, `kChannelPolylines`, `kChannelPins`, `kChannelText`, `kChannelAnnotations`) only when `m_needsRedraw`, font size, clip rect, or font-atlas texture changes. Subsequent frames copy vertices/indices/commands via `AppendBoardGeometry()`.
- **Dynamic per-frame layers**: Drawn directly onto the surface window draw list after `AppendBoardGeometry()`: pad-connection preview, tooltips, annotations, component placement preview, reference shapes, daughterboard outlines, board resize preview, snap guides, axis move gizmo, 8-handle `PackageResizeHandles`, sticky box-select rect.
- **Coordinate transforms**: `CoordToScreen()` / `ScreenToCoord()` convert Y-up mil board coordinates <-> screen pixels, accounting for `m_current_side` (bottom side mirrors X), `m_rotation` (0..3 quarter turns CW), `m_scale`, `(m_dx, m_dy)`, `(m_mx, m_my)`, and `m_sidebar_width * 0.5f`.

### Dialog Lifecycle
- Most modals (`SearchComponent`, `ContextMenu`, `RenameDialog`, `VoltageDialog`, `NetColorDialog`, `DuplicatePinsDialog`, `CxnExportDialog`, `FineTuneDialog`, `RevisionDialog`, `NewBoardDialog`, `BoardExportDialog`, `AddComponentDialog`, `StickyNetDialog`, `ResizeBoardDialog`) are rendered **inside `ImGui::BeginMainMenuBar()`** in `BoardViewUpdate.cpp` so `ImGui::OpenPopup(...)` and `BeginPopupModal(...)` share the same ImGui ID stack.
- `BoardView::ContextMenu()` (`BoardViewContextMenu.cpp`) is a single modal (`###board_context`) dispatching to entity-specific renderers: `BoardViewQuickEdit.cpp`, `BoardViewContextMenuComponent.cpp`, `BoardViewContextMenuComponentActions.cpp`, `BoardViewContextMenuNet.cpp`, `BoardViewContextMenuPin.cpp`, `BoardViewContextMenuAnnotation.cpp`.

### Input Dispatch & Interactive Modes (`BoardViewUpdate.cpp`, `BoardViewInput.cpp`)
- Surface input priority chain:
  1. `HandleReferenceShapeInput()`
  2. `HandleDaughterboardOutlineInput()` (when `m_drawingDaughterboardOutline || m_transformingDaughterboardOutline`)
  3. `PackageResizeHandles::HandleInput(*this)` (8-handle drag resize on single selected component)
  4. `BoardView::HandleInput()` (handles `HandleComponentPlacementInput()`, component move/snap, pad move, sticky modes, annotation drag, canvas pan/zoom/select, right-click context menu).
- **`m_dragging_token` states**: `-1` = 2-finger gesture inhibit (`main_opengl.cpp`), `0` = idle, `1` = canvas pan, `2` = info-pane splitter resize, `3` = component/gizmo drag, `4` = annotation label drag, `5` = sticky box-select drag.
- **Exclusive modes**: Checked by `HasActiveBoardMode()` (`IsPlacingComponent`, `IsPlacingReferenceShape`, `m_componentMoveActive`, `m_padMoveActive`, `m_drawingDaughterboardOutline`, `m_transformingDaughterboardOutline`). Sticky click/box modes (`m_stickyTypeIdx`, `m_stickyAlignPins`, `m_stickyDeletePin`, `m_stickyQuickResolve`, `m_stickySetNet`) are cleared by `ClearStickyModes()` or Escape.

---

## 5. Undo / Redo Mechanism (`BoardView.h`, `BoardViewEdits.cpp`)

- Closure-based command stack: `struct UndoAction { std::string label; std::function<bool()> undo; std::function<bool()> redo; };` stored in `m_undoStack` / `m_redoStack` (`std::deque<UndoAction>`, capped at `kUndoStackCap = 100`).
- **Preferred entry point**: `PushCheckedUndo(label, undo, redo)` (returns `bool` so SQLite write failures surface in `m_undoRedoError` and push the failed action back onto its originating stack for retry). `PushUndo` wraps void lambdas.
- **Re-entrancy guard**: `m_undoRedoInProgress = true` during `Undo()`/`Redo()` prevents replayed `Do*` helpers from pushing nested entries.
- **Side effects on push/undo/redo**: `PushCheckedUndo` clears `m_redoStack` and increments `m_searchDetailsVersion`. `Undo()`/`Redo()` set `m_sizeBucketsDirty = true`, `++m_searchDetailsVersion`, `m_needsRedraw = true`, and show a 4s status banner (`m_undoRedoStatus`).
- **Session reset**: `ResetBoardSessionState()` clears both stacks plus `m_absorbedComponents` / `m_mergedPinSnapshots` (retained to support unmerging).

---

## 6. Critical Invariants & Non-Obvious Conventions

1. **Include `platform.h` first** in `.cpp` files that use OS/filesystem/Windows shims (`<windows.h>` macros & Vista defines).
2. **Stable persistence keys — never key by display alias**:
   - Component: `Component::original_name`
   - Net: `Net::original_name` (merged nets also track `merged_original_names`)
   - Pin: `owner + ":" + pin.original_number`, where `owner` is `pin.original_component_name.empty() ? comp.original_name : pin.original_component_name` (see `BoardView::PadIdentityFor`). Preserves pin identity across component merges and test-pad splits.
3. **`Pin::diameter` is actually a radius (in mils)**: Rendered, hit-tested, resized, and converted in `FineTune` as a radius, despite the field name.
4. **Units**: Internal board coordinates are **mils** (`1 mil = 0.0254 mm`, `LengthInputs::MmPerMil`). All user-facing length inputs and displays must be in **mm** (`LengthInputs::InputMm` / `DragMm`).
5. **`EComponentType` enum values are persisted in SQLite** (`component_types`, `bom_parts`). Append new types only before `kComponentTypeCount`; never reorder existing enumerators.
6. **Net power/ground classification**: Call `ClassifyNetPowerGround(*net)` whenever a net's display `name` changes (parse, rename, on-the-fly creation, undo/redo).
7. **Cache invalidation flags**:
   - Canvas geometry/colors/labels changed -> `m_needsRedraw = true`
   - Component list/types/names/visibility changed -> `RefreshComponentSearch()` (or `++m_partListVersion`, `m_sizeBucketsDirty = true`)
   - Net list/names/merges changed -> `RefreshNetSearch()` (`++m_netListVersion`, `searcher.setNets`, `scnets.setDictionary`)
   - Component details/values changed -> `++m_searchDetailsVersion` (and `BoardState::measurementVersion` incremented on measurement writes)
8. **Transform pivot & pin ownership**: `MoveComponentBy` / `OrientComponent` take `includePins`. Pass `false` when pins are stored at absolute positions (`userComponentPins` / Fine-Tune overrides) so saved offsets do not double-shift pins.
9. **Screen-to-board rotation sign**: Use `BoardView::ScreenClockwiseToBoardAngle(deg)` because board space is Y-up and X-mirrored on `m_current_side == kBoardSideBottom`.
10. **JSON exports**: Full board export (`BoardView::WriteBoardJSON`) is `schema_version: 2`; subgraph export (`BoardView::BuildSubgraphJSON`) is `openboardview_subgraph` `schema_version: 1` (`geometry_units: "mil"`).

---

## 7. Build & Test Architecture

- **Top-level CMake** (`CMakeLists.txt`, `src/CMakeLists.txt`, `src/openboardview/CMakeLists.txt`):
  - C++17 (`CMAKE_CXX_STANDARD 17`), `-Wall -Wextra -Werror=format-security` (non-MSVC).
  - Option `OBV_BUILD_TESTS` (default `ON`), `OBV_USE_MOLD` (default `OFF`, enabled by `build.sh` fast path), `ENABLE_GL1` / `ENABLE_GL3` (`ON`), `ENABLE_GLES2` (`OFF`).
  - `src/CMakeLists.txt` resolves `utf8`, `zlib`, `SQLite3`, `glad`, `SDL2`, `imgui` (patches `imgui_impl_opengl2.cpp` into build dir to avoid dirtying `src/imgui`), `std::filesystem`/`ghc::filesystem`, `stb`, `mpc`.
- **Build-time codegen & bundling** (`src/openboardview/CMakeLists.txt`):
  - `utilities/generate_grammar_header.py` generates `build-generated/GenCADFileGrammar.h` from `FileFormats/GenCADFileBnf.h`.
  - `utilities/kicad_export.py` is copied into the build dir and installed into `bin/` alongside `openboardview`.
- **Targets**:
  - `openboardview`: full SDL2/OpenGL/ImGui executable (all `SOURCES` in `src/openboardview/CMakeLists.txt`).
  - `obv_tests`: headless unit test binary (`tests/obv_tests.cpp` + 15 non-UI `.cpp` units; 19 `Test*` suites covering persistence, classification, footprints/FBGA, net colors, board resize, snapping, FineTune, duplicate nets, math regressions).
- **Build directories**: `./build.sh` uses `build-fast/` (Ninja + ccache + mold on Linux) or `build-fast-debug/` (`--debug`), installing into `./bin/openboardview`. For fast iteration, build targets directly with `cmake --build build-fast --target obv_tests` or `--target openboardview`.

---

## 8. Subsystem File & Symbol Index

All paths under `src/openboardview/` unless prefixed.

| Subsystem | Files | Primary Symbols |
| --- | --- | --- |
| Entry & platform | `main_opengl.cpp`, `platform.h`, `filesystem_impl.h`, `unix.cpp`, `win32.cpp`, `osx.mm`, `utils.*` | `main`, `parse_parameters`, `show_file_picker`, `get_user_dir`, `file_as_buffer` |
| Renderers | `Renderers/Renderers.*`, `Renderers/ImGuiRendererSDL.*`, `ImGuiRendererSDLGL1.*`, `ImGuiRendererSDLGL3.*` | `Renderers::initBestRenderer`, `ImGuiRendererSDL` |
| Format parsers & crypto | `FileFormats/BRDFileBase.*`, `FileFormats/*File.*`, `FileFormats/GenCADFileBnf.h`, `Crypto/des.c` | `BRDFileBase`, `BRDPart`, `BRDPin`, `BRDNail`, `BRDBoard` |
| Core board model | `Board.*`, `BRDBoard.*`, `ComponentTypes.*`, `vectorhulls.*`, `LengthInputs.h` | `Board`, `Component`, `Pin`, `Net`, `ClassifyNetPowerGround`, `ClassifyByRefdes`, `VHConvexHull`, `VHMBBCalculate` |
| Pure domain helpers | `ComponentFootprint.*`, `ComponentSnap.*`, `DuplicateNet.*`, `FineTune.*`, `NetColor.*`, `TransistorClassifier.*` | `AddComponent::BuildComponentFootprint`, `ComponentSnap::SolveBodySnaps`, `ClassifyDuplicateNet`, `FineTune::*`, `GenerateNetColorGradient`, `transistor::Classify` |
| Persistence | `BoardState.h`, `BoardState.cpp`, `BoardStateSchema.cpp`, `BoardStateBOM.cpp`, `BoardStateUserGeometry.cpp`, `BoardStateSQLite.h`, `annotations.*` | `BoardState`, `BoardStateSQLite`, `Annotations` |
| Core `BoardView` loop & canvas | `BoardView.h`, `BoardView.cpp`, `BoardViewUpdate.cpp`, `BoardViewRendering.cpp`, `BoardViewInput.cpp`, `BoardViewNavigation.cpp`, `BoardViewFile.cpp`, `BoardViewBoard.cpp`, `BoardViewConfig.cpp` | `BoardView::Update`, `DrawBoard`, `HandleInput`, `LoadFile`, `InitializeBoardView`, `DoResizeBoard`, `ConfigParse` |
| Mutations & editing | `BoardViewEdits.cpp`, `BoardViewQuickEdit.cpp`, `BoardViewAddComponent.cpp`, `BoardViewPinAlignment.cpp`, `BoardViewFineTune.cpp`, `BoardViewComponentRepair.cpp`, `BoardViewNetColors.cpp`, `BoardViewDaughterboards.cpp`, `BoardViewReferenceShapes.cpp` | `ApplyRenames`, `PushCheckedUndo`, `Undo`, `Redo`, `ResizeComponentTo`, `AlignComponentPins`, `FineTuneDialog`, `NetColorDialog` |
| Context menus & dialogs | `BoardViewContextMenu.cpp`, `BoardViewContextMenu{Annotation,Component,ComponentActions,Net,Pin,Transform}.cpp`, `BoardViewDialogs.cpp` | `OpenBoardContextMenu`, `ContextMenu`, `RenameDialog`, `VoltageDialog`, `DuplicatePinsDialog`, `RevisionDialog` |
| Sidebars, BOM & search | `BoardViewOverlay.cpp`, `BoardViewInfoPane.cpp`, `BoardViewBOM.cpp`, `BoardViewSearch.cpp`, `PartList.*`, `NetList.*`, `Searcher.*`, `SpellCorrector.*` | `RenderOverlay`, `ShowSidebar`, `ShowInfoPane`, `ShowBOMPane`, `PartList`, `NetList`, `Searcher` |
| Exports & external tools | `BoardViewExport.cpp`, `BoardViewKiCad.cpp`, `KiCadSymbol.h`, `utilities/kicad_export.py`, `PDFBridge/*` | `WriteBoardJSON`, `BuildSubgraphJSON`, `ShowKiCadExportControl`, `KiCadSymbol`, `PDFBridge` |
| GUI prefs & keyboard | `GUI/{Config,ColorScheme,DPI,Fonts,Image,BackgroundImage,widgets}.*`, `GUI/Preferences/*`, `GUI/Help/*`, `UI/Keyboard/*`, `confparse.*`, `history.*` | `Config`, `ColorScheme`, `KeyBindings`, `Preferences::*`, `Confparse`, `FHistory` |
| Tests | `tests/obv_tests.cpp` | `Test*` (19 headless test functions) |
