#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "LengthInputs.h"
#include "imgui/imgui_internal.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <utility>

namespace {
	enum class ComponentPadLayout { Horizontal, Vertical, TwoRows, FourSides, BallGrid };
	struct ComponentDraft {
		BoardState::UserComponent body;
		ComponentPadLayout layout = ComponentPadLayout::Horizontal;
		int pinCount = 2;
		int rows = 4, cols = 4;
		float pitch = 50.f;
		float rowSpacing = 0.f; // Zero places two rows on the package edges.
		std::array<int, 4> qfnSideCounts{{4, 4, 4, 4}}; // Left, bottom, right, top as viewed from the component side.
		bool qfnOverrideSides = false;
		bool qfnManualSize = false;
		bool qfnExposedPad = false;
		std::string qfnExposedPadLabel = "EP";
		float ballPitchMm = 0.508f, ballDiameterMm = 0.254f, ballMarginMm = 0.508f;
		bool explicitBgaSize = false;
		float bgaWidthMm = 2.54f, bgaHeightMm = 2.54f;
		int firstPosition = 0;
		std::string firstLabel = "1";
	};
	struct ComponentFootprint {
		BoardState::UserComponent body;
		std::vector<BoardState::UserComponentPin> pads;
	};

	constexpr int kMaxPads = 256;
	constexpr int kMaxBalls = 4096;
	constexpr float kMilsPerMm = 1.f / LengthInputs::MmPerMil;
	const char *const kSides[] = {"Top", "Bottom"};
	const char *const kCorners[] = {"Top left", "Top right", "Bottom right", "Bottom left"};
	const char *const kLayouts[] = {"Horizontal row", "Vertical row", "Two rows", "QFN", "Ball grid (BGA)"};
	constexpr int kFirstQfnEdge[] = {0, 3, 2, 1};
	using PadLayout = ComponentPadLayout;

