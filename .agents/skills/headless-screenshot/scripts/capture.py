#!/usr/bin/env python3
"""Compile (with caching) and run the headless OpenBoardView OpenGL screenshot harness."""

from __future__ import annotations

import argparse
import os
import pathlib
import platform
import shlex
import shutil
import subprocess
import sys
import tempfile


SKILL_DIR = pathlib.Path(__file__).resolve().parent.parent
REPO_ROOT = SKILL_DIR.parents[2]
HARNESS_SRC = SKILL_DIR / "scripts" / "capture_harness.cpp"
DEFAULT_BOARD = SKILL_DIR / "resources" / "demo_board.brd"
BUILD_CANDIDATES = ("build", "build-fast", "release_build", "debug_build")


def detect_build_dir(explicit: str | None) -> pathlib.Path:
    if explicit:
        path = pathlib.Path(explicit).expanduser().resolve()
        if not path.is_dir():
            sys.exit(f"Error: build directory does not exist: {path}")
        return path
    for name in BUILD_CANDIDATES:
        candidate = REPO_ROOT / name
        obj_dir = candidate / "src" / "openboardview" / "CMakeFiles" / "openboardview.dir"
        if obj_dir.is_dir():
            return candidate
    sys.exit(
        "Error: could not find a compiled OpenBoardView build directory "
        f"(checked {', '.join(BUILD_CANDIDATES)}). Build the openboardview target first "
        "or pass --build-dir."
    )


def detect_compiler() -> str:
    for cc in ("clang++", "g++", "c++"):
        found = shutil.which(cc)
        if found:
            return found
    sys.exit("Error: no C++ compiler found (tried clang++, g++, c++).")


def detect_sdl2_cflags() -> list[str]:
    if shutil.which("pkg-config"):
        res = subprocess.run(
            ["pkg-config", "--cflags", "sdl2"],
            capture_output=True,
            text=True,
        )
        if res.returncode == 0 and res.stdout.strip():
            return shlex.split(res.stdout.strip())
    flags: list[str] = []
    for candidate in (
        "/opt/homebrew/include/SDL2",
        "/usr/local/include/SDL2",
        "/usr/include/SDL2",
    ):
        if pathlib.Path(candidate).is_dir():
            flags.append(f"-I{candidate}")
    return flags


def detect_sdl2_libs() -> list[str]:
    if shutil.which("pkg-config"):
        res = subprocess.run(
            ["pkg-config", "--libs", "sdl2"],
            capture_output=True,
            text=True,
        )
        if res.returncode == 0 and res.stdout.strip():
            return shlex.split(res.stdout.strip())
    if platform.system() == "Darwin":
        for dylib in (
            "/opt/homebrew/lib/libSDL2-2.0.0.dylib",
            "/usr/local/lib/libSDL2-2.0.0.dylib",
        ):
            if pathlib.Path(dylib).exists():
                return [dylib]
    return ["-lSDL2"]


