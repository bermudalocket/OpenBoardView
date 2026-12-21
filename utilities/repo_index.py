#!/usr/bin/env python3
"""Deterministic local repository indexer and query CLI for OpenBoardView.

Generates `.obv_index/index.json` (gitignored) from `src/openboardview/`,
`tests/obv_tests.cpp`, and `utilities/` using Python 3 stdlib only.
Also links `compile_commands.json` from the active build directory when present.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = REPO_ROOT / "src" / "openboardview"
TESTS_FILE = REPO_ROOT / "tests" / "obv_tests.cpp"
CMAKE_FILE = SRC_DIR / "CMakeLists.txt"
INDEX_DIR = REPO_ROOT / ".obv_index"
INDEX_FILE = INDEX_DIR / "index.json"

CODE_EXTS = {".h", ".hpp", ".cpp", ".c", ".mm"}
BUILD_CANDIDATES = ("build-fast", "build-fast-debug", "release_build", "debug_build", "build")

RE_INCLUDE = re.compile(r'^\s*#include\s+"([^"]+)"')
RE_TYPE_DECL = re.compile(
    r"^\s*(?:template\s*<[^>]+>\s*)?(class|struct|enum(?:\s+class)?|namespace)\s+"
    r"([A-Za-z_]\w*(?:::[A-Za-z_]\w*)*)\b(?!\s*;)"
)
RE_METHOD_DEF = re.compile(
    r"^(?:(?:inline|static|virtual|constexpr)\s+)*"
    r"(?:[A-Za-z_][\w:<>,\s\*&]+?\s+)?"
    r"([A-Za-z_]\w*(?:::[A-Za-z_]\w*)*::~?[A-Za-z_]\w*)\s*\("
)
RE_FREE_FUNC_DEF = re.compile(
    r"^(?:(?:inline|constexpr)\s+)?"
    r"(?:const\s+)?(?:std::)?[A-Za-z_][\w:<>,\s\*&]*?\s+"
    r"([A-Za-z_]\w*)\s*\([^;]*\)\s*(?:const\s*)?\{\s*$"
)
RE_TEST_FUNC = re.compile(r"^void\s+(Test[A-Za-z0-9_]*)\s*\(")
RE_SCHEMA_VER = re.compile(r"kCurrentSchemaVersion\s*=\s*(\d+)")
RE_CREATE_TABLE = re.compile(
    r"CREATE\s+TABLE\s+IF\s+NOT\s+EXISTS\s+([a-zA-Z_]\w*)\s*\((.*?)\);",
    re.IGNORECASE | re.DOTALL,
)
RE_ENSURE_COL = re.compile(
    r'EnsureColumn\s*\(\s*sqldb\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"'
)
RE_COL_STRUCT = re.compile(r'\{"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\}')
RE_LOOP_ENSURE = re.compile(
    r'for\s*\(\s*const\s+char\s*\*column\s*:\s*\{([^}]+)\}\s*\)\s*'
    r'(?:if\s*\(\s*!)?EnsureColumn\s*\(\s*sqldb\s*,\s*"([^"]+)"\s*,\s*column'
)


def rel(path: Path) -> str:
    return path.relative_to(REPO_ROOT).as_posix()


def iter_source_files() -> list[Path]:
    files: list[Path] = []
    for root, dirs, filenames in os.walk(SRC_DIR):
        dirs.sort()
        for name in sorted(filenames):
            p = Path(root) / name
            if p.suffix in CODE_EXTS:
                files.append(p)
    if TESTS_FILE.exists():
        files.append(TESTS_FILE)
    return files


def strip_c_string_concat(src: str) -> str:
    """Collapse adjacent C string literals so multi-line SQL statements parse cleanly."""
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', src)
    return "\n".join(parts)


def parse_cmake_targets() -> dict[str, list[str]]:
    text = CMAKE_FILE.read_text(encoding="utf-8", errors="replace")
    targets: dict[str, list[str]] = {"openboardview": [], "obv_tests": []}

    # Collect every *.cpp / *.c / *.mm referenced inside SOURCES or add_executable(obv_tests ...)
    obv_tests_match = re.search(
        r"add_executable\s*\(\s*obv_tests\s+(.*?)\)", text, re.DOTALL
    )
    if obv_tests_match:
        for tok in re.findall(r"[\w/${}.-]+\.(?:cpp|c|mm)", obv_tests_match.group(1)):
            tok = tok.replace("${PROJECT_SOURCE_DIR}/", "")
            targets["obv_tests"].append(tok)

    # All sources referenced in set(SOURCES ...) and LIST(APPEND SOURCES ...)
    for block in re.findall(
        r"(?:set\s*\(\s*SOURCES|LIST\s*\(\s*APPEND\s+SOURCES)\b(.*?)\)",
        text,
        re.DOTALL,
    ):
        for tok in re.findall(r"[\w/.-]+\.(?:cpp|c|mm)", block):
            if tok not in targets["openboardview"]:
                targets["openboardview"].append(tok)

    return targets


def parse_schema() -> dict[str, Any]:
    schema_files = [SRC_DIR / "BoardStateSchema.cpp", SRC_DIR / "BoardStateBOM.cpp"]
    version = None
    tables: dict[str, list[str]] = {}

    for sf in schema_files:
        if not sf.exists():
            continue
        raw = sf.read_text(encoding="utf-8", errors="replace")
        mver = RE_SCHEMA_VER.search(raw)
        if mver:
            version = int(mver.group(1))

        # Parse SQL string literals for CREATE TABLE statements
        collapsed = re.sub(r'"\s*\n\s*"', "", raw)
        for m in RE_CREATE_TABLE.finditer(collapsed):
            tname = m.group(1)
            body = m.group(2)
            cols = tables.setdefault(tname, [])
            # Split top-level comma-separated definitions (ignoring parens in CHECK/PRIMARY KEY)
            depth = 0
            cur: list[str] = []
            items: list[str] = []
            for ch in body:
                if ch == "(":
                    depth += 1
                elif ch == ")":
                    depth = max(0, depth - 1)
                if ch == "," and depth == 0:
                    items.append("".join(cur).strip())
                    cur = []
                else:
                    cur.append(ch)
            if cur:
                items.append("".join(cur).strip())
            for item in items:
                if not item:
                    continue
                head = item.split()[0]
                if head.split("(")[0].upper() in ("PRIMARY", "UNIQUE", "FOREIGN", "CHECK", "CONSTRAINT"):
                    continue
                col = head.strip('`"[]')
                if col and col not in cols:
                    cols.append(col)

        # EnsureColumn direct calls
        for tname, col in RE_ENSURE_COL.findall(raw):
            cols = tables.setdefault(tname, [])
            if col not in cols:
                cols.append(col)

        # EnsureColumn table/col struct arrays
        for tname, col, _ in RE_COL_STRUCT.findall(raw):
            if tname in tables and col not in tables[tname]:
                tables[tname].append(col)

        # EnsureColumn range-for loops
        for col_list, tname in RE_LOOP_ENSURE.findall(raw):
            cols = tables.setdefault(tname, [])
            for col in re.findall(r'"([^"]+)"', col_list):
                if col not in cols:
                    cols.append(col)

    return {
        "user_version": version,
        "table_count": len(tables),
        "tables": dict(sorted(tables.items())),
    }


def resolve_local_include(src_file: Path, inc: str) -> str | None:
    cand = (src_file.parent / inc).resolve()
    if cand.exists() and SRC_DIR in cand.parents:
        return rel(cand)
    cand2 = (SRC_DIR / inc).resolve()
    if cand2.exists() and SRC_DIR in cand2.parents:
        return rel(cand2)
    return None


def build_index() -> dict[str, Any]:
    files_info: dict[str, Any] = {}
    symbols: list[dict[str, Any]] = []
    tests: list[dict[str, Any]] = []
    rev_includes: dict[str, list[str]] = {}
    max_mtime = 0.0

    for extra in (CMAKE_FILE,):
        if extra.exists():
            max_mtime = max(max_mtime, extra.stat().st_mtime)

    for path in iter_source_files():
        st = path.stat()
        max_mtime = max(max_mtime, st.st_mtime)
        rpath = rel(path)
        text = path.read_text(encoding="utf-8", errors="replace")
        lines = text.splitlines()

        local_incs: list[str] = []
        tu_methods: list[str] = []
        in_anon_ns = False
        brace_depth = 0
        anon_ns_depth: int | None = None

        for idx, line in enumerate(lines, 1):
            m_inc = RE_INCLUDE.match(line)
            if m_inc:
                resolved = resolve_local_include(path, m_inc.group(1))
                if resolved and resolved not in local_incs:
                    local_incs.append(resolved)
                    rev_includes.setdefault(resolved, []).append(rpath)

            stripped = line.strip()
            if stripped.startswith("//") or stripped.startswith("/*") or stripped.startswith("*"):
                continue

            if path == TESTS_FILE:
                m_test = RE_TEST_FUNC.match(line)
                if m_test:
                    tests.append({"name": m_test.group(1), "line": idx})
                continue

            # Track anonymous namespace in .cpp files to skip file-local helper noise
            if path.suffix != ".h" and re.match(r"^\s*namespace\s*\{", line):
                in_anon_ns = True
                anon_ns_depth = brace_depth
            brace_depth += line.count("{") - line.count("}")
            if in_anon_ns and anon_ns_depth is not None and brace_depth <= anon_ns_depth:
                in_anon_ns = False
                anon_ns_depth = None

            if not in_anon_ns:
                m_type = RE_TYPE_DECL.match(line)
                if m_type:
                    kind = m_type.group(1)
                    name = m_type.group(2)
                    if not (kind == "struct" and name in ("globals",)):
                        symbols.append({"kind": kind, "name": name, "file": rpath, "line": idx})

                if path.suffix in (".cpp", ".c", ".mm"):
                    m_meth = RE_METHOD_DEF.match(line)
                    if m_meth and not stripped.startswith(("if", "for", "while", "switch", "return")):
                        sym = m_meth.group(1)
                        symbols.append({"kind": "method", "name": sym, "file": rpath, "line": idx})
                        tu_methods.append(sym)
                    elif brace_depth <= 1 and not stripped.startswith("static "):
                        m_fn = RE_FREE_FUNC_DEF.match(line)
                        if m_fn and m_fn.group(1) not in ("if", "for", "while", "switch", "catch"):
                            symbols.append(
                                {"kind": "func", "name": m_fn.group(1), "file": rpath, "line": idx}
                            )

        files_info[rpath] = {
            "lines": len(lines),
            "includes": local_incs,
            "methods": tu_methods,
        }

    for k in rev_includes:
        rev_includes[k] = sorted(set(rev_includes[k]))

    return {
        "max_mtime": max_mtime,
        "file_count": len(files_info),
        "targets": parse_cmake_targets(),
        "schema": parse_schema(),
        "tests": tests,
        "files": files_info,
        "reverse_includes": dict(sorted(rev_includes.items())),
        "symbols": symbols,
    }


def latest_repo_mtime() -> float:
    mt = CMAKE_FILE.stat().st_mtime if CMAKE_FILE.exists() else 0.0
    for p in iter_source_files():
        t = p.stat().st_mtime
        if t > mt:
            mt = t
    return mt


def load_or_refresh(force: bool = False) -> dict[str, Any]:
    if not force and INDEX_FILE.exists():
        try:
            data = json.loads(INDEX_FILE.read_text(encoding="utf-8"))
            if data.get("max_mtime", 0.0) >= latest_repo_mtime():
                return data
        except (OSError, json.JSONDecodeError):
            pass
    data = build_index()
    INDEX_DIR.mkdir(parents=True, exist_ok=True)
    INDEX_FILE.write_text(json.dumps(data, indent=1, sort_keys=False) + "\n", encoding="utf-8")
    return data


def sync_compile_commands() -> str | None:
    best: Path | None = None
    best_mtime = -1.0
    for name in BUILD_CANDIDATES:
        cand = REPO_ROOT / name / "compile_commands.json"
        if cand.exists():
            mt = cand.stat().st_mtime
            if mt > best_mtime:
                best = cand
                best_mtime = mt
    if best is None:
        return None
    link = REPO_ROOT / "compile_commands.json"
    target = best.relative_to(REPO_ROOT)
    if link.is_symlink() or link.exists():
        if link.is_symlink() and os.readlink(link) == str(target):
            return str(target)
        link.unlink()
    link.symlink_to(target)
    return str(target)


def cmd_refresh(args: argparse.Namespace) -> int:
    data = load_or_refresh(force=True)
    cc = sync_compile_commands()
    print(
        f"Indexed {data['file_count']} files, {len(data['symbols'])} symbols, "
        f"{data['schema']['table_count']} SQLite tables (v{data['schema']['user_version']}), "
        f"{len(data['tests'])} tests -> {rel(INDEX_FILE)}"
    )
    if cc:
        print(f"Linked compile_commands.json -> {cc}")
    else:
        print("compile_commands.json: not found in build dirs (configure with -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)")
    if args.ctags:
        ctags = shutil.which("ctags")
        if not ctags:
            print("ctags: not installed (skipped)", file=sys.stderr)
        else:
            subprocess.run(
                [ctags, "-R", "--c++-kinds=+p", "--fields=+iaS", "-f", str(REPO_ROOT / "tags"), "src/openboardview", "tests"],
                cwd=REPO_ROOT,
                check=True,
            )
            print("Generated tags via ctags")
    return 0


def cmd_tu(args: argparse.Namespace) -> int:
    data = load_or_refresh()
    flt = (args.filter or "").lower()
    for path, info in sorted(data["files"].items()):
        if not path.endswith((".cpp", ".c", ".mm")):
            continue
        if flt:
            if flt not in path.lower():
                continue
        else:
            base = Path(path).name
            if not (base.startswith("BoardView") or base.startswith("BoardState")):
                continue
        methods = [m.split("::", 1)[-1] for m in info["methods"]]
        preview = ", ".join(methods[:8])
        if len(methods) > 8:
            preview += f" (+{len(methods) - 8})"
        print(f"{path} ({info['lines']}L): {preview}")
    return 0


def cmd_symbol(args: argparse.Namespace) -> int:
    data = load_or_refresh()
    pat = re.compile(args.pattern, re.IGNORECASE)
    matches = [s for s in data["symbols"] if pat.search(s["name"])]
    if args.kind:
        matches = [s for s in matches if s["kind"] == args.kind]
    total = len(matches)
    for s in matches[: args.limit]:
        print(f"{s['kind']:<10} {s['file']}:{s['line']}  {s['name']}")
    if total > args.limit:
        print(f"... ({total - args.limit} more matches; refine pattern or pass --limit)")
    elif total == 0:
        print(f"No symbols matching '{args.pattern}'")
    return 0


def cmd_schema(args: argparse.Namespace) -> int:
    data = load_or_refresh()
    schema = data["schema"]
    flt = (args.filter or "").lower()
    print(f"SQLite schema user_version = {schema['user_version']} ({schema['table_count']} tables)")
    for tname, cols in schema["tables"].items():
        if flt and flt not in tname.lower() and not any(flt in c.lower() for c in cols):
            continue
        print(f"  {tname}({', '.join(cols)})")
    return 0


def cmd_includes(args: argparse.Namespace) -> int:
    data = load_or_refresh()
    needle = args.file.lower()
    matched = [p for p in data["files"] if needle in p.lower()]
    if not matched:
        print(f"No file matching '{args.file}'")
        return 1
    for p in matched[:5]:
        info = data["files"][p]
        rev = data["reverse_includes"].get(p, [])
        print(f"{p} ({info['lines']}L):")
        print(f"  includes ({len(info['includes'])}): {', '.join(info['includes']) or '(none)'}")
        if rev:
            shown = ", ".join(rev[:15]) + (f" (+{len(rev) - 15})" if len(rev) > 15 else "")
            print(f"  included_by ({len(rev)}): {shown}")
    return 0


def cmd_tests(args: argparse.Namespace) -> int:
    data = load_or_refresh()
    flt = (args.filter or "").lower()
    for t in data["tests"]:
        if flt and flt not in t["name"].lower():
            continue
        print(f"tests/obv_tests.cpp:{t['line']}  {t['name']}")
    return 0


def cmd_targets(args: argparse.Namespace) -> int:
    data = load_or_refresh()
    targets = data["targets"]
    print(f"openboardview SOURCES: {len(targets['openboardview'])} translation units")
    print(f"obv_tests sources: {len(targets['obv_tests'])} ({', '.join(targets['obv_tests'])})")
    tracked = set(targets["openboardview"])
    unregistered = []
    for p in sorted(data["files"]):
        if not p.startswith("src/openboardview/") or not p.endswith((".cpp", ".c", ".mm")):
            continue
        sub = p[len("src/openboardview/") :]
        if sub not in tracked:
            unregistered.append(p)
    if unregistered:
        print("Unregistered in src/openboardview/CMakeLists.txt:", ", ".join(unregistered))
    else:
        print("All src/openboardview translation units are registered in CMakeLists.txt.")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="OpenBoardView deterministic repo index & query CLI")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_ref = sub.add_parser("refresh", help="Rebuild .obv_index/index.json and sync compile_commands.json")
    p_ref.add_argument("--ctags", action="store_true", help="Also run Universal Ctags if installed")
    p_ref.set_defaults(func=cmd_refresh)

    p_tu = sub.add_parser("tu", help="List BoardView/BoardState translation units and methods")
    p_tu.add_argument("filter", nargs="?", help="Optional filename substring filter")
    p_tu.set_defaults(func=cmd_tu)

    p_sym = sub.add_parser("symbol", help="Search indexed declarations and definitions")
    p_sym.add_argument("pattern", help="Regex / substring pattern")
    p_sym.add_argument("--kind", choices=["class", "struct", "enum", "enum class", "namespace", "method", "func"])
    p_sym.add_argument("--limit", type=int, default=40)
    p_sym.set_defaults(func=cmd_symbol)

    p_sch = sub.add_parser("schema", help="List SQLite schema version, tables, and columns")
    p_sch.add_argument("filter", nargs="?", help="Optional table/column substring filter")
    p_sch.set_defaults(func=cmd_schema)

    p_inc = sub.add_parser("includes", help="Show direct local includes and reverse dependents")
    p_inc.add_argument("file", help="File path substring (e.g. BoardState.h)")
    p_inc.set_defaults(func=cmd_includes)

    p_tst = sub.add_parser("tests", help="List Test* functions in tests/obv_tests.cpp")
    p_tst.add_argument("filter", nargs="?", help="Optional test name substring filter")
    p_tst.set_defaults(func=cmd_tests)

    p_tgt = sub.add_parser("targets", help="Show CMake targets and check for unregistered TUs")
    p_tgt.set_defaults(func=cmd_targets)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