	struct FootprintPreset {
		const char *name;
		PadLayout layout;
		int count;
		float width, height, pitch;
	};
	constexpr FootprintPreset kPresets[] = {
		{"0201", ComponentPadLayout::Horizontal, 2, 20.f, 10.f, 0.f},
		{"0402", ComponentPadLayout::Horizontal, 2, 40.f, 20.f, 0.f},
		{"0603", ComponentPadLayout::Horizontal, 2, 60.f, 30.f, 0.f},
		{"0805", ComponentPadLayout::Horizontal, 2, 80.f, 50.f, 0.f},
		{"1206", ComponentPadLayout::Horizontal, 2, 120.f, 60.f, 0.f},
		{"1210", ComponentPadLayout::Horizontal, 2, 120.f, 100.f, 0.f},
		{"2010", ComponentPadLayout::Horizontal, 2, 200.f, 100.f, 0.f},
		{"2512", ComponentPadLayout::Horizontal, 2, 250.f, 120.f, 0.f},
		{"SOT-23", ComponentPadLayout::TwoRows, 3, 115.f, 52.f, 37.4f},
		{"SOT-23-5", ComponentPadLayout::TwoRows, 5, 115.f, 64.f, 37.4f},
		{"SOD-323", PadLayout::Horizontal, 2, 1.70f * kMilsPerMm, 1.25f * kMilsPerMm, 0.f},
		{"SOT-23-6", PadLayout::TwoRows, 6, 2.90f * kMilsPerMm, 1.60f * kMilsPerMm, 0.95f * kMilsPerMm},
		{"SOIC-8", PadLayout::TwoRows, 8, 4.90f * kMilsPerMm, 3.90f * kMilsPerMm, 1.27f * kMilsPerMm},
	};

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
		std::array<int, 4> counts;
		counts.fill(count / 4);
		const int extraEdges[] = {0, 2, 1}; // Favor matching counts on opposite edges.
		for (int i = 0; i < count % 4; ++i)
			++counts[(kFirstQfnEdge[firstPosition] + extraEdges[i]) % 4];
		return counts;
	}

	void EditQfnPins(ComponentDraft &draft) {
		ImGui::InputInt("Perimeter pins", &draft.pinCount, 0);
		if (ImGui::Checkbox("Override side counts", &draft.qfnOverrideSides) && draft.qfnOverrideSides)
			draft.qfnSideCounts = DefaultQfnSideCounts(draft.pinCount, draft.firstPosition);
		if (draft.qfnOverrideSides) {
			if (ImGui::BeginTable("Side counts", 4, ImGuiTableFlags_SizingStretchSame)) {
				const char *const sides[] = {"Left", "Bottom", "Right", "Top"};
				for (const auto *side : sides) ImGui::TableSetupColumn(side);
				ImGui::TableHeadersRow();
				ImGui::TableNextRow();
				for (int side = 0; side < 4; ++side) {
					ImGui::TableSetColumnIndex(side);
					ImGui::PushID(side);
					ImGui::SetNextItemWidth(-FLT_MIN);
					ImGui::InputInt("##Side count", &draft.qfnSideCounts[side], 0);
					ImGui::PopID();
				}
				ImGui::EndTable();
			}
		} else {
			int perSide = draft.pinCount / 4;
			if (draft.pinCount % 4 == 0) {
				if (ImGui::InputInt("Pins per side", &perSide, 0) && perSide >= 1 && perSide <= kMaxPads / 4)
					draft.pinCount = perSide * 4;
			} else if (draft.pinCount > 0) {
				ImGui::TextDisabled("%d or %d pins per side", perSide, perSide + 1);
			}
		}
		ImGui::Checkbox("Exposed pad", &draft.qfnExposedPad);
		if (draft.qfnExposedPad) ImGui::InputText("Exposed pad label", &draft.qfnExposedPadLabel);
	}

	std::string BallRowLabel(int row) {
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

	bool ValidLength(float length, float minimum = 0.1f) {
		return length >= minimum && length <= 100000.f;
	}

	template <typename Project>
	void DrawFootprint(ImDrawList &draw, const ComponentFootprint &footprint, float scale, Project project) {
		const float halfWidth = footprint.body.w * 0.5f;
		const float halfHeight = footprint.body.h * 0.5f;
		const ImVec2 outline[] = {
		    project(-halfWidth, -halfHeight), project(halfWidth, -halfHeight),
		    project(halfWidth, halfHeight), project(-halfWidth, halfHeight),
		};
		const ImU32 outlineColor = IM_COL32(96, 206, 246, 255);
		const ImU32 firstPadColor = IM_COL32(255, 183, 77, 255);
		draw.AddPolyline(outline, 4, outlineColor, ImDrawFlags_Closed, 1.5f);
		const ImVec2 clipMin = draw.GetClipRectMin();
		const ImVec2 clipMax = draw.GetClipRectMax();
		// Bound the vertex count for dense arrays on renderers using 16-bit indices.
		const int segments = footprint.pads.size() > 1024 ? 6 : 0;
		for (const auto &pad : footprint.pads) {
			const ImVec2 point = project(pad.x, pad.y);
			const float radius = std::max(1.f, pad.diameter * scale);
			if (point.x + radius < clipMin.x || point.x - radius > clipMax.x ||
			    point.y + radius < clipMin.y || point.y - radius > clipMax.y)
				continue;
			draw.AddCircleFilled(point, radius, &pad == &footprint.pads.front() ? firstPadColor : outlineColor, segments);
		}
	}

	void DrawDialogPreview(const ComponentFootprint &footprint) {
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float width = ImGui::GetContentRegionAvail().x;
		const float height = DPI(112);
		ImGui::Dummy(ImVec2(width, height));
		if (width <= DPI(16) || height <= DPI(16)) return;

		float halfWidth = footprint.body.w * 0.5f;
		float halfHeight = footprint.body.h * 0.5f;
		for (const auto &pad : footprint.pads) {
			halfWidth = std::max(halfWidth, std::abs(pad.x) + pad.diameter);
			halfHeight = std::max(halfHeight, std::abs(pad.y) + pad.diameter);
		}
		const float scale = std::min((width - DPI(16)) / (2.f * halfWidth), (height - DPI(16)) / (2.f * halfHeight));
		const ImVec2 center(origin.x + width * 0.5f, origin.y + height * 0.5f);
		ImDrawList &draw = *ImGui::GetWindowDrawList();
		draw.AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), ImGui::GetColorU32(ImGuiCol_FrameBg));
		draw.PushClipRect(origin, ImVec2(origin.x + width, origin.y + height), true);
		const float side = footprint.body.side == kBoardSideBottom ? -1.f : 1.f;
		DrawFootprint(draw, footprint, scale, [&](float x, float y) {
			return ImVec2(center.x + x * scale * side, center.y - y * scale);
		});
		draw.PopClipRect();
	}
	const char *BuildComponentFootprint(const ComponentDraft &draft, ComponentFootprint &footprint) {
		footprint.body = draft.body;
	footprint.body.name = TrimRefdes(draft.body.name);
	footprint.pads.clear();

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

	if (draft.layout == ComponentPadLayout::BallGrid) {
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
			if (footprint.body.w + 0.0001f < 2.f * halfGridWidth + diameter ||
			    footprint.body.h + 0.0001f < 2.f * halfGridHeight + diameter)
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
		footprint.pads.reserve(draft.rows * draft.cols);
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
	if (draft.layout == ComponentPadLayout::TwoRows && count < 2) return "Two rows need at least two pads.";
	if (draft.layout == PadLayout::TwoRows && draft.rowSpacing != 0.f && !ValidLength(draft.rowSpacing))
		return "Enter a valid row spacing or use zero to fit the pads inside the body.";
	if (qfn && count < 4) return "Use at least four perimeter pins for a QFN.";
	const bool singleRow = draft.layout == PadLayout::Horizontal || draft.layout == PadLayout::Vertical;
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
		const std::string number = std::to_string(startNumber + index);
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
	footprint.pads.reserve(count + (qfn && draft.qfnExposedPad));

	switch (draft.layout) {
		case ComponentPadLayout::Horizontal:
		case ComponentPadLayout::Vertical: {
			const float direction = draft.firstPosition == 0 ? 1.f : -1.f;
			const bool horizontal = draft.layout == ComponentPadLayout::Horizontal;
			for (int index = 0; index < count; ++index) {
				const float offset = count == 1 ? 0.f : (index - (count - 1) * 0.5f) * pitch * direction;
				addPad(label(index), horizontal ? offset : 0.f, horizontal ? 0.f : offset, radius);
			}
			break;
		}
		case ComponentPadLayout::TwoRows: {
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
		case ComponentPadLayout::FourSides: {
			// Number counterclockwise as viewed from the component's side.
			for (int offset = 0, index = 0; offset < 4; ++offset) {
				const int edge = (kFirstQfnEdge[draft.firstPosition] + offset) % 4;
				const int edgeCount = qfnCounts[edge];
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
					    return ImStricmp(pad.number.c_str(), exposedLabel.c_str()) == 0;
				    }))
					return "The exposed pad label must differ from the perimeter pin labels.";
				addPad(exposedLabel, 0.f, 0.f, std::min(halfWidth, halfHeight) * 0.5f);
			}
			break;
		}
		case ComponentPadLayout::BallGrid: break;
	}
	return nullptr;
}
} // namespace