def collect_objects_and_libs(build_dir: pathlib.Path) -> tuple[list[str], list[str], list[str]]:
    """Return (object_files, link_libs, link_flags) from link.txt or CMake object scan."""
    obv_build = build_dir / "src" / "openboardview"
    obj_root = obv_build / "CMakeFiles" / "openboardview.dir"
    link_txt = obj_root / "link.txt"

    if link_txt.is_file():
        tokens = shlex.split(link_txt.read_text())
        objs: list[str] = []
        libs: list[str] = []
        link_flags: list[str] = []
        i = 1  # skip compiler binary
        while i < len(tokens):
            tok = tokens[i]
            if tok == "-o":
                i += 2
                continue
            if tok == "-framework" and i + 1 < len(tokens):
                libs.extend(["-framework", tokens[i + 1]])
                i += 2
                continue
            if tok == "-arch" and i + 1 < len(tokens):
                link_flags.extend(["-arch", tokens[i + 1]])
                i += 2
                continue
            if tok.startswith("-Wl,") or tok.startswith("-mmacosx-version-min="):
                # Avoid forcing an obsolete deployment target warning if newer dylib is linked
                if not tok.startswith("-mmacosx-version-min="):
                    link_flags.append(tok)
                i += 1
                continue
            if tok.endswith(".o"):
                if "main_opengl.cpp.o" not in tok:
                    p = pathlib.Path(tok)
                    objs.append(str(p if p.is_absolute() else (obv_build / p).resolve()))
                i += 1
                continue
            if tok.startswith(("-l", "-L")) or tok.endswith((".a", ".dylib", ".so", ".tbd")):
                p = pathlib.Path(tok)
                if not tok.startswith("-") and not p.is_absolute():
                    libs.append(str((obv_build / p).resolve()))
                else:
                    libs.append(tok)
                i += 1
                continue
            i += 1
        if objs:
            return objs, libs, link_flags

    # Fallback (e.g., Ninja builds without link.txt): collect *.o directly.
    objs = sorted(
        str(p) for p in obj_root.rglob("*.o") if "main_opengl.cpp.o" not in p.name
    )
    if not objs:
        sys.exit(f"Error: no compiled object files found under {obj_root}")

    libs = []
    for rel in (
        "src/libimgui.a",
        "src/libmpc.a",
        "src/glad/libglad.a",
        "src/sqlite3/libsqlite3.a",
    ):
        cand = build_dir / rel
        if cand.is_file():
            libs.append(str(cand))

    libs.extend(detect_sdl2_libs())
    link_flags = []
    if platform.system() == "Darwin":
        link_flags.append("-Wl,-search_paths_first")
        libs.extend(["-lsqlite3", "-lz", "-framework", "Cocoa", "-framework", "OpenGL"])
    else:
        libs.extend(["-lsqlite3", "-lz", "-lGL", "-ldl", "-lpthread"])
    return objs, libs, link_flags


def needs_rebuild(binary: pathlib.Path, objs: list[str], force: bool) -> bool:
    if force or not binary.is_file():
        return True
    bin_mtime = binary.stat().st_mtime
    if HARNESS_SRC.stat().st_mtime > bin_mtime:
        return True
    for obj in objs:
        p = pathlib.Path(obj)
        if p.exists() and p.stat().st_mtime > bin_mtime:
            return True
    return False


def build_harness(build_dir: pathlib.Path, force: bool) -> pathlib.Path:
    cache_dir = build_dir / "headless_capture"
    cache_dir.mkdir(parents=True, exist_ok=True)
    obj_out = cache_dir / "capture_harness.o"
    bin_out = cache_dir / "capture_harness"

    objs, libs, link_flags = collect_objects_and_libs(build_dir)
    if not needs_rebuild(bin_out, objs, force):
        return bin_out

    cc = detect_compiler()
    includes = [
        REPO_ROOT / "src" / "openboardview",
        build_dir / "include",
        REPO_ROOT / "src",
        REPO_ROOT / "src" / "imgui",
        REPO_ROOT / "src" / "imgui" / "backends",
        build_dir / "src" / "glad" / "include",
        REPO_ROOT / "src" / "filesystem" / "include",
        REPO_ROOT / "src" / "utf8",
        REPO_ROOT / "src" / "stb",
        REPO_ROOT / "src" / "mpc",
    ]

    compile_cmd = [
        cc,
        "-std=c++17",
        "-O2",
        "-DENABLE_SDL2",
        "-DENABLE_GL1",
        "-DENABLE_GL3",
        "-DImDrawIdx=unsigned int",
        "-DIMGUI_IMPL_OPENGL_LOADER_GLAD",
    ]
    if platform.system() == "Darwin":
        # Match target arch from link_flags if present
        if "-arch" in link_flags:
            idx = link_flags.index("-arch")
            if idx + 1 < len(link_flags):
                compile_cmd.extend(["-arch", link_flags[idx + 1]])
        compile_cmd.append("-mmacosx-version-min=11.0")
    compile_cmd.extend(f"-I{inc}" for inc in includes if inc.is_dir())
    compile_cmd.extend(detect_sdl2_cflags())
    compile_cmd.extend(["-c", str(HARNESS_SRC), "-o", str(obj_out)])

    print(f"Compiling headless capture harness -> {obj_out}", file=sys.stderr)
    subprocess.run(compile_cmd, check=True)

    link_cmd = [cc, "-std=c++17", "-O2", *link_flags, str(obj_out), *objs, "-o", str(bin_out), *libs]
    if platform.system() == "Darwin":
        link_cmd.insert(3, "-mmacosx-version-min=11.0")

    print(f"Linking headless capture harness ({len(objs)} objects) -> {bin_out}", file=sys.stderr)
    subprocess.run(link_cmd, check=True)
    return bin_out


