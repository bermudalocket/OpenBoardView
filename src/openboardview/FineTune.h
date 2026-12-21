#pragma once

#include "ComponentFootprint.h"

#include <cstddef>
#include <string>
#include <vector>

namespace FineTune {

constexpr float kMmPerMil = 0.0254f;
constexpr int kMaxGridDim = 256;
constexpr int kMaxGridPins = 4096;
constexpr float kMinPadRadiusMils = 0.5f;   // 0.0254 mm diameter
constexpr float kMaxPadRadiusMils = 200.f;  // 10.16 mm diameter
constexpr float kMinZoom = 0.25f;
constexpr float kMaxZoom = 16.f;

struct Vec2 {
	float x = 0.f;
	float y = 0.f;
};

struct Rect {
	float minX = 0.f;
	float minY = 0.f;
	float maxX = 0.f;
	float maxY = 0.f;

	float Width() const { return maxX - minX; }
	float Height() const { return maxY - minY; }
	Vec2 Center() const { return {(minX + maxX) * 0.5f, (minY + maxY) * 0.5f}; }
};

struct PinItem {
	std::string originalNumber;
	std::string displayName;
	float x = 0.f;
	float y = 0.f;
	float radius = 10.f; // mils (stored in Pin::diameter)
};

// Matches BoardView::CoordToScreen / ScreenToCoord orientation (Y-up board space,
// bottom-side X mirror, and 0/90/180/270-degree CW rotation).
struct ViewTransform {
	Vec2 baseCenter{0.f, 0.f};
	Vec2 viewCenter{0.f, 0.f};
	Vec2 canvasOrigin{0.f, 0.f};
	Vec2 canvasSize{1.f, 1.f};
	float baseScale = 1.f;
	float scale = 1.f; // screen pixels per mil
	int side = 0;      // 0 = Top, 1 = Bottom
	int rotation = 0;  // 0..3 (quarter turns CW)

	Vec2 BoardToScreen(Vec2 board) const;
	Vec2 ScreenToBoard(Vec2 screen) const;
	Vec2 ScreenDeltaToBoardDelta(Vec2 screenDelta) const;

	// Unit board-space direction corresponding to screen +X (right) or screen +Y (down).
	Vec2 ScreenAxisToBoardDir(bool horizontalScreen) const;

	static ViewTransform Fit(const Rect &bodyBounds, const std::vector<PinItem> &pins,
	                         Vec2 canvasOrigin, Vec2 canvasSize, int side, int rotation,
	                         float zoom = 1.f, Vec2 panBoard = {0.f, 0.f});