struct BoardView::AddComponentState {
	ComponentDraft draft;
	ComponentFootprint pendingFootprint;
	bool openDialog = false;
	bool closeDialog = false;
	bool placing = false;
	bool placementPressed = false;
	const char *placementError = nullptr;
};

bool BoardView::IsPlacingComponent() const {
	return m_addComponent && m_addComponent->placing;
}

void BoardView::ResetAddComponentDialog() {
	if (!m_addComponent) return;
	m_addComponent->openDialog = false;
	m_addComponent->closeDialog = true;
}

void BoardView::ClearAddComponentRevision(const std::string &revision) {
	if (!m_addComponent) return;
	if (m_addComponent->draft.body.revision == revision) m_addComponent->draft.body.revision.clear();
	if (m_addComponent->pendingFootprint.body.revision == revision) m_addComponent->pendingFootprint.body.revision.clear();
}

bool BoardView::ComponentNameInUse(const std::string &name) const {
	auto matches = [&](const std::shared_ptr<Component> &part) {
		return ImStricmp(part->name.c_str(), name.c_str()) == 0 ||
		       ImStricmp(part->original_name.c_str(), name.c_str()) == 0;
	};
	return std::any_of(m_boardState.deletedComponents.begin(), m_boardState.deletedComponents.end(),
	                   [&](const std::string &id) { return ImStricmp(id.c_str(), name.c_str()) == 0; }) ||
	       std::any_of(m_board->Components().begin(), m_board->Components().end(), matches) ||
	       std::any_of(m_absorbedComponents.begin(), m_absorbedComponents.end(),
	           [&](const std::pair<const std::string, std::shared_ptr<Component>> &part) { return matches(part.second); });
}

