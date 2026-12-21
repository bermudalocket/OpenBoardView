#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "ComponentFootprint.h"
#include "GUI/DPI.h"
#include "LengthInputs.h"
#include "imgui/imgui_internal.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
	using namespace AddComponent;
	const char *const kSides[] = {"Top", "Bottom"};
	const char *const kCorners[] = {"Top left", "Top right", "Bottom right", "Bottom left"};
	const char *const kLayouts[] = {"Horizontal row", "Vertical row", "Two rows", "QFN", "Ball grid (BGA / FBGA)"};

	void EditBallGridQuick(ComponentDraft &draft) {
		if (ImGui::BeginCombo("JEDEC FBGA preset", "Choose a preset")) {
			for (const auto &preset : FbgaPresets()) {
				std::string label = std::string(preset.name) + " · " + preset.standard;
				if (ImGui::Selectable(label.c_str())) ApplyFbgaPreset(draft, preset);
				ImGui::SetItemTooltip("%s", preset.description);
			}
			ImGui::EndCombo();
		}
		ImGui::InputInt("Rows (letters down height)", &draft.rows);
		ImGui::InputInt("Columns (numbers across width)", &draft.cols);
		if (draft.bgaSplitPitch) {
			ImGui::InputFloat("Column pitch (mm)", &draft.ballPitchMm, 0.f, 0.f, "%.3f");
			ImGui::InputFloat("Row pitch (mm)", &draft.ballPitchYMm, 0.f, 0.f, "%.3f");
		} else {
			if (ImGui::InputFloat("Ball pitch (mm)", &draft.ballPitchMm, 0.f, 0.f, "%.3f"))
				draft.ballPitchYMm = draft.ballPitchMm;
		}
		ImGui::InputFloat("Ball diameter (mm)", &draft.ballDiameterMm, 0.f, 0.f, "%.3f");
	}

	void EditQfnPins(ComponentDraft &draft) {
		if (ImGui::BeginCombo("QFN preset", "Choose a preset")) {
			for (const auto &preset : QfnPresets()) {
				std::string label = std::string(preset.name) + " · " + preset.category;
				if (ImGui::Selectable(label.c_str())) ApplyQfnPreset(draft, preset);
				ImGui::SetItemTooltip("%s", preset.description);
			}
			ImGui::EndCombo();
		}
		if (ImGui::InputInt("Perimeter pins", &draft.pinCount, 0) && draft.qfnOverrideSides && draft.pinCount >= 4)
			draft.qfnSideCounts = DefaultQfnSideCounts(draft.pinCount, draft.firstPosition);
		if (ImGui::Checkbox("Override side counts", &draft.qfnOverrideSides) && draft.qfnOverrideSides)
			draft.qfnSideCounts = DefaultQfnSideCounts(draft.pinCount, draft.firstPosition);
		if (draft.qfnOverrideSides) {
			if (ImGui::BeginTable("Side counts", 4, ImGuiTableFlags_SizingStretchSame)) {
				const char *const sides[] = {"Left", "Bottom", "Right", "Top"};
				for (const auto *side : sides) ImGui::TableSetupColumn(side);
				ImGui::TableHeadersRow();
				ImGui::TableNextRow();
				bool sideEdited = false;
				for (int side = 0; side < 4; ++side) {
					ImGui::TableSetColumnIndex(side);
					ImGui::PushID(side);
					ImGui::SetNextItemWidth(-FLT_MIN);
					if (ImGui::InputInt("##Side count", &draft.qfnSideCounts[side], 0)) sideEdited = true;
					ImGui::PopID();
				}
				ImGui::EndTable();
				if (sideEdited && std::all_of(draft.qfnSideCounts.begin(), draft.qfnSideCounts.end(), [](int n) { return n >= 0; })) {
					draft.pinCount = draft.qfnSideCounts[0] + draft.qfnSideCounts[1] +
					                 draft.qfnSideCounts[2] + draft.qfnSideCounts[3];
				}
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
		static const char *const kExposedLayouts[] = {
			"None",
			"Single (1 center)",
			"2 side-by-side (L + R)",
			"2 stacked (T + B)",
			"3 split (1 left + 2 right)",
			"3 split (2 left + 1 right)",
			"3 split (1 top + 2 bottom)",
			"3 split (2 top + 1 bottom)",
			"4 quadrant (2x2)",
			"Custom grid (R x C)",
		};
		QfnExposedPadLayout currentExposed = EffectiveQfnExposedPadLayout(draft);
		int exposedIdx = static_cast<int>(currentExposed);
		if (ImGui::Combo("Exposed pads", &exposedIdx, kExposedLayouts, IM_ARRAYSIZE(kExposedLayouts))) {
			currentExposed = static_cast<QfnExposedPadLayout>(exposedIdx);
			draft.qfnExposedPadLayout = currentExposed;
			draft.qfnExposedPad = currentExposed != QfnExposedPadLayout::None;
		}
		if (currentExposed == QfnExposedPadLayout::CustomGrid) {
			ImGui::InputInt("Exposed rows", &draft.qfnExposedPadRows);
			ImGui::InputInt("Exposed columns", &draft.qfnExposedPadCols);
		}
		if (currentExposed != QfnExposedPadLayout::None) {
			ImGui::Checkbox("Number after perimeter", &draft.qfnExposedPadContinueNumbering);
			if (!draft.qfnExposedPadContinueNumbering) {
				const bool multi = QfnExposedPadCount(draft) > 1;
				ImGui::InputText(multi ? "First exposed pad label" : "Exposed pad label", &draft.qfnExposedPadLabel);
				if (multi)
					ImGui::SetItemTooltip("Prefix like \"EP\" becomes EP1, EP2, ...; numbered like \"27\" becomes 27, 28, ...");
			}
		}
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

	void DrawDialogPreview(ComponentDraft &draft, const ComponentFootprint &footprint) {
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float width = ImGui::GetContentRegionAvail().x;
		const float height = (draft.layout == PadLayout::BallGrid || draft.layout == PadLayout::FourSides) ? DPI(156) : DPI(112);
		ImGui::InvisibleButton("##footprint_preview", ImVec2(width, height));
		const bool hovered = ImGui::IsItemHovered();
		const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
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
		auto project = [&](float x, float y) {
			return ImVec2(center.x + x * scale * side, center.y - y * scale);
		};
		DrawFootprint(draw, footprint, scale, project);

		// For BallGrid (BGA / FBGA), show omitted ball sites as faint rings and allow click-to-toggle.
		if (draft.layout == PadLayout::BallGrid && draft.rows > 0 && draft.cols > 0) {
			const float pitchX = draft.ballPitchMm * kMilsPerMm;
			const float pitchY = (draft.bgaSplitPitch ? draft.ballPitchYMm : draft.ballPitchMm) * kMilsPerMm;
			const float radius = std::max(1.f, draft.ballDiameterMm * kMilsPerMm * 0.5f * scale);
			const float halfGridW = (draft.cols - 1) * pitchX * 0.5f;
			const float halfGridH = (draft.rows - 1) * pitchY * 0.5f;
			const bool startsRight = draft.firstPosition == 1 || draft.firstPosition == 2;
			const bool startsBottom = draft.firstPosition >= 2;
			const int segments = (draft.rows * draft.cols) > 1024 ? 6 : 0;

			const ImVec2 mouse = ImGui::GetMousePos();
			int bestRow = -1, bestCol = -1;
			ImVec2 bestPoint{};
			const float hitRadius = std::max(radius * 1.4f, DPIF(5.f));
			float bestDistSq = hitRadius * hitRadius;

			for (int row = 0; row < draft.rows; ++row) {
				const float localY = row * pitchY - halfGridH;
				const float py = -(startsBottom ? -localY : localY);
				for (int col = 0; col < draft.cols; ++col) {
					const float localX = col * pitchX - halfGridW;
					const float px = (startsRight ? -localX : localX) * side;
					const ImVec2 pt = project(px, py);
					if (!IsBallPopulated(draft, row, col)) {
						draw.AddCircle(pt, radius, IM_COL32(140, 160, 180, 110), segments, 1.f);
					}
					if (hovered) {
						const float dx = mouse.x - pt.x;
						const float dy = mouse.y - pt.y;
						const float d2 = dx * dx + dy * dy;
						if (d2 <= bestDistSq) {
							bestDistSq = d2;
							bestRow = row;
							bestCol = col;
							bestPoint = pt;
						}
					}
				}
			}

			if (bestRow >= 0 && bestCol >= 0) {
				draw.AddCircle(bestPoint, radius + 1.5f, IM_COL32(255, 255, 255, 220), segments, 1.5f);
				const bool inBlankRange =
				    (draft.bgaBlankCols && (bestCol + 1) >= draft.bgaBlankColStart && (bestCol + 1) <= draft.bgaBlankColEnd) ||
				    (draft.bgaBlankRows && (bestRow + 1) >= draft.bgaBlankRowStart && (bestRow + 1) <= draft.bgaBlankRowEnd);
				const bool manuallyOmitted = draft.bgaOmittedBalls.count({bestRow, bestCol}) > 0;
				const std::string ballName = BallRowLabel(bestRow) + std::to_string(bestCol + 1);
				if (inBlankRange) {
					ImGui::SetTooltip("%s (blanked by row/column range)", ballName.c_str());
				} else if (manuallyOmitted) {
					ImGui::SetTooltip("%s (omitted — click to restore)", ballName.c_str());
					if (clicked) draft.bgaOmittedBalls.erase({bestRow, bestCol});
				} else {
					ImGui::SetTooltip("%s (populated — click to omit)", ballName.c_str());
					if (clicked && footprint.pads.size() > 1) draft.bgaOmittedBalls.insert({bestRow, bestCol});
				}
			}
		} else if (hovered && !footprint.pads.empty()) {
			const ImVec2 mouse = ImGui::GetMousePos();
			int bestIdx = -1;
			ImVec2 bestPoint{};
			float bestRadius = 0.f;
			float bestDistSq = FLT_MAX;
			for (size_t i = 0; i < footprint.pads.size(); ++i) {
				const auto &pad = footprint.pads[i];
				const ImVec2 pt = project(pad.x, pad.y);
				const float r = std::max(1.f, pad.diameter * scale);
				const float hitR = std::max(r * 1.15f, DPIF(5.f));
				const float dx = mouse.x - pt.x;
				const float dy = mouse.y - pt.y;
				const float d2 = dx * dx + dy * dy;
				if (d2 <= hitR * hitR && d2 < bestDistSq) {
					bestDistSq = d2;
					bestIdx = static_cast<int>(i);
					bestPoint = pt;
					bestRadius = r;
				}
			}
			if (bestIdx >= 0) {
				draw.AddCircle(bestPoint, bestRadius + 1.5f, IM_COL32(255, 255, 255, 220), 0, 1.5f);
				const auto &pad = footprint.pads[static_cast<size_t>(bestIdx)];
				const bool isQfnExposed = draft.layout == PadLayout::FourSides && bestIdx >= draft.pinCount;
				if (bestIdx == 0)
					ImGui::SetTooltip("%s (first pad)", pad.number.c_str());
				else if (isQfnExposed)
					ImGui::SetTooltip("%s (exposed pad)", pad.number.c_str());
				else
					ImGui::SetTooltip("Pad %s", pad.number.c_str());
			}
		}

		draw.PopClipRect();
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
	       (m_board && std::any_of(m_board->Components().begin(), m_board->Components().end(), matches)) ||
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
	enum class QuickPresetKind { Package, Qfn, Fbga };
	struct QuickPreset {
		const char *button;
		const char *prefix;
		const char *package;
		const char *description;
		QuickPresetKind kind;
	};
	static const QuickPreset quickPresets[] = {
		{"R", "R", "0402", "Resistor · 0402", QuickPresetKind::Package},
		{"C", "C", "0402", "Capacitor · 0402", QuickPresetKind::Package},
		{"L", "L", "0603", "Inductor · 0603", QuickPresetKind::Package},
		{"FL", "FL", "0603", "Two-terminal filter · 0603", QuickPresetKind::Package},
		{"D", "D", "SOD-323", "Diode · SOD-323", QuickPresetKind::Package},
		{"Q", "Q", "SOT-23", "Three-pin transistor · SOT-23", QuickPresetKind::Package},
		{"Q 6-pin", "Q", "SOT-23-6", "Six-pin power switch · SOT-23-6", QuickPresetKind::Package},
		{"Q 8-pin", "Q", "SOIC-8", "Eight-pin power switch · SOIC-8", QuickPresetKind::Package},
		{"QFN", "U", nullptr, "Build a QFN", QuickPresetKind::Qfn},
		{"FBGA", "U", nullptr, "Build a fine-pitch BGA (FBGA)", QuickPresetKind::Fbga},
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
			if (preset.kind == QuickPresetKind::Package && preset.package) {
				if (const auto *package = FindPackagePreset(preset.package)) ApplyPackagePreset(draft, *package);
				draft.firstLabel = "1";
			} else if (preset.kind == QuickPresetKind::Qfn) {
				StartQfn(draft);
			} else {
				StartFbga(draft);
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
	if (draft.layout == PadLayout::BallGrid) EditBallGridQuick(draft);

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
			if (draft.layout == PadLayout::BallGrid) StartFbga(draft);
		}
		if (draft.layout == PadLayout::BallGrid) {
			if (ImGui::Checkbox("Different X/Y pitch", &draft.bgaSplitPitch) && !draft.bgaSplitPitch)
				draft.ballPitchYMm = draft.ballPitchMm;
			ImGui::Checkbox("Set package width and height", &draft.explicitBgaSize);
			if (draft.explicitBgaSize) {
				ImGui::InputFloat("Package width (mm)", &draft.bgaWidthMm, 0.f, 0.f, "%.3f");
				ImGui::InputFloat("Package height (mm)", &draft.bgaHeightMm, 0.f, 0.f, "%.3f");
			} else {
				ImGui::InputFloat("Ball center to edge (mm)", &draft.ballMarginMm, 0.f, 0.f, "%.3f");
			}
			ImGui::Combo("A1 corner", &draft.firstPosition, kCorners, 4);
			ImGui::Checkbox("Blank column range", &draft.bgaBlankCols);
			if (draft.bgaBlankCols) {
				ImGui::InputInt("First blank col", &draft.bgaBlankColStart);
				ImGui::InputInt("Last blank col", &draft.bgaBlankColEnd);
			}
			ImGui::Checkbox("Blank row range", &draft.bgaBlankRows);
			if (draft.bgaBlankRows) {
				ImGui::InputInt("First blank row", &draft.bgaBlankRowStart);
				if (draft.bgaBlankRowStart >= 1 && draft.bgaBlankRowStart <= kMaxPads) {
					ImGui::SameLine();
					ImGui::TextDisabled("(%s)", BallRowLabel(draft.bgaBlankRowStart - 1).c_str());
				}
				ImGui::InputInt("Last blank row", &draft.bgaBlankRowEnd);
				if (draft.bgaBlankRowEnd >= 1 && draft.bgaBlankRowEnd <= kMaxPads) {
					ImGui::SameLine();
					ImGui::TextDisabled("(%s)", BallRowLabel(draft.bgaBlankRowEnd - 1).c_str());
				}
			}
			if (!draft.bgaOmittedBalls.empty()) {
				char resetLbl[64];
				snprintf(resetLbl, sizeof(resetLbl), "Restore %zu omitted ball%s",
				         draft.bgaOmittedBalls.size(), draft.bgaOmittedBalls.size() == 1 ? "" : "s");
				if (ImGui::SmallButton(resetLbl)) draft.bgaOmittedBalls.clear();
			}
			ImGui::TextDisabled("Tip: click balls in the preview to toggle individual balls.");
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
				for (const auto &preset : PackagePresets())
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
		DrawDialogPreview(draft, footprint);
		ImGui::Text("%zu pads  |  %.3f × %.3f mm body", footprint.pads.size(),
		            footprint.body.w * LengthInputs::MmPerMil, footprint.body.h * LengthInputs::MmPerMil);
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
