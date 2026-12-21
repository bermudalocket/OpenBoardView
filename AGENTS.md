# OpenBoardView (personal fork)

## Project

Personal fork of [OpenBoardView](https://github.com/OpenBoardView/OpenBoardView) (based on upstream `9.95.2`), a C++17 / SDL2 / Dear ImGui / SQLite3 PCB board-viewer extended with persistent board editing/state, undo/redo, revisions, BOM metadata, component classification, user-added components/BGAs, fine-tune pad editing, net coloring, and JSON/KiCad export. The former serial multimeter integration and its hardware-backed UI have been removed.

- Application code & CMake targets: `src/openboardview/`
- Headless unit tests: `tests/obv_tests.cpp`
- Helper & index scripts: `utilities/`
- Vendored/submodule dependencies: `src/{filesystem,glad,imgui,mpc,sqlite3,stb,utf8,zlib}`

## Local changes and working tree

The working tree commonly contains substantial in-progress personal changes. Before editing, inspect `git status -s` and the relevant diff. Preserve unrelated modifications and untracked files; do not reset, checkout, clean, or overwrite them. Treat any local changes inside `src/` submodules (e.g. `src/imgui`) as user work.

## Repository navigation & agentic efficiency

Follow these rules to minimize redundant discovery, tool output, and build overhead:

1. **Consult docs first**: Read `TASK_MAP.md` to route your task to owning files/symbols, and `ARCHITECTURE.md` for subsystem boundaries, ownership, lifecycle, SQLite schema, rendering, and invariants before running broad searches.
2. **Use the deterministic repo index**: Prefer `python3 utilities/repo_index.py` for cheap structural lookups (auto-refreshes `.obv_index/index.json` when source files change):
   - `python3 utilities/repo_index.py tu [filter]` — list `BoardView*`/`BoardState*` translation units and methods
   - `python3 utilities/repo_index.py symbol <pattern> [--kind ...] [--limit N]` — exact `file:line` for types/methods/functions
   - `python3 utilities/repo_index.py schema [filter]` — SQLite `user_version` and table columns
   - `python3 utilities/repo_index.py includes <file>` — local `#include`s and reverse dependents (rebuild impact)
   - `python3 utilities/repo_index.py tests [filter]` — headless test functions in `tests/obv_tests.cpp`
   - `python3 utilities/repo_index.py targets` — CMake target sources and unregistered TU check
3. **Prefer targeted searches and selective reads**: Use `rg` (never `grep` or `git grep`); `.rgignore` excludes vendored `src/*` submodules by default (pass `--no-ignore` or an explicit path if you actually need to inspect a submodule). Read only the relevant line range of large files (`BoardViewRendering.cpp`, `BoardViewEdits.cpp`, `BoardViewFineTune.cpp`, `tests/obv_tests.cpp`).
4. **Avoid rediscovering documented architecture**: `BoardView` (31 `BoardView*.cpp` TUs) and `BoardState` (4 `BoardState*.cpp` TUs) are split by feature—use `TASK_MAP.md` or `repo_index.py` instead of scanning all files.
5. **Filter verbose tool output at the source**: Scope `rg` to target files/dirs, use `-l` / `-c` / `--max-count` or pipe through `head`, and keep `git diff` scoped to touched files.
6. **Use incremental builds and targeted tests during development**:
   - Headless tests (fast): `cmake --build build-fast --target obv_tests && ctest --test-dir build-fast --output-on-failure` (or run targeted suites directly: `./build-fast/src/openboardview/obv_tests <substring...>` / `--list`)
   - App binary (incremental, skips reinstall/configure): `cmake --build build-fast --target openboardview`
   - Full configure + install into `./bin/openboardview`: `./build.sh` (uses `build-fast/` with Ninja + ccache + mold on Linux; `--debug` uses `build-fast-debug/`). Avoid `--recompile` unless a clean rebuild is required.
   - `CMakeLists.txt` enables `CMAKE_EXPORT_COMPILE_COMMANDS=ON`; run `python3 utilities/repo_index.py refresh` to link `compile_commands.json` at the repo root for `clangd` or other clang tools.
7. **Keep docs accurate, but verify in source**: Treat `ARCHITECTURE.md`, `TASK_MAP.md`, and `.obv_index/index.json` as navigation aids, never as substitutes for reading the actual code before editing. When a change alters subsystem boundaries, SQLite schema, invariants, or task routing, update `ARCHITECTURE.md` / `TASK_MAP.md` and run `python3 utilities/repo_index.py refresh`.

## Conventions and product preferences

- Maintain C++17 compatibility and existing CMake configuration; register new `.cpp` files in `src/openboardview/CMakeLists.txt` (`SOURCES`, and `obv_tests` if headless-testable).
- Preserve existing formatting in touched files (mostly tabs in C++). Keep `#include "platform.h"` first where required.
- Key persistent state by stable board-file identifiers (`original_name`, `original_number`, `original_component_name`), never display aliases.
- Append new `EComponentType` values only before `kComponentTypeCount` (integer values are persisted in SQLite).
- Always expose physical dimensions in **millimeters (mm)** in user-facing inputs and displays (`LengthInputs.h`); internal board coordinates remain in **mils** (`1 mil = 0.0254 mm`).
- Keep important actions discoverable through clickable UI controls alongside keyboard shortcuts where practical.
- Consult `README.md` for upstream build/usage details and JSON/KiCad export user docs.