std::string BoardView::NextComponentRefdes(const std::string &prefix) const {
	unsigned int number = 1;
	std::string name;
	do {
		name = prefix + std::to_string(number++);
	} while (ComponentNameInUse(name));
	return name;
}

void BoardView::StartAddComponent() {
	if (!m_addComponent) m_addComponent = std::make_shared<AddComponentState>();
	m_addComponent->draft = ComponentDraft{};
	m_addComponent->draft.body.side = m_current_side;
	m_addComponent->draft.body.revision = m_boardState.activeRevision;
	m_addComponent->openDialog = true;
	m_addComponent->closeDialog = false;
}

void BoardView::AddComponentDialog() {
	if (!m_addComponent) return;
	auto &ac = *m_addComponent;
	const bool opening = ac.openDialog;
	if (opening) {
		ImGui::OpenPopup("Add Component");
		ac.openDialog = false;
	}
	const ImVec2 display = ImGui::GetIO().DisplaySize;
	const float width = std::max(1.f, std::min(float(DPI(500)), display.x - DPI(16)));
	ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f),
	    ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.f), ImVec2(width, display.y));
	if (!ImGui::BeginPopupModal("Add Component", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
		return;
	if (ac.closeDialog || !m_validBoard) {
		ac.closeDialog = false;
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	auto &draft = ac.draft;
	ImGui::PushItemWidth(DPI(175));
	struct QuickPreset {
		const char *button;
		const char *prefix;
		const char *package;
		const char *description;
	};
	static const QuickPreset quickPresets[] = {
		{"R", "R", "0402", "Resistor · 0402"},
		{"C", "C", "0402", "Capacitor · 0402"},
		{"L", "L", "0603", "Inductor · 0603"},
		{"FL", "FL", "0603", "Two-terminal filter · 0603"},
		{"D", "D", "SOD-323", "Diode · SOD-323"},
		{"Q", "Q", "SOT-23", "Three-pin transistor · SOT-23"},
		{"Q 6-pin", "Q", "SOT-23-6", "Six-pin power switch · SOT-23-6"},
		{"Q 8-pin", "Q", "SOIC-8", "Eight-pin power switch · SOIC-8"},
		{"QFN", "U", nullptr, "Build a QFN"},
	};
	bool pickedPreset = false;
	for (const auto &preset : quickPresets) {
		if (&preset != quickPresets) {
			const auto *window = ImGui::GetCurrentWindow();
			const float nextWidth = ImGui::CalcTextSize(preset.button).x + 2.f * ImGui::GetStyle().FramePadding.x;
			if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + nextWidth <= window->WorkRect.Max.x)
				ImGui::SameLine();
		}
		if (ImGui::Button(preset.button)) {
			pickedPreset = true;
			const auto name = TrimRefdes(draft.body.name);
			if (ClassifyByRefdes(name) != ClassifyByRefdes(preset.prefix))
				draft.body.name = NextComponentRefdes(preset.prefix);
			if (preset.package) {
				const auto *package = std::find_if(std::begin(kPresets), std::end(kPresets), [&](const FootprintPreset &entry) {
					return ImStricmp(entry.name, preset.package) == 0;
				});
				if (package != std::end(kPresets)) ApplyPackagePreset(draft, *package);
				draft.firstLabel = "1";
			} else {
				StartQfn(draft);
			}
		}
		ImGui::SetItemTooltip("%s", preset.description);
	}

	if (opening) ImGui::SetKeyboardFocusHere();
	ImGui::InputTextWithHint("Reference designator", "e.g. R123", &draft.body.name);
	ImGui::Combo("Board side", &draft.body.side, kSides, 2);
	if (!m_boardState.revisions.empty() && ImGui::BeginCombo("Revision",
	    draft.body.revision.empty() ? "All revisions" : draft.body.revision.c_str())) {
		if (ImGui::Selectable("All revisions", draft.body.revision.empty())) draft.body.revision.clear();
		for (const auto &revision : m_boardState.revisions)
			if (ImGui::Selectable(revision.c_str(), draft.body.revision == revision)) draft.body.revision = revision;
		ImGui::EndCombo();
	}
	if (draft.layout == PadLayout::FourSides) EditQfnPins(draft);

	if (pickedPreset) ImGui::SetNextItemOpen(false);
	if (ImGui::CollapsingHeader("Footprint settings")) {
		int layout = static_cast<int>(draft.layout);
		if (ImGui::Combo("Pad layout", &layout, kLayouts, IM_ARRAYSIZE(kLayouts))) {
			draft.layout = static_cast<PadLayout>(layout);
			draft.firstPosition = 0;
			draft.rowSpacing = 0.f;
			if (draft.layout == PadLayout::TwoRows) {
				draft.pinCount = std::max(2, draft.pinCount);
				if (draft.pitch == 0.f) draft.pitch = 50.f;
			}
			if (draft.layout == PadLayout::FourSides) StartQfn(draft);
		}
		if (draft.layout == PadLayout::BallGrid) {
			ImGui::InputInt("Rows (letters down height)", &draft.rows);
			ImGui::InputInt("Columns (numbers across width)", &draft.cols);
			ImGui::InputFloat("Ball pitch (mm)", &draft.ballPitchMm, 0.f, 0.f, "%.3f");
			ImGui::InputFloat("Ball diameter (mm)", &draft.ballDiameterMm, 0.f, 0.f, "%.3f");
			ImGui::Checkbox("Set package width and height", &draft.explicitBgaSize);
			if (draft.explicitBgaSize) {
				ImGui::InputFloat("Package width (mm)", &draft.bgaWidthMm, 0.f, 0.f, "%.3f");
				ImGui::InputFloat("Package height (mm)", &draft.bgaHeightMm, 0.f, 0.f, "%.3f");
			} else {
				ImGui::InputFloat("Ball center to edge (mm)", &draft.ballMarginMm, 0.f, 0.f, "%.3f");
			}
			ImGui::Combo("A1 corner", &draft.firstPosition, kCorners, 4);
		} else if (draft.layout == PadLayout::FourSides) {
			LengthInputs::InputMm("Pin pitch (mm)", draft.pitch);
			ImGui::Checkbox("Set QFN body dimensions", &draft.qfnManualSize);
			if (draft.qfnManualSize) {
				LengthInputs::InputMm("Body width (mm)", draft.body.w);
				LengthInputs::InputMm("Body height (mm)", draft.body.h);
			}
			ImGui::Combo("First pad corner", &draft.firstPosition, kCorners, 4);
			ImGui::InputText("First pad label", &draft.firstLabel);
		} else {
			if (ImGui::BeginCombo("Starting dimensions", "Choose a package preset")) {
				for (const auto &preset : kPresets)
					if (ImGui::Selectable(preset.name)) ApplyPackagePreset(draft, preset);
				ImGui::EndCombo();
			}
			ImGui::InputInt("Pad count", &draft.pinCount);
			LengthInputs::InputMm("Body width (mm)", draft.body.w);
			LengthInputs::InputMm("Body height (mm)", draft.body.h);
			if (draft.pinCount > 1) {
				LengthInputs::InputMm("Pad pitch (mm)", draft.pitch);
				if (draft.layout == PadLayout::Horizontal || draft.layout == PadLayout::Vertical)
					ImGui::SetItemTooltip("Use 0 to fit the end pads just inside the body.");
				if (draft.layout == PadLayout::Horizontal) {
					const char *positions[] = {"Left", "Right"};
					ImGui::Combo("First pad", &draft.firstPosition, positions, 2);
				} else if (draft.layout == PadLayout::Vertical) {
					const char *positions[] = {"Top", "Bottom"};
					ImGui::Combo("First pad", &draft.firstPosition, positions, 2);
				} else {
					LengthInputs::InputMm("Row spacing (mm)", draft.rowSpacing);
					ImGui::SetItemTooltip("Use 0 to fit the pad rows just inside the body.");
					ImGui::Combo("First pad corner", &draft.firstPosition, kCorners, 4);
				}
			}
			ImGui::InputText("First pad label", &draft.firstLabel);
		}
	}
	ImGui::PopItemWidth();

	ComponentFootprint footprint;
	const char *error = BuildComponentFootprint(draft, footprint);
	if (!error) {
		DrawDialogPreview(footprint);
		if (draft.layout == PadLayout::BallGrid || draft.layout == PadLayout::FourSides) {
			ImGui::Text("%zu pads  |  %.3f × %.3f mm body", footprint.pads.size(),
			            footprint.body.w / kMilsPerMm, footprint.body.h / kMilsPerMm);
		} else {
			ImGui::Text("%zu pads  |  %.3f × %.3f mm body", footprint.pads.size(), footprint.body.w / kMilsPerMm, footprint.body.h / kMilsPerMm);
		}
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.30f, 1.f), "First pad %s", footprint.pads.front().number.c_str());
		const auto &name = footprint.body.name;
		if (!ValidIdentifier(name)) error = "Use a reference designator without colons or control characters.";
		else if (!name.empty() && ComponentNameInUse(name)) error = "That reference designator is already in use.";
	}
	if (error) {
		ImGui::PushTextWrapPos();
		ImGui::TextColored(ImVec4(1.f, 0.67f, 0.36f, 1.f), "%s", error);
		ImGui::PopTextWrapPos();
	}
	ImGui::BeginDisabled(error || footprint.body.name.empty());
	if (ImGui::Button("Place on board")) {
		ac.pendingFootprint = std::move(footprint);
		ac.placementError = nullptr;
		ac.placing = true;
		ac.placementPressed = false;
		ClearStickyModes();
		if (m_current_side != draft.body.side) FlipBoard(1);
		ImGui::CloseCurrentPopup();
		m_needsRedraw = true;
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Cancel") ||
	    (ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)))
		ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}

