# OpenBoardView Task Map

Direct routing from common development tasks to the exact files, classes, functions, and cross-cutting synchronization points to inspect first.

All paths are relative to `src/openboardview/` unless prefixed otherwise. For exact line numbers of any symbol, run `python3 utilities/repo_index.py symbol <Name>`.

---

## 1. Task-to-Code Routing

### Persistence & Data Model

| Task | Inspect First | Key Symbols | Sync / Follow-up Required |
| --- | --- | --- | --- |
| Add/modify a persisted per-board field or table | `BoardState.h`, `BoardStateSchema.cpp`, `BoardState.cpp` (or `BoardStateUserGeometry.cpp` / `BoardStateBOM.cpp`) | `kCurrentSchemaVersion`, `BoardState::Init`, `Load`, `ClearLoadedState`, `PurgeComponentMetadata` | Bump `kCurrentSchemaVersion`; add idempotent migration in `Init()`; handle `readOnly` compatibility; clear in `ClearLoadedState()`; hydrate in `BoardView::ApplyRenames()` (`BoardViewEdits.cpp`); add persistence test in `tests/obv_tests.cpp`. |
| Add a new `EComponentType` | `ComponentTypes.h`, `ComponentTypes.cpp` | `EComponentType`, `kComponentTypeTable`, `ClassifyByRefdes`, `SupportsComponentValue` / `IsDiodeType` / `IsInductorType` / `IsFilterType` | **Append only** before `kComponentTypeCount` (enum ints are stored in SQLite). Update rendering/icon/color switches in `BoardViewRendering.cpp`, quick-edit UI in `BoardViewQuickEdit.cpp` / `BoardViewContextMenuComponent.cpp`, and `TestClassification()` in `tests/obv_tests.cpp`. |
| Modify board revisions, visibility, or DNP/bypassed states | `BoardState.cpp`, `BoardViewEdits.cpp`, `BoardViewDialogs.cpp` | `BoardState::SetActiveRevision`, `SetComponentHidden`, `GetComponentState`, `BoardView::SetActiveBoardRevision`, `ChangeComponentVisibility`, `ChangeComponentState`, `RevisionDialog` | Check `BoardElementIsVisible()` (`BoardViewRendering.cpp`), `RefreshRevisionPinNets()`, `PartList` revision cache (`PartList.cpp`), `BoardViewExport.cpp`, and `BoardView::ClearAddComponentRevision()`. |
| Modify BOM templates / part metadata | `BoardStateBOM.cpp`, `BoardViewBOM.cpp`, `BoardViewInfoPane.cpp` | `BoardState::SaveBOMPart`, `SetPartMetadata`, `GetPartMetadata`, `BoardView::ShowBOMPane`, `ApplyBOMPart` | `SetPartMetadata` must savepoint + rollback in-memory caches on SQLite error; bump `measurementVersion` when value changes. |
| Modify annotations | `annotations.h`, `annotations.cpp`, `BoardViewContextMenuAnnotation.cpp`, `BoardViewRendering.cpp` | `Annotations::Add/Update/Remove/UpdatePosition`, `DrawAnnotations`, `AnnotationIsHovered`, `RenderAnnotationContextMenu` | `Annotations` uses `BoardState`'s SQLite handle (`EnsureDatabase(true)` on add; check `IsReadOnly()` on updates). Drag state uses `m_dragging_token == 4` in `BoardViewInput.cpp`. |

### PCB Formats & Board Loading

