"""Build and open a self-contained KiCad schematic from the OpenBoardView preview."""

import json
import math
from pathlib import Path
import re
import shutil
import subprocess
import sys
from uuid import uuid4


GRID_MM = 2.54
FONT = '(effects (font (size 1.27 1.27)))'
LIBRARY = 'OpenBoardView'


def quoted(text):
    return '"' + text.replace('\\', '\\\\').replace('"', '\\"').replace('\r', '\\r').replace('\n', '\\n').replace('\t', '\\t') + '"'


def mm(steps):
    return f'{steps * GRID_MM:.4f}'.rstrip('0').rstrip('.')


def prop(name, value, x, y):
    return f'(property "{name}" {quoted(value)} (at {mm(x)} {mm(y)} 0) {FONT})'


class Symbol:
    def __init__(self, layout):
        self.width = layout['width']
        self.height = layout['height']
        self.pin_length = layout['pin_length']
        self.pins = layout['pins']
        self.reference = layout['reference']
        self.value = layout['value']
        self.name = re.sub(r'[^a-zA-Z0-9_.+-]+', '_', self.value).strip('._') or self.reference
        self.lib_id = f'{LIBRARY}:{self.name}'
        # Leave room on the sheet for the rendered pin ends, numbers and fields.
        self.x = 10 + self.pin_length
        self.y = 15

    def definition(self, identifier):
        prefix = self.reference.rstrip('0123456789')
        shapes = [f'(rectangle (start 0 0) (end {mm(self.width)} {mm(-self.height)}) '
                  '(stroke (width 0.254) (type default)) (fill (type background)))']
        for p in self.pins:
            shapes.append(
                f'(pin unspecified line (at {mm(p["x"])} {mm(-p["y"])} {180 if p["right"] else 0}) '
                f'(length {mm(self.pin_length)}) (name {quoted(p["name"] or "~")} {FONT}) '
                f'(number {quoted(p["number"])} {FONT}))'
            )
        return '\n'.join([
            f'(symbol {quoted(identifier)} (pin_names (offset 1.27)) (in_bom yes) (on_board yes)',
            prop('Reference', prefix, self.width / 2, 2),
            prop('Value', self.value, self.width / 2, 1),
            f'(symbol {quoted(self.name + "_1_1")}', *shapes, '))'
        ])

    def schematic(self, sheet_id, placed):
        # KiCad library coordinates are Y-up. Sheet coordinates increase downwards.
        fields_x = self.x + self.width / 2
        instance = ''
        if placed:
            instance = '\n'.join([
                f'(symbol (lib_id {quoted(self.lib_id)}) (at {mm(self.x)} {mm(self.y)} 0) (unit 1)',
                f'(in_bom yes) (on_board yes) (uuid "{uuid4()}")',
                prop('Reference', self.reference, fields_x, self.y - 2),
                prop('Value', self.value, fields_x, self.y - 1),
                *(f'(pin {quoted(p["number"])} (uuid "{uuid4()}"))' for p in self.pins),
                f'(instances (project "symbol" (path "/{sheet_id}" (reference {quoted(self.reference)}) (unit 1)))))'
            ])
        page_w = math.ceil((self.x + self.width + self.pin_length + 10) * GRID_MM)
        page_h = math.ceil((self.y + self.height + 12) * GRID_MM)
        paper = '"A4"' if page_w <= 297 and page_h <= 210 else f'"User" {max(297, page_w)} {max(210, page_h)}'
        return '\n'.join([
            '(kicad_sch (version 20250114) (generator "openboardview")',
            f'(uuid "{sheet_id}") (paper {paper})',
            f'(lib_symbols {self.definition(self.lib_id) if placed else ""})',
            instance, '(sheet_instances (path "/" (page "1"))))\n'
        ])