void BoardView::ComponentPlacementControls() {
	if (!m_addComponent) return;
	auto &ac = *m_addComponent;
	const auto &body = ac.pendingFootprint.body;
	if (ImGui::SmallButton("Cancel")) {
		CancelComponentPlacement();
		return;
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Edit footprint")) {
		CancelComponentPlacement();
		ac.openDialog = true;
		return;
	}
	ImGui::SameLine();
	if (m_current_side != body.side) {
		if (ImGui::SmallButton(body.side == kBoardSideTop ? "Show top side" : "Show bottom side")) FlipBoard(1);
		ImGui::SameLine();
		ImGui::TextUnformatted("Switch to the component's side to place it.");
	} else if (ac.placementError) {
		ImGui::TextColored(ImVec4(1.f, 0.67f, 0.36f, 1.f), "%s", ac.placementError);
	} else {
		ImGui::Text("Click to place %s  |  Esc or right-click to cancel", body.name.c_str());
	}
}

void BoardView::CancelComponentPlacement() {
	if (!m_addComponent) return;
	auto &ac = *m_addComponent;
	if (ac.placing) m_needsRedraw = true;
	ac.placing = false;
	ac.placementPressed = false;
	ac.placementError = nullptr;
	ac.pendingFootprint = ComponentFootprint{};
}

