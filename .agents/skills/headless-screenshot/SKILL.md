---
name: headless-screenshot
description: >-
  Captures headless PNG screenshots of OpenBoardView views, popovers, and dialogs
  using an offscreen SDL2/OpenGL FBO harness linked against existing build
  objects. Use when asked to take a screenshot of OpenBoardView UI, inspect
  visual layout or theme changes without launching a visible window, or generate
  images for docs and bug reports.
---

# Headless Screenshot Capture

Captures offscreen PNG screenshots of OpenBoardView without opening a visible window or modifying repository source files.

## Prerequisites

- A compiled `openboardview` target in an existing build directory (auto-detected in order: `build`, `build-fast`, `release_build`, `debug_build`).
- Python 3.
- Image conversion tool for PPM → PNG:
  - macOS: built-in `sips`
  - Linux: Pillow (`PIL`), ImageMagick (`magick` / `convert`), or `ffmpeg`
- On headless Linux without a display server, prefix the command with `xvfb-run -a`.

## Usage

Run [capture.py](./scripts/capture.py) from the repository root:

```sh
# Dark-theme Quick Edit popover on R101 pin 1 (tall viewport so all sections fit)
python3 .agents/skills/headless-screenshot/scripts/capture.py \
  --scene quick-edit \
  --theme dark \
  --refdes R101 \
  --height 1120 \
  --out /tmp/quick_edit_dark.png

# Default board view + docked sidebar + info pane
python3 .agents/skills/headless-screenshot/scripts/capture.py \
  --scene board \
  --theme dark \
  --out /tmp/board_dark.png

# Component-only Quick Edit on a transistor using a custom board file
python3 .agents/skills/headless-screenshot/scripts/capture.py \
  --scene quick-edit-component \
  --refdes Q101 \
  --board path/to/board.brd \
  --out /tmp/quick_edit_q101.png
```

### Options

| Flag | Default | Description |
| --- | --- | --- |
| `--out` | *(required)* | Output PNG path |
| `--scene` | `board` | `board`, `quick-edit` (component + pin + net), or `quick-edit-component` |
| `--refdes` | `R101` | Target component reference designator for `quick-edit*` scenes |
| `--theme` | `dark` | `dark` or `light` (applied in-memory via a temporary config; never touches your user `obv.conf`) |
| `--width` | `1280` | Framebuffer width in pixels (1:1 non-HiDPI) |
| `--height` | `960` | Framebuffer height in pixels |
| `--frames` | `6` | Warm-up ImGui frames before reading back the framebuffer |
| `--board` | [demo_board.brd](./resources/demo_board.brd) | Path to any supported board file |
| `--config` | *(none)* | Optional `obv.conf` file loaded before applying `--theme` |
| `--build-dir` | *(auto)* | Explicit CMake build directory containing compiled `openboardview` objects |
| `--rebuild` | `false` | Force recompilation and relinking of the cached harness binary |

The compiled harness binary and intermediate PPM are cached under `<build-dir>/headless_capture/` (gitignored) so the repository stays clean.

## Verification

1. Confirm `capture.py` exits with code `0` and prints the saved PNG path.
2. Open the generated PNG with `read_file` to visually verify layout, theme contrast, text glyphs, and clipping.
3. Adjust `--height` / `--width` or `--frames` if a popup scrolls or hasn't finished auto-sizing.

## Extending for Custom Scenes

To capture another dialog, sidebar tab, or interactive state:

1. Open [capture_harness.cpp](./scripts/capture_harness.cpp).
2. Add a new branch in the scene setup block after the initial board-load frame (before the warm-up frame loop).
3. Re-run `capture.py` — it automatically detects the updated `capture_harness.cpp` timestamp and rebuilds the cached harness binary.

## Notes

- On macOS, if `Roboto`/`Liberation Sans`/`DejaVu Sans` are unavailable, `Fonts` falls back to `Arial`, which lacks a few Unicode symbols (such as `↺` and `↻`).
- Running against a board file may create or open its sidecar SQLite file only on edits; the built-in scenes perform read-only rendering.