| Task | Inspect First | Key Symbols | Sync / Follow-up Required |
| --- | --- | --- | --- |
| Fix or add a PCB file format parser | `FileFormats/BRDFileBase.*`, `FileFormats/*File.*`, `BRDBoard.cpp`, `BoardViewFile.cpp` | `BRDFileBase`, `verifyFormat`, `BRDBoard::BRDBoard`, `BoardView::LoadFile` | Register new `.cpp` in `src/openboardview/CMakeLists.txt` (`SOURCES`); ensure `part` indices are 1-based and valid (`LoadFile` rejects `part == 0 \|\| part > parts.size()`). Encrypted formats dispatch by extension in `LoadFile` using keys in `GUI/Config.*`. |
| Edit GenCAD BNF grammar | `FileFormats/GenCADFileBnf.h`, `FileFormats/GenCADFile.cpp`, `utilities/generate_grammar_header.py` | `GenCADFile::parse` | Build auto-regenerates `build-generated/GenCADFileGrammar.h`. |
| Modify board load/create or outline resize | `BoardViewFile.cpp`, `BoardViewBoard.cpp`, `BoardStateUserGeometry.cpp` | `BoardView::LoadFile`, `CreateBoard`, `ResetBoardSessionState`, `CaptureOriginalBoardOutline`, `ApplyBoardOutlineBounds`, `DoResizeBoard` | Reset any new per-board UI state in `ResetBoardSessionState()`. Test bounds math in `TestBoardOutlineResize()` (`tests/obv_tests.cpp`). |

### Editing Workflows, Geometry & Undo/Redo

| Task | Inspect First | Key Symbols | Sync / Follow-up Required |
| --- | --- | --- | --- |
| Add/fix an undoable board mutation | `BoardViewEdits.cpp`, owning `BoardView*.cpp` | `PushCheckedUndo`, `Undo`, `Redo`, `Do*` helpers | Persist via `BoardState` first; capture original keys (not aliases); return `false` on DB failure so `PushCheckedUndo` preserves retryability; set `m_needsRedraw = true` and invalidate list/search/bucket versions as needed. |
| Modify component move, rotate, flip, resize, or snapping | `BoardViewInput.cpp`, `BoardViewEdits.cpp`, `BoardViewContextMenuTransform.cpp`, `ComponentSnap.*`, `BoardViewUpdate.cpp` | `DragComponentBy`, `CommitComponentMove`, `MoveComponentBy`, `OrientComponent`, `ResizeComponentTo`, `DoResizeComponents`, `ComponentSnap::SolveBodySnaps`, `PackageResizeHandles` | Check `includePins` semantics for user/Fine-Tune components; update `m_sizeBucketsDirty = true`; keep mm inputs via `LengthInputs.h`; verify `ScreenClockwiseToBoardAngle` on bottom side; run `TestComponentSnapping()`. |
| Modify component/pin alignment, connector renumbering, or repair | `BoardViewPinAlignment.cpp`, `BoardViewComponentRepair.cpp`, `BoardViewRendering.cpp` | `AlignComponentPins`, `RestoreAlignedPins`, `RenumberConnector`, `PrepareComponentGeometry`, `RebuildComponentOutline`, `ComponentRepairDialog` | Note lazy application in `PrepareComponentGeometry()`; SQLite trigger `manual_pad_position` clears `aligned_pin_edges` when manual `user_component_pins` are inserted. |
| Modify Add Component / QFN / FBGA presets & placement | `ComponentFootprint.*`, `BoardViewAddComponent.cpp`, `BoardStateUserGeometry.cpp` | `AddComponent::BuildComponentFootprint`, `PackagePresets`, `FbgaPresets`, `BoardView::AddComponentDialog`, `PlaceComponent` | Keep pure footprint math in `ComponentFootprint.cpp` (headless-tested by `TestAddComponentFootprints` & `TestFbgaFootprints`); expose lengths in mm. |
| Modify Fine-Tune pin/BGA editor | `FineTune.*`, `BoardViewFineTune.cpp`, `BoardStateUserGeometry.cpp` | `FineTune::ViewTransform`, `SolveDragSnap`, `AlignPins`, `RespacePins`, `ExtendBgaGrid`, `ApplyJedecPreset`, `BoardView::FineTuneDialog` | Keep pure geometry/JEDEC logic in `FineTune.cpp` (tested by `TestFineTune*`); remember `Pin::diameter` is a radius in mils. |
| Modify component duplication & smart net mapping | `DuplicateNet.*`, `BoardViewDialogs.cpp` | `ClassifyDuplicateNet`, `TransformDuplicateNetName`, `DuplicateComponentWithOptions`, `DuplicatePinsDialog` | Update `TestDuplicateNetClassification()` for classification rule changes. |
| Modify net renaming, merging, voltages, or custom colors | `BoardViewEdits.cpp`, `BoardViewNetColors.cpp`, `NetColor.*`, `BoardViewDialogs.cpp`, `BoardViewContextMenuNet.cpp` | `RenameNetWithUndo`, `VoltageDialog`, `SetNetColorWithUndo`, `NetColorDialog`, `GenerateNetColorGradient` | Always call `ClassifyNetPowerGround(*net)` and `RefreshNetSearch()` on net name/merge changes; test gradients in `TestNetColorsAndGradients()`. |
| Modify pad connections / quick resolve / pin net assignment | `BoardViewEdits.cpp`, `BoardViewContextMenuPin.cpp`, `BoardViewRendering.cpp` | `PadIdentityFor`, `ChangePadConnection`, `ResolvePadConnection`, `DoSetPinNet`, `DrawPadConnections` | Preserve `original_component_name` in pad identity; update `pinNets` / `revisionPinNets` and `m_needsRedraw = true`. |
| Modify daughterboard outlines or reference shapes | `BoardViewDaughterboards.cpp`, `BoardViewReferenceShapes.cpp`, `BoardStateUserGeometry.cpp` | `HandleDaughterboardOutlineInput`, `DrawDaughterboardOutlines`, `HandleReferenceShapeInput`, `DrawReferenceShapes` | Both are checked in `HasActiveBoardMode()`, `ResetBoardSessionState()`, and `BoardViewUpdate.cpp`'s surface input/draw order. |