bool BoardView::HandleComponentPlacementInput() {
	if (!m_addComponent || !m_addComponent->placing) return false;
	auto &ac = *m_addComponent;
	const bool hovered = ImGui::IsWindowHovered();
	const ImGuiIO &io = ImGui::GetIO();
	if ((ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) ||
	    (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
		CancelComponentPlacement();
		return true;
	}
	if (hovered) {
		if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
			const ImVec2 drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Middle);
			const ImVec2 delta = ScreenToCoord(drag.x, drag.y, 0.f);
			m_dx += delta.x;
			m_dy += delta.y;
			ImGui::ResetMouseDragDelta(ImGuiMouseButton_Middle);
			m_needsRedraw = true;
		}
		if (io.MouseWheel != 0.f) Zoom(io.MousePos.x, io.MousePos.y, io.MouseWheel * config.zoomFactor);
	}
	const bool canPlace = hovered && m_current_side == ac.pendingFootprint.body.side;
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) ac.placementPressed = canPlace;
	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
		const bool clicked = ac.placementPressed && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left);
		ac.placementPressed = false;
		if (canPlace && clicked) PlaceComponent(ScreenToCoord(io.MousePos.x, io.MousePos.y));
	}
	return true;
}

void BoardView::DrawComponentPlacement() {
	if (!m_addComponent || !m_addComponent->placing || !ImGui::IsWindowHovered() ||
	    m_current_side != m_addComponent->pendingFootprint.body.side)
		return;
	const auto &ac = *m_addComponent;
	const ImVec2 mouse = ImGui::GetMousePos();
	const ImVec2 position = ScreenToCoord(mouse.x, mouse.y);
	// The board renderer caches its draw-list buffers, so draw the moving preview separately.
	const ImDrawList *boardDraw = ImGui::GetWindowDrawList();
	ImDrawList &overlay = *ImGui::GetForegroundDrawList();
	overlay.PushClipRect(boardDraw->GetClipRectMin(), boardDraw->GetClipRectMax(), true);
	DrawFootprint(overlay, ac.pendingFootprint, m_scale, [&](float x, float y) {
		return CoordToScreen(position.x + x, position.y + y);
	});
	overlay.PopClipRect();
}

