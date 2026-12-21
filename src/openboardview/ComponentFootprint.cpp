#include "platform.h" // Should be kept first
#include "ComponentFootprint.h"
#include "Board.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <utility>

namespace AddComponent {
namespace {
constexpr int kFirstQfnEdge[] = {0, 3, 2, 1};

bool EqualsIgnoreCase(const std::string &a, const std::string &b) {
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i) {
		if (std::tolower(static_cast<unsigned char>(a[i])) !=
		    std::tolower(static_cast<unsigned char>(b[i])))
			return false;
	}
	return true;
}
} // namespace

const std::array<FootprintPreset, 13> &PackagePresets() {
	static const std::array<FootprintPreset, 13> kPresets{{
		{"0201", PadLayout::Horizontal, 2, 20.f, 10.f, 0.f},
		{"0402", PadLayout::Horizontal, 2, 40.f, 20.f, 0.f},
		{"0603", PadLayout::Horizontal, 2, 60.f, 30.f, 0.f},
		{"0805", PadLayout::Horizontal, 2, 80.f, 50.f, 0.f},
		{"1206", PadLayout::Horizontal, 2, 120.f, 60.f, 0.f},
		{"1210", PadLayout::Horizontal, 2, 120.f, 100.f, 0.f},
		{"2010", PadLayout::Horizontal, 2, 200.f, 100.f, 0.f},
		{"2512", PadLayout::Horizontal, 2, 250.f, 120.f, 0.f},
		{"SOT-23", PadLayout::TwoRows, 3, 115.f, 52.f, 37.4f},
		{"SOT-23-5", PadLayout::TwoRows, 5, 115.f, 64.f, 37.4f},
		{"SOD-323", PadLayout::Horizontal, 2, 1.70f * kMilsPerMm, 1.25f * kMilsPerMm, 0.f},
		{"SOT-23-6", PadLayout::TwoRows, 6, 2.90f * kMilsPerMm, 1.60f * kMilsPerMm, 0.95f * kMilsPerMm},
		{"SOIC-8", PadLayout::TwoRows, 8, 4.90f * kMilsPerMm, 3.90f * kMilsPerMm, 1.27f * kMilsPerMm},
	}};
	return kPresets;
}

const FootprintPreset *FindPackagePreset(const char *name) {
	if (!name) return nullptr;
	const std::string target(name);
	for (const auto &preset : PackagePresets()) {
		if (EqualsIgnoreCase(preset.name, target)) return &preset;
	}
	return nullptr;
}

const std::array<QfnPreset, 10> &QfnPresets() {
	static const std::array<QfnPreset, 10> kPresets{{
		{"QFN-16 (3x3 mm)",      "Standard",            "16-pin QFN · 4 per side · 0.50 mm pitch · 3.0 x 3.0 mm · 1 EP",                         {{4, 4, 4, 4}},     0.50f, 3.0f, 3.0f, QfnExposedPadLayout::Single,            false},
		{"QFN-20 (3x3 mm)",      "Standard",            "20-pin QFN · 5 per side · 0.40 mm pitch · 3.0 x 3.0 mm · 1 EP",                         {{5, 5, 5, 5}},     0.40f, 3.0f, 3.0f, QfnExposedPadLayout::Single,            false},
		{"PQFN-20+2EP (4x4 mm)", "Dual power stage",    "20 perimeter pins (6/4/6/4) + 2 side-by-side EPs · 0.50 mm pitch · 4.0 x 4.0 mm",      {{6, 4, 6, 4}},     0.50f, 4.0f, 4.0f, QfnExposedPadLayout::TwoSideBySide,     false},
		{"QFN-24 (4x4 mm)",      "Standard",            "24-pin QFN · 6 per side · 0.50 mm pitch · 4.0 x 4.0 mm · 1 EP",                         {{6, 6, 6, 6}},     0.50f, 4.0f, 4.0f, QfnExposedPadLayout::Single,            false},
		{"QFN-26+3EP (4x4 mm)",  "Power stage / DrMOS", "26 perimeter pins (8/5/8/5) + 3 split EPs (1 left, 2 right) · 0.50 mm · 4.0 x 4.0 mm", {{8, 5, 8, 5}},     0.50f, 4.0f, 4.0f, QfnExposedPadLayout::ThreeLeftTwoRight, false},
		{"QFN-32 (5x5 mm)",      "Standard",            "32-pin QFN · 8 per side · 0.50 mm pitch · 5.0 x 5.0 mm · 1 EP",                         {{8, 8, 8, 8}},     0.50f, 5.0f, 5.0f, QfnExposedPadLayout::Single,            false},
		{"QFN-32+4EP (5x5 mm)",  "Quad EP",             "32 perimeter pins (8 per side) + 4 quadrant EPs (2x2) · 0.50 mm pitch · 5.0 x 5.0 mm", {{8, 8, 8, 8}},     0.50f, 5.0f, 5.0f, QfnExposedPadLayout::FourGrid,          false},
		{"QFN-40 (5x5 mm)",      "Standard",            "40-pin QFN · 10 per side · 0.40 mm pitch · 5.0 x 5.0 mm · 1 EP",                        {{10, 10, 10, 10}}, 0.40f, 5.0f, 5.0f, QfnExposedPadLayout::Single,            false},
		{"QFN-48 (6x6 mm)",      "Standard",            "48-pin QFN · 12 per side · 0.40 mm pitch · 6.0 x 6.0 mm · 1 EP",                        {{12, 12, 12, 12}}, 0.40f, 6.0f, 6.0f, QfnExposedPadLayout::Single,            false},
		{"QFN-64 (9x9 mm)",      "Standard",            "64-pin QFN · 16 per side · 0.50 mm pitch · 9.0 x 9.0 mm · 1 EP",                        {{16, 16, 16, 16}}, 0.50f, 9.0f, 9.0f, QfnExposedPadLayout::Single,            false},
	}};
	return kPresets;
}

