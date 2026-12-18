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
		const float pitch = draft.ballPitchMm * kMilsPerMm;
		const float diameter = draft.ballDiameterMm * kMilsPerMm;
		if (!ValidLength(pitch) || !ValidLength(diameter) || diameter > pitch)
			return "Enter a positive ball diameter no larger than the pitch.";
		const float halfGridWidth = (draft.cols - 1) * pitch * 0.5f;
		const float halfGridHeight = (draft.rows - 1) * pitch * 0.5f;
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
			const float y = row * pitch - halfGridHeight;
			for (int col = 0; col < draft.cols; ++col) {
				const float x = col * pitch - halfGridWidth;
				addPad(rowLabel + std::to_string(col + 1), startsRight ? -x : x, startsBottom ? -y : y,
				    diameter * 0.5f);
			}
		}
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
	footprint.pads.reserve(static_cast<size_t>(count) + (qfn && draft.qfnExposedPad ? 1u : 0u));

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
			if (draft.qfnExposedPad) {
				const auto exposedLabel = TrimRefdes(draft.qfnExposedPadLabel);
				if (exposedLabel.empty() || !ValidIdentifier(exposedLabel))
					return "Enter an exposed pad label without colons or control characters.";
				if (std::any_of(footprint.pads.begin(), footprint.pads.end(), [&](const BoardState::UserComponentPin &pad) {
					    return EqualsIgnoreCase(pad.number, exposedLabel);
				    }))
					return "The exposed pad label must differ from the perimeter pin labels.";
				// Keep clearance from the inner rim of perimeter pads (at minHalf - 2*radius).
				// Since radius <= 0.30*minHalf, minHalf - 2.2*radius is always >= 0.34*minHalf > 0.
				const float minHalf = std::min(halfWidth, halfHeight);
				const float exposedRadius = std::min(minHalf * 0.5f, minHalf - 2.2f * radius);
				addPad(exposedLabel, 0.f, 0.f, exposedRadius);
			}
			break;
		}
		case PadLayout::BallGrid: break;
	}
	return nullptr;
}

} // namespace AddComponent
