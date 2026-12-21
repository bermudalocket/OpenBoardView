#pragma once

#include "BoardState.h"

#include <array>
#include <cstddef>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace AddComponent {

enum class PadLayout { Horizontal, Vertical, TwoRows, FourSides, BallGrid };

enum class QfnExposedPadLayout {
	None,
	Single,
	TwoSideBySide,
	TwoStacked,
	ThreeLeftTwoRight,
	ThreeTwoLeftRight,
	ThreeTopTwoBottom,
	ThreeTwoTopBottom,
	FourGrid,
	CustomGrid,
};

struct ComponentDraft {
	BoardState::UserComponent body;
	PadLayout layout = PadLayout::Horizontal;
	int pinCount = 2;
	int rows = 4, cols = 4;
	float pitch = 50.f;
	float rowSpacing = 0.f; // Zero places two rows on the package edges.
	std::array<int, 4> qfnSideCounts{{4, 4, 4, 4}}; // Left, bottom, right, top as viewed from the component side.
	bool qfnOverrideSides = false;
	bool qfnManualSize = false;
	bool qfnExposedPad = false; // Legacy toggle; true with layout==None implies Single.
	QfnExposedPadLayout qfnExposedPadLayout = QfnExposedPadLayout::None;
	int qfnExposedPadRows = 2, qfnExposedPadCols = 2; // 1..kMaxQfnExposedGrid when layout == CustomGrid.
	bool qfnExposedPadContinueNumbering = false;      // Number exposed pads sequentially after perimeter pins.
	std::string qfnExposedPadLabel = "EP";
	float ballPitchMm = 0.508f, ballPitchYMm = 0.508f, ballDiameterMm = 0.254f, ballMarginMm = 0.508f;
	bool bgaSplitPitch = false;
	bool explicitBgaSize = false;
	float bgaWidthMm = 2.54f, bgaHeightMm = 2.54f;
	bool bgaBlankCols = false;
	int bgaBlankColStart = 4, bgaBlankColEnd = 6; // 1-based inclusive column range to depopulate.
	bool bgaBlankRows = false;
	int bgaBlankRowStart = 4, bgaBlankRowEnd = 6; // 1-based inclusive row range to depopulate.
	std::set<std::pair<int, int>> bgaOmittedBalls; // 0-based (row, col) manually omitted balls.
	int firstPosition = 0;
	std::string firstLabel = "1";
};

struct ComponentFootprint {
	BoardState::UserComponent body;
	std::vector<BoardState::UserComponentPin> pads;
};

struct FootprintPreset {
	const char *name;
	PadLayout layout;
	int count;
	float width, height, pitch;
};

struct FbgaPreset {
	const char *name;
	const char *standard;
	const char *description;
	int rows, cols;
	float pitchXMm, pitchYMm;
	float ballDiameterMm;
	float bodyWidthMm, bodyHeightMm;
	int blankColStart, blankColEnd; // 0 = none; otherwise 1-based inclusive range.
	int blankRowStart, blankRowEnd; // 0 = none; otherwise 1-based inclusive range.
};

struct QfnPreset {
	const char *name;
	const char *category;
	const char *description;
	std::array<int, 4> sideCounts; // Left, bottom, right, top as viewed from the component side.
	float pitchMm;
	float bodyWidthMm, bodyHeightMm;
	QfnExposedPadLayout exposedPadLayout;
	bool continueNumbering;
};

constexpr int kMaxPads = 256;
constexpr int kMaxBalls = 4096;
constexpr int kMaxQfnExposedGrid = 8;
constexpr float kMilsPerMm = 1.f / 0.0254f;

const std::array<FootprintPreset, 13> &PackagePresets();
const FootprintPreset *FindPackagePreset(const char *name);

const std::array<QfnPreset, 10> &QfnPresets();
const QfnPreset *FindQfnPreset(const char *name);
void ApplyQfnPreset(ComponentDraft &draft, const QfnPreset &preset);
QfnExposedPadLayout EffectiveQfnExposedPadLayout(const ComponentDraft &draft);
int QfnExposedPadCount(const ComponentDraft &draft);

const std::array<FbgaPreset, 13> &FbgaPresets();
const FbgaPreset *FindFbgaPreset(const char *name);
void ApplyFbgaPreset(ComponentDraft &draft, const FbgaPreset &preset);
void StartFbga(ComponentDraft &draft);
bool IsBallPopulated(const ComponentDraft &draft, int row, int col);

void ApplyPackagePreset(ComponentDraft &draft, const FootprintPreset &preset);
void StartQfn(ComponentDraft &draft);
std::array<int, 4> DefaultQfnSideCounts(int count, int firstPosition);
std::string BallRowLabel(int row);
std::string TrimRefdes(const std::string &text);
bool ValidIdentifier(const std::string &text);
bool ValidLength(float length, float minimum = 0.1f);
const char *BuildComponentFootprint(const ComponentDraft &draft, ComponentFootprint &footprint);

} // namespace AddComponent