const QfnPreset *FindQfnPreset(const char *name) {
	if (!name || !name[0]) return nullptr;
	const std::string target(name);
	for (const auto &preset : QfnPresets()) {
		if (EqualsIgnoreCase(preset.name, target) || EqualsIgnoreCase(preset.category, target))
			return &preset;
	}
	std::string lowerTarget = target;
	for (char &c : lowerTarget) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	for (const auto &preset : QfnPresets()) {
		std::string lowerName(preset.name);
		for (char &c : lowerName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		std::string lowerCat(preset.category);
		for (char &c : lowerCat) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		if (lowerName.find(lowerTarget) != std::string::npos ||
		    lowerCat.find(lowerTarget) != std::string::npos)
			return &preset;
	}
	return nullptr;
}

void ApplyQfnPreset(ComponentDraft &draft, const QfnPreset &preset) {
	draft.layout = PadLayout::FourSides;
	draft.qfnSideCounts = preset.sideCounts;
	draft.pinCount = preset.sideCounts[0] + preset.sideCounts[1] + preset.sideCounts[2] + preset.sideCounts[3];
	const bool equalSides = preset.sideCounts[0] == preset.sideCounts[1] &&
	                        preset.sideCounts[1] == preset.sideCounts[2] &&
	                        preset.sideCounts[2] == preset.sideCounts[3];
	draft.qfnOverrideSides = !equalSides;
	draft.pitch = preset.pitchMm * kMilsPerMm;
	draft.qfnManualSize = true;
	draft.body.w = preset.bodyWidthMm * kMilsPerMm;
	draft.body.h = preset.bodyHeightMm * kMilsPerMm;
	draft.firstPosition = 0;
	draft.firstLabel = "1";
	draft.qfnExposedPadLayout = preset.exposedPadLayout;
	draft.qfnExposedPad = preset.exposedPadLayout != QfnExposedPadLayout::None;
	draft.qfnExposedPadRows = 2;
	draft.qfnExposedPadCols = 2;
	draft.qfnExposedPadContinueNumbering = preset.continueNumbering;
	draft.qfnExposedPadLabel = "EP";
}

QfnExposedPadLayout EffectiveQfnExposedPadLayout(const ComponentDraft &draft) {
	if (draft.qfnExposedPadLayout != QfnExposedPadLayout::None)
		return draft.qfnExposedPadLayout;
	return draft.qfnExposedPad ? QfnExposedPadLayout::Single : QfnExposedPadLayout::None;
}

int QfnExposedPadCount(const ComponentDraft &draft) {
	switch (EffectiveQfnExposedPadLayout(draft)) {
		case QfnExposedPadLayout::None: return 0;
		case QfnExposedPadLayout::Single: return 1;
		case QfnExposedPadLayout::TwoSideBySide:
		case QfnExposedPadLayout::TwoStacked: return 2;
		case QfnExposedPadLayout::ThreeLeftTwoRight:
		case QfnExposedPadLayout::ThreeTwoLeftRight:
		case QfnExposedPadLayout::ThreeTopTwoBottom:
		case QfnExposedPadLayout::ThreeTwoTopBottom: return 3;
		case QfnExposedPadLayout::FourGrid: return 4;
		case QfnExposedPadLayout::CustomGrid:
			if (draft.qfnExposedPadRows < 1 || draft.qfnExposedPadRows > kMaxQfnExposedGrid ||
			    draft.qfnExposedPadCols < 1 || draft.qfnExposedPadCols > kMaxQfnExposedGrid)
				return 0;
			return draft.qfnExposedPadRows * draft.qfnExposedPadCols;
	}
	return 0;
}

const std::array<FbgaPreset, 13> &FbgaPresets() {
	static const std::array<FbgaPreset, 13> kPresets{{
		{"FBGA-24 (4x6)",    "SPI Flash",      "24-ball SPI flash · 1.00 mm pitch · 8.0 x 6.0 mm (A-D)",                 4,  6, 1.00f, 1.00f, 0.40f,  8.0f,  6.0f, 0, 0, 0, 0},
		{"FBGA-60 (10x9)",   "DDR2 x8",        "60-ball DDR2 x8 · 0.80 mm pitch · cols 4-6 blank · 8.0 x 10.0 mm (A-K)", 10, 9, 0.80f, 0.80f, 0.45f,  8.0f, 10.0f, 4, 6, 0, 0},
		{"FBGA-64 (8x8)",    "Fine-pitch",     "64-ball fine-pitch · 0.50 mm pitch · 5.0 x 5.0 mm (A-H)",                8,  8, 0.50f, 0.50f, 0.28f,  5.0f,  5.0f, 0, 0, 0, 0},
		{"FBGA-78 (13x9)",   "DDR3/DDR4 x8",   "78-ball DDR3/DDR4 x8 · 0.80 mm pitch · cols 4-6 blank · 9.0 x 10.6 mm (A-N)",  13, 9, 0.80f, 0.80f, 0.45f,  9.0f, 10.6f, 4, 6, 0, 0},
		{"FBGA-84 (14x9)",   "DDR2 x16",       "84-ball DDR2 x16 · 0.80 mm pitch · cols 4-6 blank · 8.0 x 12.5 mm (A-P)",      14, 9, 0.80f, 0.80f, 0.45f,  8.0f, 12.5f, 4, 6, 0, 0},
		{"FBGA-96 (16x9)",   "DDR3/DDR4 x16",  "96-ball DDR3/DDR4 x16 · 0.80 mm pitch · cols 4-6 blank · 9.0 x 13.5 mm (A-T)", 16, 9, 0.80f, 0.80f, 0.45f,  9.0f, 13.5f, 4, 6, 0, 0},
		{"FBGA-100 (10x10)", "Fine-pitch",     "100-ball fine-pitch · 0.50 mm pitch · 6.0 x 6.0 mm (A-K)",               10, 10, 0.50f, 0.50f, 0.28f,  6.0f,  6.0f, 0, 0, 0, 0},
		{"FBGA-102 (17x9)",  "DDR5 x16",       "102-ball DDR5 x16 · 0.80 mm pitch · cols 4-6 blank · 9.0 x 14.0 mm (A-U)",     17, 9, 0.80f, 0.80f, 0.45f,  9.0f, 14.0f, 4, 6, 0, 0},
		{"FBGA-144 (12x12)", "Fine-pitch",     "144-ball fine-pitch · 0.50 mm pitch · 7.0 x 7.0 mm (A-M)",               12, 12, 0.50f, 0.50f, 0.28f,  7.0f,  7.0f, 0, 0, 0, 0},
		{"FBGA-170 (17x14)", "GDDR5",          "170-ball GDDR5 · 0.80 mm pitch · cols 6-9 blank · 12.0 x 14.0 mm (A-U)", 17, 14, 0.80f, 0.80f, 0.45f, 12.0f, 14.0f, 6, 9, 0, 0},
		{"FBGA-180 (18x14)", "GDDR6 / GDDR6X", "180-ball GDDR6/GDDR6X · 0.75 mm pitch · cols 6-9 blank · 12.0 x 14.0 mm (A-V)", 18, 14, 0.75f, 0.75f, 0.45f, 12.0f, 14.0f, 6, 9, 0, 0},
		{"FBGA-190 (19x14)", "GDDR5X",         "190-ball GDDR5X · 0.65 mm pitch · cols 6-9 blank · 10.0 x 14.0 mm (A-W)", 19, 14, 0.65f, 0.65f, 0.40f, 10.0f, 14.0f, 6, 9, 0, 0},
		{"FBGA-256 (16x16)", "Standard BGA",   "256-ball standard BGA · 0.80 mm pitch · 14.0 x 14.0 mm (A-T)",           16, 16, 0.80f, 0.80f, 0.45f, 14.0f, 14.0f, 0, 0, 0, 0},
	}};
	return kPresets;
}

const FbgaPreset *FindFbgaPreset(const char *name) {
	if (!name || !name[0]) return nullptr;
	const std::string target(name);
	for (const auto &preset : FbgaPresets()) {
		if (EqualsIgnoreCase(preset.name, target) || EqualsIgnoreCase(preset.standard, target))
			return &preset;
	}
	// Also allow short standard queries like "GDDR6" or "GDDR6X" matching "GDDR6 / GDDR6X".
	std::string lowerTarget = target;
	for (char &c : lowerTarget) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	for (const auto &preset : FbgaPresets()) {
		std::string lowerStd(preset.standard);
		for (char &c : lowerStd) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		if (lowerStd.find(lowerTarget) != std::string::npos) return &preset;
	}
	return nullptr;
}

void ApplyFbgaPreset(ComponentDraft &draft, const FbgaPreset &preset) {
	draft.layout = PadLayout::BallGrid;
	draft.rows = preset.rows;
	draft.cols = preset.cols;
	draft.ballPitchMm = preset.pitchXMm;
	draft.ballPitchYMm = preset.pitchYMm;
	draft.bgaSplitPitch = std::abs(preset.pitchXMm - preset.pitchYMm) > 1e-4f;
	draft.ballDiameterMm = preset.ballDiameterMm;
	draft.explicitBgaSize = true;
	draft.bgaWidthMm = preset.bodyWidthMm;
	draft.bgaHeightMm = preset.bodyHeightMm;
	draft.ballMarginMm = std::max(preset.ballDiameterMm, 0.5f);
	draft.bgaBlankCols = preset.blankColStart > 0 && preset.blankColEnd >= preset.blankColStart;
	draft.bgaBlankColStart = draft.bgaBlankCols ? preset.blankColStart : 4;
	draft.bgaBlankColEnd = draft.bgaBlankCols ? preset.blankColEnd : 6;
	draft.bgaBlankRows = preset.blankRowStart > 0 && preset.blankRowEnd >= preset.blankRowStart;
	draft.bgaBlankRowStart = draft.bgaBlankRows ? preset.blankRowStart : 4;
	draft.bgaBlankRowEnd = draft.bgaBlankRows ? preset.blankRowEnd : 6;
	draft.bgaOmittedBalls.clear();
	draft.firstPosition = 0;
}

void StartFbga(ComponentDraft &draft) {
	ApplyFbgaPreset(draft, FbgaPresets()[2]); // FBGA-64 (8x8, 0.5 mm fine pitch)
}

bool IsBallPopulated(const ComponentDraft &draft, int row, int col) {
	if (draft.bgaBlankCols && (col + 1) >= draft.bgaBlankColStart && (col + 1) <= draft.bgaBlankColEnd)
		return false;
	if (draft.bgaBlankRows && (row + 1) >= draft.bgaBlankRowStart && (row + 1) <= draft.bgaBlankRowEnd)
		return false;
	if (draft.bgaOmittedBalls.count({row, col}) > 0)
		return false;
	return true;
}

void ApplyPackagePreset(ComponentDraft &draft, const FootprintPreset &preset) {
	draft.layout = preset.layout;
	draft.pinCount = preset.count;
	draft.body.w = preset.width;
	draft.body.h = preset.height;
	draft.pitch = preset.pitch;
	draft.rowSpacing = 0.f;
	draft.firstPosition = preset.layout == PadLayout::TwoRows ? 3 : 0;
}

void StartQfn(ComponentDraft &draft) {
	draft.layout = PadLayout::FourSides;
	draft.pinCount = 16;
	draft.pitch = 0.5f * kMilsPerMm;
	draft.body.w = draft.body.h = 3.f * kMilsPerMm;
	draft.firstPosition = 0;
	draft.firstLabel = "1";
	draft.qfnOverrideSides = draft.qfnManualSize = draft.qfnExposedPad = false;
	draft.qfnExposedPadLayout = QfnExposedPadLayout::None;
	draft.qfnExposedPadRows = 2;
	draft.qfnExposedPadCols = 2;
	draft.qfnExposedPadContinueNumbering = false;
	draft.qfnExposedPadLabel = "EP";
}

std::array<int, 4> DefaultQfnSideCounts(int count, int firstPosition) {
	std::array<int, 4> counts{};
	if (count <= 0) return counts;
	const int corner = (firstPosition >= 0 && firstPosition < 4) ? firstPosition : 0;
	counts.fill(count / 4);
	const int extraEdges[] = {0, 2, 1}; // Favor matching counts on opposite edges.
	for (int i = 0; i < count % 4; ++i)
		++counts[(kFirstQfnEdge[corner] + extraEdges[i]) % 4];
	return counts;
}

std::string BallRowLabel(int row) {
	if (row < 0) return {};
	const char letters[] = "ABCDEFGHJKLMNPRTUVWY";
	const int count = sizeof(letters) - 1;
	std::string result;
	for (int index = row + 1; index > 0; index = (index - 1) / count)
		result.insert(result.begin(), letters[(index - 1) % count]);
	return result;
}

std::string TrimRefdes(const std::string &text) {
	const auto first = text.find_first_not_of(" \t\r\n");
	if (first == std::string::npos) return {};
	return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

bool ValidIdentifier(const std::string &text) {
	return text.find(':') == std::string::npos && std::none_of(text.begin(), text.end(),
	    [](unsigned char c) { return c < 32 || c == 127; });
}

bool ValidLength(float length, float minimum) {
	return std::isfinite(length) && length >= minimum && length <= 100000.f;
}

const char *BuildComponentFootprint(const ComponentDraft &draft, ComponentFootprint &footprint) {
	footprint.body = draft.body;
	footprint.body.name = TrimRefdes(draft.body.name);
	footprint.pads.clear();

	const bool singleRow = draft.layout == PadLayout::Horizontal || draft.layout == PadLayout::Vertical;
	const int maxFirstPos = singleRow ? 1 : 3;
	if (draft.firstPosition < 0 || draft.firstPosition > maxFirstPos)
		return "Choose a valid first pad position.";

	// Build in the view of the chosen side, then convert to board coordinates.
	const float side = draft.body.side == kBoardSideBottom ? -1.f : 1.f;
	auto addPad = [&](const std::string &label, float x, float y, float radius) {
		BoardState::UserComponentPin pad;
		pad.comp_name = footprint.body.name;
		pad.number = label;
		pad.x = x * side;
		pad.y = -y;
		pad.diameter = radius; // The board model stores a radius in this field.
		footprint.pads.push_back(std::move(pad));
	};
	const bool startsRight = draft.firstPosition == 1 || draft.firstPosition == 2;
	const bool startsBottom = draft.firstPosition >= 2;

	if (draft.layout == PadLayout::BallGrid) {
		if (draft.rows < 1 || draft.cols < 1 || draft.rows > kMaxPads || draft.cols > kMaxPads ||
		    draft.rows * draft.cols > kMaxBalls)
			return "Use 1–256 rows and columns, with at most 4,096 balls.";
		const float pitchX = draft.ballPitchMm * kMilsPerMm;
		const float pitchY = (draft.bgaSplitPitch ? draft.ballPitchYMm : draft.ballPitchMm) * kMilsPerMm;
		const float diameter = draft.ballDiameterMm * kMilsPerMm;
		if (!ValidLength(pitchX) || !ValidLength(pitchY) || !ValidLength(diameter) ||
		    diameter > std::min(pitchX, pitchY))
			return "Enter a positive ball diameter no larger than the pitch.";
		if (draft.bgaBlankCols && (draft.bgaBlankColStart < 1 || draft.bgaBlankColEnd > draft.cols ||
		    draft.bgaBlankColStart > draft.bgaBlankColEnd))
			return "Enter a valid blank column range within the grid.";
		if (draft.bgaBlankRows && (draft.bgaBlankRowStart < 1 || draft.bgaBlankRowEnd > draft.rows ||
		    draft.bgaBlankRowStart > draft.bgaBlankRowEnd))
			return "Enter a valid blank row range within the grid.";
		const float halfGridWidth = (draft.cols - 1) * pitchX * 0.5f;
		const float halfGridHeight = (draft.rows - 1) * pitchY * 0.5f;
		if (draft.explicitBgaSize) {
			footprint.body.w = draft.bgaWidthMm * kMilsPerMm;
			footprint.body.h = draft.bgaHeightMm * kMilsPerMm;
			if (!ValidLength(footprint.body.w) || !ValidLength(footprint.body.h))
				return "Enter a valid package width and height in mm.";
			const float minWidth = 2.f * halfGridWidth + diameter;
			const float minHeight = 2.f * halfGridHeight + diameter;
			const float tolW = std::max(0.001f, footprint.body.w * 1e-5f);
			const float tolH = std::max(0.001f, footprint.body.h * 1e-5f);
			if (footprint.body.w + tolW < minWidth || footprint.body.h + tolH < minHeight)
				return "Increase the package width or height so all balls fit.";
		} else {
			const float margin = draft.ballMarginMm * kMilsPerMm;
			if (!ValidLength(margin, diameter * 0.5f))
				return "Edge margin must be at least half the ball diameter.";
			footprint.body.w = 2.f * (halfGridWidth + margin);
			footprint.body.h = 2.f * (halfGridHeight + margin);
		}
		if (!ValidLength(footprint.body.w) || !ValidLength(footprint.body.h))
			return "Reduce the pitch or edge margin to fit the footprint.";
		footprint.pads.reserve(static_cast<size_t>(draft.rows) * static_cast<size_t>(draft.cols));
		for (int row = 0; row < draft.rows; ++row) {
			const std::string rowLabel = BallRowLabel(row);
			const float y = row * pitchY - halfGridHeight;
			for (int col = 0; col < draft.cols; ++col) {
				if (!IsBallPopulated(draft, row, col)) continue;
				const float x = col * pitchX - halfGridWidth;
				addPad(rowLabel + std::to_string(col + 1), startsRight ? -x : x, startsBottom ? -y : y,
				    diameter * 0.5f);
			}
		}
		if (footprint.pads.empty())
			return "At least one ball must remain populated.";
		return nullptr;
	}

	const int count = draft.pinCount;
	const bool qfn = draft.layout == PadLayout::FourSides;
	if (count < 1 || count > kMaxPads) return "Use 1–256 pads.";
	if (draft.layout == PadLayout::TwoRows && count < 2) return "Two rows need at least two pads.";
	if (draft.layout == PadLayout::TwoRows && draft.rowSpacing != 0.f && !ValidLength(draft.rowSpacing))
		return "Enter a valid row spacing or use zero to fit the pads inside the body.";
	if (qfn && count < 4) return "Use at least four perimeter pins for a QFN.";
	const bool fitPitch = singleRow && draft.pitch == 0.f;
	if (count > 1 && !fitPitch && !ValidLength(draft.pitch)) return "Enter a positive pad pitch.";

	std::array<int, 4> qfnCounts{};
	if (qfn) {
		qfnCounts = draft.qfnOverrideSides ? draft.qfnSideCounts : DefaultQfnSideCounts(count, draft.firstPosition);
		if (std::any_of(qfnCounts.begin(), qfnCounts.end(), [](int n) { return n < 0 || n > kMaxPads; }) ||
		    std::accumulate(qfnCounts.begin(), qfnCounts.end(), 0) != count)
			return "The side counts must add up to the perimeter pin count.";
		if (!draft.qfnManualSize) {
			// Keep a pitch of clearance between the end of a row and the adjacent edge.
			const float minBody = 3.f * kMilsPerMm;
			footprint.body.w = std::max(minBody, (std::max(qfnCounts[1], qfnCounts[3]) + 1) * draft.pitch);
			footprint.body.h = std::max(minBody, (std::max(qfnCounts[0], qfnCounts[2]) + 1) * draft.pitch);
		}
	}
	if (!ValidLength(footprint.body.w) || !ValidLength(footprint.body.h)) return "Enter a valid body width and height.";

	const std::string firstLabel = TrimRefdes(draft.firstLabel);
	if (firstLabel.empty() || !ValidIdentifier(firstLabel)) return "Enter a first pad label without colons or control characters.";
	const size_t digits = firstLabel.find_last_not_of("0123456789") + 1;
	const size_t digitCount = firstLabel.size() - digits;
	if (count > 1 && (digitCount == 0 || digitCount > 9)) return "End the first pad label with 1–9 digits, such as 1 or P1.";
	const std::string padPrefix = firstLabel.substr(0, digits);
	const unsigned long startNumber = std::strtoul(firstLabel.c_str() + digits, nullptr, 10);
	auto label = [&](int index) {
		if (index == 0) return firstLabel;
		const std::string number = std::to_string(startNumber + static_cast<unsigned long>(index));
		return padPrefix + std::string(digitCount > number.size() ? digitCount - number.size() : 0, '0') + number;
	};

	const float halfWidth = footprint.body.w * 0.5f;
	const float halfHeight = footprint.body.h * 0.5f;
	float radius = std::min(footprint.body.w, footprint.body.h) * 0.15f;
	float pitch = draft.pitch;
	if (count > 1) {
		if (fitPitch) {
			const float length = draft.layout == PadLayout::Horizontal ? footprint.body.w : footprint.body.h;
			radius = std::min(radius, length * 0.35f / (count - 1 + 0.70f));
			pitch = (length - 2.f * radius) / (count - 1);
		} else {
			radius = std::min(radius, pitch * 0.35f);
		}
	}
	const QfnExposedPadLayout exposedLayout = qfn ? EffectiveQfnExposedPadLayout(draft) : QfnExposedPadLayout::None;
	if (exposedLayout == QfnExposedPadLayout::CustomGrid &&
	    (draft.qfnExposedPadRows < 1 || draft.qfnExposedPadRows > kMaxQfnExposedGrid ||
	     draft.qfnExposedPadCols < 1 || draft.qfnExposedPadCols > kMaxQfnExposedGrid))
		return "Use 1–8 exposed pad rows and columns.";
	const int exposedCount = qfn ? QfnExposedPadCount(draft) : 0;
	footprint.pads.reserve(static_cast<size_t>(count) + static_cast<size_t>(exposedCount));

	switch (draft.layout) {
		case PadLayout::Horizontal:
		case PadLayout::Vertical: {
			const float direction = draft.firstPosition == 0 ? 1.f : -1.f;
			const bool horizontal = draft.layout == PadLayout::Horizontal;
			for (int index = 0; index < count; ++index) {
				const float offset = count == 1 ? 0.f : (index - (count - 1) * 0.5f) * pitch * direction;
				addPad(label(index), horizontal ? offset : 0.f, horizontal ? 0.f : offset, radius);
			}
			break;
		}
		case PadLayout::TwoRows: {
			const int firstRowCount = (count + 1) / 2;
			const float halfSpacing = draft.rowSpacing == 0.f ? halfHeight - radius : draft.rowSpacing * 0.5f;
			for (int row = 0, index = 0; row < 2; ++row) {
				const int rowCount = row == 0 ? firstRowCount : count - firstRowCount;
				const float direction = (startsRight == (row == 0)) ? -1.f : 1.f;
				const float y = (startsBottom == (row == 0)) ? halfSpacing : -halfSpacing;
				for (int col = 0; col < rowCount; ++col, ++index)
					addPad(label(index), (col - (rowCount - 1) * 0.5f) * draft.pitch * direction, y, radius);
			}
			break;
		}
		case PadLayout::FourSides: {
			// Number counterclockwise as viewed from the component's side.
			for (int offset = 0, index = 0; offset < 4; ++offset) {
				const int edge = (kFirstQfnEdge[draft.firstPosition] + offset) % 4;
				const int edgeCount = qfnCounts[edge];
				if (edgeCount == 0) continue;
				const bool vertical = edge % 2 == 0;
				const float span = (edgeCount - 1) * draft.pitch;
				if (span + 2.f * radius > (vertical ? footprint.body.h : footprint.body.w))
					return "Increase the body size or reduce the pitch so the pads fit.";
				for (int pin = 0; pin < edgeCount; ++pin, ++index) {
					const float position = pin * draft.pitch - span * 0.5f;
					switch (edge) {
						case 0: addPad(label(index), -halfWidth + radius, position, radius); break;
						case 1: addPad(label(index), position, halfHeight - radius, radius); break;
						case 2: addPad(label(index), halfWidth - radius, -position, radius); break;
						case 3: addPad(label(index), -position, -halfHeight + radius, radius); break;
					}
				}
			}
			if (exposedLayout != QfnExposedPadLayout::None) {
				std::vector<std::string> exposedLabels;
				exposedLabels.reserve(static_cast<size_t>(exposedCount));
				if (draft.qfnExposedPadContinueNumbering) {
					for (int i = 0; i < exposedCount; ++i)
						exposedLabels.push_back(label(count + i));
				} else {
					const auto exposedBase = TrimRefdes(draft.qfnExposedPadLabel);
					if (exposedBase.empty() || !ValidIdentifier(exposedBase))
						return "Enter an exposed pad label without colons or control characters.";
					if (exposedCount == 1) {
						exposedLabels.push_back(exposedBase);
					} else {
						const size_t epDigits = exposedBase.find_last_not_of("0123456789") + 1;
						const size_t epDigitCount = exposedBase.size() - epDigits;
						if (epDigitCount > 9)
							return "End the exposed pad label with at most 9 digits, such as EP, EP1, or 27.";
						if (epDigitCount == 0) {
							for (int i = 0; i < exposedCount; ++i)
								exposedLabels.push_back(exposedBase + std::to_string(i + 1));
						} else {
							const std::string epPrefix = exposedBase.substr(0, epDigits);
							const unsigned long epStart = std::strtoul(exposedBase.c_str() + epDigits, nullptr, 10);
							for (int i = 0; i < exposedCount; ++i) {
								if (i == 0) {
									exposedLabels.push_back(exposedBase);
								} else {
									const std::string num = std::to_string(epStart + static_cast<unsigned long>(i));
									exposedLabels.push_back(epPrefix + std::string(epDigitCount > num.size() ? epDigitCount - num.size() : 0, '0') + num);
								}
							}
						}
					}
				}
				for (const auto &exposedLabel : exposedLabels) {
					if (std::any_of(footprint.pads.begin(), footprint.pads.end(), [&](const BoardState::UserComponentPin &pad) {
						    return EqualsIgnoreCase(pad.number, exposedLabel);
					    }))
						return "The exposed pad label must differ from the perimeter pin labels.";
				}

				// Keep clearance from the inner rim of perimeter pads (at halfExtent - 2*radius).
				// Since radius <= 0.30*minHalf, halfExtent - 2.2*radius is always >= 0.34*halfExtent > 0.
				const float minHalf = std::min(halfWidth, halfHeight);
				if (exposedLayout == QfnExposedPadLayout::Single) {
					const float exposedRadius = std::min(minHalf * 0.5f, minHalf - 2.2f * radius);
					addPad(exposedLabels[0], 0.f, 0.f, exposedRadius);
				} else {
					struct ExposedCell {
						float x0, y0, x1, y1; // Normalized in [-1, 1] x [-1, 1] inside the inner box.
					};
					std::vector<ExposedCell> cells;
					cells.reserve(static_cast<size_t>(exposedCount));
					switch (exposedLayout) {
						case QfnExposedPadLayout::TwoSideBySide:
							cells = {{-1.f, -1.f, 0.f, 1.f}, {0.f, -1.f, 1.f, 1.f}};
							break;
						case QfnExposedPadLayout::TwoStacked:
							cells = {{-1.f, -1.f, 1.f, 0.f}, {-1.f, 0.f, 1.f, 1.f}};
							break;
						case QfnExposedPadLayout::ThreeLeftTwoRight:
							cells = {{-1.f, -1.f, 0.f, 1.f}, {0.f, -1.f, 1.f, 0.f}, {0.f, 0.f, 1.f, 1.f}};
							break;
						case QfnExposedPadLayout::ThreeTwoLeftRight:
							cells = {{-1.f, -1.f, 0.f, 0.f}, {-1.f, 0.f, 0.f, 1.f}, {0.f, -1.f, 1.f, 1.f}};
							break;
						case QfnExposedPadLayout::ThreeTopTwoBottom:
							cells = {{-1.f, -1.f, 1.f, 0.f}, {-1.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 1.f, 1.f}};
							break;
						case QfnExposedPadLayout::ThreeTwoTopBottom:
							cells = {{-1.f, -1.f, 0.f, 0.f}, {0.f, -1.f, 1.f, 0.f}, {-1.f, 0.f, 1.f, 1.f}};
							break;
						case QfnExposedPadLayout::FourGrid:
							cells = {{-1.f, -1.f, 0.f, 0.f}, {0.f, -1.f, 1.f, 0.f},
							         {-1.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 1.f, 1.f}};
							break;
						case QfnExposedPadLayout::CustomGrid:
							for (int r = 0; r < draft.qfnExposedPadRows; ++r) {
								const float y0 = -1.f + 2.f * static_cast<float>(r) / static_cast<float>(draft.qfnExposedPadRows);
								const float y1 = -1.f + 2.f * static_cast<float>(r + 1) / static_cast<float>(draft.qfnExposedPadRows);
								for (int c = 0; c < draft.qfnExposedPadCols; ++c) {
									const float x0 = -1.f + 2.f * static_cast<float>(c) / static_cast<float>(draft.qfnExposedPadCols);
									const float x1 = -1.f + 2.f * static_cast<float>(c + 1) / static_cast<float>(draft.qfnExposedPadCols);
									cells.push_back({x0, y0, x1, y1});
								}
							}
							break;
						case QfnExposedPadLayout::None:
						case QfnExposedPadLayout::Single:
							break;
					}
					const float boxHalfW = (halfWidth - 2.2f * radius) * 0.88f;
					const float boxHalfH = (halfHeight - 2.2f * radius) * 0.88f;
					const float maxSingleRadius = std::min(minHalf * 0.5f, minHalf - 2.2f * radius);
					for (size_t i = 0; i < cells.size(); ++i) {
						const auto &cell = cells[i];
						const float cx = (cell.x0 + cell.x1) * 0.5f * boxHalfW;
						const float cy = (cell.y0 + cell.y1) * 0.5f * boxHalfH;
						const float cellW = (cell.x1 - cell.x0) * boxHalfW;
						const float cellH = (cell.y1 - cell.y0) * boxHalfH;
						float padRadius = 0.43f * std::min(cellW, cellH);
						if (cells.size() == 1) padRadius = std::min(padRadius, maxSingleRadius);
						addPad(exposedLabels[i], cx, cy, padRadius);
					}
				}
			}
			break;
		}
		case PadLayout::BallGrid: break;
	}
	return nullptr;
}

} // namespace AddComponent