### UI, Rendering, Navigation & Sidebars

| Task | Inspect First | Key Symbols | Sync / Follow-up Required |
| --- | --- | --- | --- |
| Modify canvas rendering, colors, tooltips, or hit-testing | `BoardViewRendering.cpp`, `GUI/ColorScheme.*`, `BoardViewInput.cpp` | `DrawBoard`, `DrawParts`, `DrawPins`, `DrawNetWeb`, `DrawOutline`, `DrawPartTooltips`, `CoordToScreen`, `ScreenToCoord`, `FindPinAt` | Static layers use `m_cachedDrawList` channels (`kChannelFill..kChannelAnnotations`); dynamic layers draw onto window draw list after `AppendBoardGeometry()`. Respect `BoardElementIsVisible()`. |
| Add a new modal dialog or context menu section | `BoardViewUpdate.cpp`, `BoardViewContextMenu*.cpp`, `BoardViewDialogs.cpp`, `BoardViewFile.cpp` | `BoardView::Update`, `BoardView::ContextMenu`, `ResetBoardSessionState` | Invoke modal draw call inside `BeginMainMenuBar()` (matching `ImGui::OpenPopup` ID stack); reset dialog state in `ResetBoardSessionState()`; support `keybindings.isPressed("CloseDialog")`. |
| Add a new canvas interactive or sticky mode | `BoardView.h`, `BoardViewStickyTypes.h`, `BoardViewInput.cpp`, `BoardViewUpdate.cpp`, `BoardViewFile.cpp` | `HasActiveBoardMode`, `ClearStickyModes`, `HandleInput`, `m_dragging_token` | Guard conflicting tools (`PackageResizeHandles`, `DaughterboardOutlineMenu`, `AddComponent`); clear mode in `ResetBoardSessionState()` and on Escape. |
| Modify sidebars, info pane, or search | `BoardViewOverlay.cpp`, `BoardViewInfoPane.cpp`, `BoardViewSearch.cpp`, `PartList.*`, `NetList.*`, `Searcher.*`, `SpellCorrector.*` | `ShowSidebar`, `ShowInfoPane`, `PartList::Draw`, `NetList::Draw`, `Searcher`, `UpdateSearchPreview` | Keep `PartList`/`NetList` callback-driven; bump `m_partListVersion`, `m_netListVersion`, `m_searchDetailsVersion`, or `m_sizeBucketsDirty` when underlying data changes. |
| Add a keybinding or preference | `UI/Keyboard/KeyBindings.*`, `GUI/Config.*`, `GUI/Preferences/*`, `BoardViewConfig.cpp` | `KeyBindings::descriptions`, `KeyBindings::isPressed`, `Config::readFromConfig`/`writeToConfig`, `BoardView::ConfigParse` | Keep `KeyBindings::descriptions` array size in `KeyBindings.h` in sync with `KeyBindings.cpp`. |

