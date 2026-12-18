# OpenBoardView (personal fork)

## Project

This is a personal fork of [OpenBoardView](https://github.com/OpenBoardView/OpenBoardView), a C++17/SDL2/ImGui board-viewer for PCB files. The checkout is currently based on upstream tag `9.95.2` (`build/9.95.2`). Upstream format readers live in `src/openboardview/FileFormats/`; the application UI and board model are under `src/openboardview/`.

## Local changes and working tree

The working tree commonly contains substantial in-progress personal changes. Before editing, inspect `git status` and the relevant diff. Preserve unrelated modifications and untracked files; do not reset, checkout, clean, or otherwise overwrite them. The local feature set extends the upstream viewer with persistent board editing/state, undo/redo, component classification, measurement and voltage metadata, user-added components/BGAs, and pin editing. The former serial multimeter integration and its hardware-backed diode walk and transistor-classifier UI have been removed.

The `src/{filesystem,glad,imgui,mpc,stb,utf8,zlib}` directories are submodules. `src/imgui` is locally modified in this checkout; treat it as user work.

## Architecture and important files

- `src/openboardview/Board.h`, `Board.cpp`, `BRDBoard.cpp`: board entities, parsed board construction, component and net classification. `original_name` / `original_number` are stable identities used by persistent overrides; keep them intact when changing display names or pin numbers.
- `BoardView.h/.cpp`: main application interaction and UI. This file is large; search for the dialog or action method before making changes. Persistent edits should use its existing `Do*` mutation/undo patterns where appropriate.
- `BoardState.h/.cpp`: SQLite-backed per-board user state (renames, measurements, type overrides, voltage, pin/component edits, view/selection, and user-created geometry). Schema changes need to account for existing databases and migration behavior.
- `ComponentTypes.h/.cpp`: shared component type enum and refdes-prefix classification.
- `TransistorClassifier.h/.cpp`: UI-independent logic for interpreting six ordered diode-mode readings; currently retained as a standalone helper, with its former hardware-backed UI removed.
- `NetList.cpp`, `PartList.cpp`, `annotations.cpp`, `GUI/`: supporting panes, annotations, preferences, and display code.
- `src/openboardview/CMakeLists.txt`: application source list; add new `.cpp` files here.

## Build and validation

The documented developer build is `./build.sh` from the repository root. It configures `build-fast/` on Linux (when Ninja, ccache, and mold are available) or `release_build/`, builds, and installs into this checkout (`bin/` and related packaging paths). `./build.sh --debug` uses `build-fast-debug/` or `debug_build/`; `--recompile` deletes the selected build directory first, so avoid it unless a clean rebuild is needed. CMake requires SDL2 and platform dependencies; see `README.md` for OS-specific packages. Headless unit tests live in `tests/obv_tests.cpp` and can be built and run via `cmake --build build-fast --target obv_tests && ctest --test-dir build-fast --output-on-failure`.

## Conventions and product preferences

- Keep compatibility with the project’s C++17 setting and existing CMake configuration.
- Preserve the project's existing formatting in touched files (mostly tabs in C++).
- Keep persistent keys based on original board-file identifiers, not user-facing aliases.
- Important actions should remain discoverable through clickable UI controls as well as keyboard shortcuts where practical. The user has a physical keyboard, so shortcuts are fine; this is a preference rather than a hard constraint.
- Consult `README.md` for upstream build and usage details. `CLAUDE.md` contains a small user preference note; this file is the Codex/project guidance.

- Always expose physical dimensions in millimeters (mm) in user-facing inputs and displays. Internal board coordinates may remain in mils.