	// Computes updated zoom & panBoard so that `mouseScreen` stays anchored to the same board coordinate.
	static void ZoomAt(const ViewTransform &current, Vec2 mouseScreen, float targetZoom,
	                   float &inOutZoom, Vec2 &inOutPanBoard);
};

enum class AlignMode {
	Left,    // visual left on screen
	CenterH, // horizontal center on screen
	Right,   // visual right on screen
	Top,     // visual top on screen
	CenterV, // vertical center on screen
	Bottom,  // visual bottom on screen
};

enum class RespaceAxis {
	Auto,
	Horizontal,
	Vertical,
};

struct DragGuide {
	int axis = 0; // 0 = constant board X, 1 = constant board Y
	float coord = 0.f;
	bool isSymmetry = false;
};

struct DragSnapResult {
	Vec2 delta{0.f, 0.f}; // board-space delta from drag-start positions
	bool snappedX = false;
	bool snappedY = false;
	DragGuide guideX{};
	DragGuide guideY{};
};

struct GridParams {
	int rows = 2;
	int cols = 10;
	float pitchMils = 20.f;
	float paddingMils = 5.f;
	float padDiameterMils = 20.f; // full diameter in mils (stored as radius = padDiameterMils * 0.5f)
	int side = 0;                 // 0 = Top, 1 = Bottom
};

float RadiusToDiameterMm(float radiusMils);
float DiameterMmToRadiusMils(float diameterMm);

// Returns index of closest pin whose hit circle covers `mouseScreen`, or -1 if none.
int HitTestPin(const std::vector<PinItem> &pins, const ViewTransform &view, Vec2 mouseScreen, float minHitRadiusPx);

// Returns indices of all pins whose screen centers lie inside the rectangle spanned by cornerA..cornerB.
std::vector<size_t> PinsInScreenRect(const std::vector<PinItem> &pins, const ViewTransform &view,
                                     Vec2 cornerA, Vec2 cornerB);

// Solves drag displacement from drag-start pin positions with optional axis lock and nearest-target snapping.
// `startPins` must contain pin positions as they were at drag start; `movingMask` marks all pins moving together.
DragSnapResult SolveDragSnap(const std::vector<PinItem> &startPins, const std::vector<bool> &movingMask,
                             size_t anchorIndex, Vec2 rawDeltaBoard, Vec2 bodyCenter,
                             float snapDeltaMils, bool snapEnabled, bool snapVSym, bool snapHSym,
                             bool lockAxis);

// Aligns selected pins (>= 2) along a screen-space direction. Returns true if any pin moved.
bool AlignPins(std::vector<PinItem> &pins, const std::vector<size_t> &selectedIndices,
               AlignMode mode, int side, int rotation);

// Distributes selected pins (>= 3) evenly between the outermost two along the chosen/dominant axis.
bool DistributePins(std::vector<PinItem> &pins, const std::vector<size_t> &selectedIndices,
                    RespaceAxis axis = RespaceAxis::Auto);

// Respaces selected pins (>= 2) at `pitchMils` along the chosen/dominant axis, keeping all pins
// inside `bodyBounds` without crushing end pins against the edge. Returns true if any pin moved.
bool RespacePins(std::vector<PinItem> &pins, const std::vector<size_t> &selectedIndices,
                 const Rect &bodyBounds, float pitchMils, RespaceAxis axis = RespaceAxis::Auto);

// Snaps target pins to their nearest edge of `bodyBounds`, inset by `paddingMils` (clamped to half-size).
bool SnapPinsToEdges(std::vector<PinItem> &pins, const std::vector<size_t> &targetIndices,
                     const Rect &bodyBounds, float paddingMils);

// Generates a rows x cols pin grid centered in `bodyBounds`, ordered top-to-bottom and left-to-right
// as viewed from `params.side`. Returns nullptr on success or an error message on invalid parameters.
const char *GenerateGridPins(const Rect &bodyBounds, const GridParams &params,
                             const std::vector<std::string> &existingNumbers, bool replaceExisting,
                             std::vector<PinItem> &outPins);

// JEDEC BGA row label helpers (alphabet ABCDEFGHJKLMNPRTUVWY: skips I, O, Q, S, X, Z).
// 0 -> "A", 14 -> "R", 15 -> "T", 17 -> "V", 19 -> "Y", 20 -> "AA".
std::string JedecRowLabel(int row);
int ParseJedecRowLabel(const std::string &label); // returns -1 if invalid
bool ParseBgaBallName(const std::string &name, int &outRow, int &outCol);

struct BgaGridInfo {
	bool valid = false;
	int minRow = 0;         // 0-based JEDEC row index
	int maxRow = 0;         // inclusive
	int minCol = 1;         // 1-based column index
	int maxCol = 1;         // inclusive
	Vec2 origin{0.f, 0.f};  // board position of virtual (row=0, col=1)
	Vec2 rowStep{0.f, 0.f}; // board delta per +1 row
	Vec2 colStep{0.f, 0.f}; // board delta per +1 col
	float ballRadius = 10.f;
	std::vector<int> populatedRows; // sorted 0-based rows present
	std::vector<int> populatedCols; // sorted 1-based cols present

	int RowCount() const { return valid ? (maxRow + 1) : 0; }
	int ColCount() const { return valid ? maxCol : 0; }
};

struct BgaExtendParams {
	int targetRows = 0;               // desired total row count (e.g. 18 -> rows A..V)
	int targetCols = 0;               // desired total column count (e.g. 14 -> cols 1..14)
	int side = 0;                     // 0 = Top, 1 = Bottom (sets inferred step chirality for 1-row/1-col grids)
	bool preserveBlankPattern = true; // preserve existing blank col/row channels in newly added rows/cols
	bool recenterInBody = false;      // if true, shift entire extended grid to center on bodyBounds
};

struct BgaExtendResult {
	std::vector<PinItem> addedPins; // newly generated pins only; existing pins are preserved
	Vec2 existingShift{0.f, 0.f};   // delta to apply to existing pins (0 unless recenterInBody)
};

// Detects a JEDEC BGA/FBGA layout (row/column pitch vectors, origin, populated channels) from pins.
BgaGridInfo DetectBgaGrid(const std::vector<PinItem> &pins, int side = 0);

// Extends an existing BGA/FBGA grid to targetRows x targetCols, preserving all existing pins.
// Returns nullptr on success or an error message on invalid parameters.
const char *ExtendBgaGrid(const std::vector<PinItem> &existingPins, const Rect &bodyBounds,
                          const BgaExtendParams &params, BgaExtendResult &outResult);

struct JedecPresetResult {
	std::vector<PinItem> addedPins;
	std::vector<std::string> removedNumbers; // populated only when replaced == true
	Vec2 existingShift{0.f, 0.f};            // delta to apply to existing pins (only when !replaced && recenterInBody)
	bool replaced = false;
};

// Applies a JEDEC FBGA preset (e.g., GDDR6 FBGA-180, GDDR5 FBGA-170, DDR5 FBGA-102) to a component.
// - When replaceExisting is false and an existing JEDEC BGA grid is detected, preserves all existing
//   pins and adds any missing preset balls along the detected pitch and orientation.
// - Otherwise generates the full preset ballout centered in bodyBounds for `side`.
const char *ApplyJedecPreset(const std::vector<PinItem> &existingPins, const Rect &bodyBounds,
                             const AddComponent::FbgaPreset &preset, int side,
                             bool replaceExisting, bool recenterInBody,
                             JedecPresetResult &outResult);

} // namespace FineTune