### Exports, External Tools & Build

| Task | Inspect First | Key Symbols | Sync / Follow-up Required |
| --- | --- | --- | --- |
| Modify board or subgraph JSON export | `BoardViewExport.cpp` | `WriteBoardJSON`, `BuildSubgraphJSON`, `SaveBoardJSON`, `BoardExportDialog` | Document schema changes in `README.md` if user-facing; preserve original vs current keys. |
| Modify KiCad IC export | `BoardViewKiCad.cpp`, `BoardViewExport.cpp` (`KiCadSymbol::Write`), `KiCadSymbol.h`, `utilities/kicad_export.py` | `ShowKiCadExportControl`, `KiCadExportDialog`, `KiCadSymbol` | `utilities/kicad_export.py` is installed beside the binary by `src/openboardview/CMakeLists.txt`. |
| Modify PDF schematic integration | `PDFBridge/*`, `BoardViewNavigation.cpp` (`HandlePDFBridgeSelection`), `BoardViewFile.cpp`, `BoardViewInfoPane.cpp` | `PDFBridge`, `PDFBridgeEvince`, `PDFBridgeSumatra`, `PDFFile` | Guard platform differences (`ENABLE_PDFBRIDGE_EVINCE` on Linux, `_WIN32` Sumatra). |
| Add a new `.cpp` source file or headless test | `src/openboardview/CMakeLists.txt`, `tests/obv_tests.cpp` | `SOURCES`, `obv_tests` target | Register in `SOURCES`; also add to `obv_tests` if exercised headlessly (must not pull in `BoardView` or link `imgui`). |

---

## 2. Cross-Cutting Synchronization Checklists

### Adding a New Persisted Component/Pin Attribute
1. `BoardState.h`: add in-memory field/accessor/setter.
2. `BoardStateSchema.cpp`: bump `kCurrentSchemaVersion`, add `CREATE TABLE`/`EnsureColumn` migration in `Init()`, load in `Load()`, clear in `ClearLoadedState()`.
3. `BoardState.cpp` / `BoardStateUserGeometry.cpp` / `BoardStateBOM.cpp`: implement write using `EnsureDatabase(true)` + `BoardStateSQLite` helpers; purge in `PurgeComponentMetadata()` if component-scoped.
4. `BoardViewEdits.cpp`: apply during `ApplyRenames()` (if mirrored onto runtime `Component`/`Pin`/`Net`).
5. UI & Undo: wrap edits with `PushCheckedUndo`, set `m_needsRedraw = true`, bump relevant version counters.
6. `BoardViewExport.cpp`: include in JSON export if circuit-relevant.
7. `tests/obv_tests.cpp`: add round-trip SQLite persistence check.

### Adding a New Interactive Canvas Tool / Mode
1. `BoardView.h`: declare mode state (prefer pimpl `std::shared_ptr<*State>` for non-trivial UI state).
2. `BoardViewInput.cpp`: include in `HasActiveBoardMode()` (or `ClearStickyModes()` if sticky) and Escape handling.
3. `BoardViewFile.cpp`: clean up in `ResetBoardSessionState()`.
4. `BoardViewUpdate.cpp`: place input handler in `"surface"` priority chain, draw preview after `DrawBoard()`, render floating controls if needed, and ensure `PackageResizeHandles::HandleInput` yields while active.
5. `BoardViewRendering.cpp`: set `m_needsRedraw = true` only when static board geometry changes; draw ephemeral previews directly on the window draw list.