def convert_ppm_to_png(ppm_path: pathlib.Path, png_path: pathlib.Path) -> None:
    png_path.parent.mkdir(parents=True, exist_ok=True)
    if platform.system() == "Darwin" and shutil.which("sips"):
        subprocess.run(
            ["sips", "-s", "format", "png", str(ppm_path), "--out", str(png_path)],
            check=True,
            stdout=subprocess.DEVNULL,
        )
        return

    try:
        from PIL import Image  # type: ignore

        with Image.open(ppm_path) as img:
            img.save(png_path, format="PNG")
        return
    except ImportError:
        pass

    for tool in ("magick", "convert"):
        if shutil.which(tool):
            subprocess.run([tool, str(ppm_path), str(png_path)], check=True)
            return

    if shutil.which("ffmpeg"):
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-i", str(ppm_path), str(png_path)],
            check=True,
        )
        return

    sys.exit(
        "Error: could not convert PPM to PNG. Install Pillow, ImageMagick, or ffmpeg "
        f"(raw PPM left at {ppm_path})."
    )


def prepare_temp_config(
    cache_dir: pathlib.Path, user_config: str | None, theme: str
) -> pathlib.Path:
    lines: list[str] = []
    if user_config:
        cfg_path = pathlib.Path(user_config).expanduser().resolve()
        if not cfg_path.is_file():
            sys.exit(f"Error: config file not found: {cfg_path}")
        for line in cfg_path.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.strip().startswith("colorTheme"):
                continue
            lines.append(line)
    lines.append(f"colorTheme = {theme}")
    fd, tmp_name = tempfile.mkstemp(prefix="obv_capture_", suffix=".conf", dir=cache_dir)
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return pathlib.Path(tmp_name)


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Capture a headless PNG screenshot of OpenBoardView."
    )
    parser.add_argument("--out", required=True, help="Output PNG path")
    parser.add_argument(
        "--scene",
        choices=("board", "quick-edit", "quick-edit-component"),
        default="board",
        help="UI scene to capture (default: board)",
    )
    parser.add_argument(
        "--refdes",
        default="R101",
        help="Target component reference designator for quick-edit* scenes (default: R101)",
    )
    parser.add_argument(
        "--theme",
        choices=("dark", "light"),
        default="dark",
        help="Color theme (default: dark)",
    )
    parser.add_argument("--width", type=int, default=1280, help="Width in pixels (default: 1280)")
    parser.add_argument("--height", type=int, default=960, help="Height in pixels (default: 960)")
    parser.add_argument("--frames", type=int, default=6, help="Warm-up frames (default: 6)")
    parser.add_argument(
        "--board",
        default=str(DEFAULT_BOARD),
        help="Board file path (default: bundled demo_board.brd)",
    )
    parser.add_argument("--config", help="Optional obv.conf loaded before applying --theme")
    parser.add_argument("--build-dir", help="CMake build directory with compiled openboardview objects")
    parser.add_argument("--rebuild", action="store_true", help="Force rebuilding the harness binary")
    args = parser.parse_args()

    board_path = pathlib.Path(args.board).expanduser().resolve()
    if not board_path.is_file():
        sys.exit(f"Error: board file does not exist: {board_path}")

    out_png = pathlib.Path(args.out).expanduser().resolve()
    build_dir = detect_build_dir(args.build_dir)
    cache_dir = build_dir / "headless_capture"
    harness_bin = build_harness(build_dir, args.rebuild)

    ppm_path = cache_dir / "capture.ppm"
    tmp_cfg = prepare_temp_config(cache_dir, args.config, args.theme)
    try:
        cmd = [
            str(harness_bin),
            "--board",
            str(board_path),
            "--out",
            str(ppm_path),
            "--config",
            str(tmp_cfg),
            "--theme",
            args.theme,
            "--scene",
            args.scene,
            "--refdes",
            args.refdes,
            "--width",
            str(args.width),
            "--height",
            str(args.height),
            "--frames",
            str(args.frames),
        ]
        subprocess.run(cmd, check=True)
    finally:
        tmp_cfg.unlink(missing_ok=True)

    convert_ppm_to_png(ppm_path, out_png)
    print(f"Saved PNG screenshot: {out_png}")


if __name__ == "__main__":
    main()
