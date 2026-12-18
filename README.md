## Open Board Viewer [![Build Status](../../actions/workflows/make_packages.yml/badge.svg?event=push)](../../actions/)

Linux SDL/ImGui edition software for viewing .brd files, intended as a drop-in
replacement for the "Test_Link" software and "Landrex".


[![Walkthrough of OpenBoardView R7.2](http://img.youtube.com/vi/6CrNRo1UP5g/0.jpg)](http://www.youtube.com/watch?v=6CrNRo1UP5g "OpenBoardView R7.2 demonstration, with voice-over")

[![Demo Video](https://github.com/OpenBoardView/OpenBoardView/blob/master/asset/screenshot.png)]()


![Common net pin halo](https://github.com/OpenBoardView/OpenBoardView/blob/master/asset/screenshot-halo.png)

![Part searching](https://github.com/OpenBoardView/OpenBoardView/blob/master/asset/screenshot-partsearch.png)


### Features

- Annotations (per board database file)
- Part and pin sizes better represented
- Better outlining of irregular objects (such as connectors)
- Drag and drop
- Recently used file history
- Non-orthagonally orientated caps/resistors/diodes now drawn more realistically
- Adjustable DPI (for working on 2K/4K screens)
- Works with multiple concurrent instances


### Export an IC to KiCad

Select an IC and click **Export to KiCad** in **Component Info**. The preview shows the pad numbers and pin names that will appear on the schematic. Saved pin functions take precedence over board pin names and net names. Pins have the KiCad electrical type *unspecified*.

Choose the parent folder and click **Export and open in KiCad**. Each export gets a new folder containing a schematic with the IC placed, a reusable symbol library, and its project library table. The default location is beside the board file.

The exporter uses Python 3 and the KiCad Schematic Editor (`eeschema`). With KiCad 11 and compatible `kicad-python` bindings installed in that interpreter, it places the symbol through the schematic API. KiCad 9 and 10 open the generated schematic directly. On Linux, make `python3`, `eeschema`, and `kicad-cli` available on PATH.

### TODO

- Decode more board formats
- Compound project/file format


### Prerequisites

#### macOS
	$ brew install cmake sdl2

If you get the following error after running `build.sh`:

	urllib.error.URLError: <urlopen error [SSL: CERTIFICATE_VERIFY_FAILED] certificate verify failed: unable to get local issuer certificate (_ssl.c:997)>


Run the script at `/Applications/Python3.x/Install Certificates.command`.


#### Ubuntu

For Ubuntu developers, you'll need the following packages at a minimum;

	$ apt-get install git build-essential cmake libsdl2-dev libgtk-3-dev

#### Fedora

For Fedora, you will need the following packages at a minimum;

	$ dnf install @development-tools

	$ dnf install SDL2-devel gtk3-devel fontconfig-devel cmake

### Installation

1. Clone the project
```
$ git clone --recursive 'https://github.com/OpenBoardView/OpenBoardView'
```
2. Build it
```
$ ./build.sh
```
3. Sign it (skip if you're not on running macOS)
```
$ codesign --force --deep --sign - ./openboardview.app
```
4. Run it!
```
$ ./bin/openboardview
```
...or...
```
$ ./openboardview.sh
```
...or...
```
$ open ./openboardview.app
```

### Usage

- Ctrl-O: Open file select dialog

- w/a/s/d: pan viewport over board
- x: Reset zoom and center
- Mouse scroll, -/=: Zoom out/in
- Mouse click-hold-drag, Numeric pad up/down/left/right: pan viewport over board
- Numeric pad +/-: zoom board
- Numeric pad 5: Reset zoom and center
- Space, Middle mouse click: Flip board
- R/./Numpad-Del: Rotate clockwise
- ,/Numpad-Ins: Rotate counter-clockwise

- /, Ctrl-F: Search
- ESC: Clear search results and selected parts

- p: Toggle pin display
- m: Mirror board across Y-axis

- L: Show net list
- K: Show part list

### Set component values by revision

Right-click a component on the board or in the Parts list and open **Quick Edit**.
The **Details** tab includes values, component type, and population status.
The **Footprint** tab includes movement, rotation, and package sizes.
Choose a revision under **Value for**. **Board default** supplies the value shown in the
combined view and in revisions without a saved override. **Use board default**
clears the override for the selected revision. The board export includes saved
overrides in `revision_values`.

### Export a board as JSON

Open a board and choose **File → Export Board as JSON**. The default path appends
`.json` to the board filename. Schema version 2 describes the circuit across
both sides and all revisions.

- `components` is indexed by original reference designator. Each component includes
  its current reference designator, type, saved values, any named package, and
  an ordered `pins` array. For ICs, the array is the pinout or ballout.
- Each pin's `net` is a key in `nets`, which records original and current names,
  merged net names, and any saved voltages. Disconnected pins have a null `net`.
- Standalone test contacts appear in `test_pads` and use the same net keys.
- Saved temporary pad connections appear in `pad_connections`, with `first` and
  `second` endpoints. Each endpoint gives a `component` key and zero-based
  `pin_index`, or a zero-based `test_pad_index` into `test_pads`. These links
  preserve the pins' existing net assignments.
- Open **Quick Edit** on a transistor and choose NPN, PNP, NMOS, PMOS, Pre-biased NPN, or Pre-biased PNP.
  The saved subtype appears on the footprint.
  For a pre-biased BJT, enter R1 (input to base) or R2 (base to emitter) in
  resistor notation such as `4.7k` and click **Apply resistor values**. The
  JSON export includes `transistor_subtype` and any entered `transistor_r1`
  or `transistor_r2`.
- Use **Set Function** in the pin context menu to label terminals such as
  gate, source, and drain. The export preserves these labels alongside the
  original and current pin numbers.