def api_place(path, symbol, cli):
    from kipy import KiCad
    from kipy.geometry import Vector2

    if not hasattr(KiCad, 'get_schematic'):
        raise RuntimeError('Install kicad-python bindings with KiCad 11 schematic support.')
    from kipy.kicad import LibraryTableScope, LibraryType

    session = KiCad(headless=True, kicad_cli_path=cli, file_path=str(path), timeout_ms=15000)
    try:
        sch = session.get_schematic()
        session.load_all_libraries(LibraryType.LT_SYMBOL)
        session.wait_for_libraries(LibraryType.LT_SYMBOL, scope=LibraryTableScope.LTS_PROJECT)
        position = Vector2.from_xy_mm(symbol.x * GRID_MM, symbol.y * GRID_MM)
        sch.place_symbol_from_library(symbol.lib_id, position, reference=symbol.reference)
        sch.save()
    finally:
        session.close()


def executables():
    cli = shutil.which('kicad-cli')
    editor = shutil.which('eeschema')
    if not cli and not editor:
        cli, editor = shutil.which('kicad-cli-nightly'), shutil.which('eeschema-nightly')
    if sys.platform == 'darwin':
        bundle = Path('/Applications/KiCad/KiCad.app/Contents')
        cli = cli or shutil.which(str(bundle / 'MacOS/kicad-cli'))
        editor = editor or shutil.which(str(bundle / 'Applications/eeschema.app/Contents/MacOS/eeschema'))
    return cli, editor


def export(folder):
    layout = json.loads((folder / 'request.json').read_text(encoding='utf-8'))
    symbol = Symbol(layout)
    path = folder / 'symbol.kicad_sch'
    (folder / 'symbol.kicad_sym').write_text(
        '(kicad_symbol_lib (version 20241209) (generator "openboardview")\n'
        + symbol.definition(symbol.name) + ')\n', encoding='utf-8')
    (folder / 'sym-lib-table').write_text(
        '(sym_lib_table (version 7)\n'
        f'  (lib (name "{LIBRARY}") (type "KiCad") (uri "${{KIPRJMOD}}/symbol.kicad_sym") '
        '(options "") (descr "")))\n', encoding='utf-8')
    (folder / 'symbol.kicad_pro').write_text('{}\n', encoding='utf-8')
    sheet_id = uuid4()
    cli, editor = executables()
    version = ''
    if cli:
        try:
            version = subprocess.check_output([cli, 'version'], text=True, timeout=10).strip()
        except (OSError, subprocess.SubprocessError):
            pass  # The editor can still open a self-contained schematic.
    release = re.match(r'(\d+)\.(\d+)', version)
    # Development builds leading up to 11 report 10.99.
    use_api = release and tuple(map(int, release.groups())) >= (10, 99)
    path.write_text(symbol.schematic(sheet_id, placed=not use_api), encoding='utf-8')
    if use_api:
        try:
            api_place(path, symbol, cli)
        except Exception as exc:
            # Always regenerate from the preview. A failed IPC save may have partially succeeded.
            path.write_text(symbol.schematic(sheet_id, placed=True), encoding='utf-8')
            method = f'Opened the generated schematic. Python API unavailable ({exc}).'
        else:
            method = 'Placed the IC with the KiCad Python API and opened the schematic.'
    else:
        method = f'Opened the generated schematic in KiCad {version}.' if version else 'Opened the generated schematic in KiCad.'
    if not editor:
        raise RuntimeError('Saved symbol.kicad_sch and symbol.kicad_sym. Install eeschema or add it to PATH to open automatically.')
    process = subprocess.Popen([editor, str(path)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        code = process.wait(timeout=0.8)
    except subprocess.TimeoutExpired:
        return method
    if code:
        raise RuntimeError(f'Saved the symbol and schematic. The KiCad editor exited with code {code} during startup.')
    return method


if __name__ == '__main__':
    directory = Path(sys.argv[1]).absolute()
    try:
        message = export(directory)
        code = 0
    except Exception as error:
        message = str(error) or type(error).__name__
        code = 1
    (directory / 'result.txt').write_text(message, encoding='utf-8')
    sys.exit(code)