std::shared_ptr<Pin> BoardView::MakeUserComponentPin(const std::shared_ptr<Component> &comp, const BoardState::UserComponentPin &pad) {
	auto pin = std::make_shared<Pin>();
	pin->type = Pin::kPinTypeComponent;
	pin->board_side = comp->board_side;
	pin->number = pad.number;
	pin->original_number = pad.number;
	pin->name = pad.number;
	pin->position = Point(pad.x, pad.y);
	pin->diameter = pad.diameter;
	pin->net = nullptr;
	pin->component = comp;
	comp->pins.push_back(pin);
	return pin;
}

void BoardView::PlaceComponent(const ImVec2 &center) {
	if (!m_addComponent) return;
	auto &ac = *m_addComponent;
	ComponentFootprint footprint = ac.pendingFootprint;
	auto &body = footprint.body;
	if (ComponentNameInUse(body.name)) {
		ac.placementError = "That reference designator is in use. Edit the footprint to change it.";
		return;
	}
	body.x = center.x;
	body.y = center.y;
	for (auto &pad : footprint.pads) {
		pad.x += center.x;
		pad.y += center.y;
	}
	// Store explicit pad positions for every layout, including BGA orientation.
	if (!m_boardState.CreateUserComponent(body, footprint.pads, kComponentTypeCount, true)) {
		ac.placementError = "Could not save the component. Click to retry or edit the footprint.";
		return;
	}

	auto comp = MakeUserComponent(body);
	for (const auto &pad : footprint.pads) MakeUserComponentPin(comp, pad);
	InsertFootprint(comp);

	if (!body.revision.empty() && !m_boardState.activeRevision.empty() && body.revision != m_boardState.activeRevision)
		SetActiveBoardRevision(body.revision);
	ClearAllHighlights();
	if (BoardElementIsVisible(comp)) {
		comp->visualmode = Component::CVMSelected;
		m_partHighlighted.push_back(comp);
	}
	PushCheckedUndo("Add " + body.name,
	    [this, comp]() {
		    if (!m_boardState.RemoveUserComponentWithPins(comp->original_name)) return false;
		    RemoveFootprint(comp);
		    return true;
	    },
	    [this, footprint, comp]() {
		    auto body = footprint.body;
		    if (ComponentNameInUse(body.name)) return false;
		    const auto &revisions = m_boardState.revisions;
		    if (std::find(revisions.begin(), revisions.end(), body.revision) == revisions.end()) body.revision.clear();
		    if (!m_boardState.CreateUserComponent(body, footprint.pads)) return false;
		    comp->revision = body.revision;
		    InsertFootprint(comp);
		    return true;
	    });
	CancelComponentPlacement();
}
