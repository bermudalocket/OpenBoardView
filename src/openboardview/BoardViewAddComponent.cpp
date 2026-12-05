#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "imgui/imgui_internal.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace {
	constexpr int kMaxPads = 256;
	constexpr int kMaxBalls = 4096;
	const char *const kSides[] = {"Top", "Bottom"};
	const char *const kCorners[] = {"Top left", "Top right", "Bottom right", "Bottom left"};
	const char *const kLayouts[] = {"Horizontal row", "Vertical row", "Two rows", "Four sides (QFN)", "Ball grid (BGA)"};

	struct FootprintPreset {
		const char *name;
		BoardView::ComponentPadLayout layout;
		int count;
		float width, height, pitch;
	};
	constexpr FootprintPreset kPresets[] = {
		{"0201", BoardView::ComponentPadLayout::Horizontal, 2, 20.f, 10.f, 20.f},
		{"0402", BoardView::ComponentPadLayout::Horizontal, 2, 40.f, 20.f, 40.f},
		{"0603", BoardView::ComponentPadLayout::Horizontal, 2, 60.f, 30.f, 60.f},
		{"0805", BoardView::ComponentPadLayout::Horizontal, 2, 80.f, 50.f, 80.f},
		{"1206", BoardView::ComponentPadLayout::Horizontal, 2, 120.f, 60.f, 120.f},
		{"1210", BoardView::ComponentPadLayout::Horizontal, 2, 120.f, 100.f, 120.f},
		{"2010", BoardView::ComponentPadLayout::Horizontal, 2, 200.f, 100.f, 200.f},
		{"2512", BoardView::ComponentPadLayout::Horizontal, 2, 250.f, 120.f, 250.f},
		{"SOT-23", BoardView::ComponentPadLayout::TwoRows, 3, 115.f, 52.f, 37.4f},
		{"SOT-23-5", BoardView::ComponentPadLayout::TwoRows, 5, 115.f, 64.f, 37.4f},
	};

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
	void DrawFootprint(ImDrawList &draw, const BoardView::ComponentFootprint &footprint, float scale, Project project) {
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

	void DrawDialogPreview(const BoardView::ComponentFootprint &footprint) {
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
}

const char *BoardView::BuildComponentFootprint(ComponentFootprint &footprint) const {
	const auto &draft = m_componentDraft;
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
		if (!ValidLength(draft.ballPitch) || !ValidLength(draft.ballDiameter) || draft.ballDiameter > draft.ballPitch)
			return "Enter a positive ball diameter no larger than the pitch.";
		if (!ValidLength(draft.margin, draft.ballDiameter * 0.5f))
			return "Edge margin must be at least half the ball diameter.";
		const float halfGridWidth = (draft.cols - 1) * draft.ballPitch * 0.5f;
		const float halfGridHeight = (draft.rows - 1) * draft.ballPitch * 0.5f;
		footprint.body.w = 2.f * (halfGridWidth + draft.margin);
		footprint.body.h = 2.f * (halfGridHeight + draft.margin);
		if (!ValidLength(footprint.body.w) || !ValidLength(footprint.body.h))
			return "Reduce the pitch or edge margin to fit the footprint.";
		footprint.pads.reserve(draft.rows * draft.cols);
		for (int row = 0; row < draft.rows; ++row) {
			const std::string rowLabel = BallRowLabel(row);
			float y = row * draft.ballPitch - halfGridHeight;
			for (int col = 0; col < draft.cols; ++col) {
				float x = col * draft.ballPitch - halfGridWidth;
				addPad(rowLabel + std::to_string(col + 1), startsRight ? -x : x, startsBottom ? -y : y,
				    draft.ballDiameter * 0.5f);
			}
		}
		return nullptr;
	}

	const int count = draft.pinCount;
	if (count < 1 || count > kMaxPads) return "Use 1–256 pads.";
	if (draft.layout == ComponentPadLayout::TwoRows && count < 2) return "Two rows need at least two pads.";
	if (draft.layout == ComponentPadLayout::FourSides && count < 4) return "Four sides need at least four pads.";
	if (!ValidLength(draft.body.w) || !ValidLength(draft.body.h)) return "Enter a positive body width and height.";
	if (count > 1 && !ValidLength(draft.pitch)) return "Enter a positive pad pitch.";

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

	const float halfWidth = draft.body.w * 0.5f;
	const float halfHeight = draft.body.h * 0.5f;
	float radius = std::min(draft.body.w, draft.body.h) * 0.15f;
	if (count > 1) radius = std::min(radius, draft.pitch * 0.35f);
	footprint.pads.reserve(count);

	switch (draft.layout) {
		case ComponentPadLayout::Horizontal:
		case ComponentPadLayout::Vertical: {
			const float direction = draft.firstPosition == 0 ? 1.f : -1.f;
			const bool horizontal = draft.layout == ComponentPadLayout::Horizontal;
			for (int index = 0; index < count; ++index) {
				const float offset = count == 1 ? 0.f : (index - (count - 1) * 0.5f) * draft.pitch * direction;
				addPad(label(index), horizontal ? offset : 0.f, horizontal ? 0.f : offset, radius);
			}
			break;
		}
		case ComponentPadLayout::TwoRows: {
			const int firstRowCount = (count + 1) / 2;
			for (int row = 0, index = 0; row < 2; ++row) {
				const int rowCount = row == 0 ? firstRowCount : count - firstRowCount;
				const float direction = (startsRight == (row == 0)) ? -1.f : 1.f;
				const float y = (startsBottom == (row == 0)) ? halfHeight : -halfHeight;
				for (int col = 0; col < rowCount; ++col, ++index)
					addPad(label(index), (col - (rowCount - 1) * 0.5f) * draft.pitch * direction, y, radius);
			}
			break;
		}
		case ComponentPadLayout::FourSides: {
			// Number counterclockwise as viewed from the component's side.
			const int firstEdge[] = {0, 3, 2, 1};
			for (int offset = 0, index = 0; offset < 4; ++offset) {
				const int edge = (firstEdge[draft.firstPosition] + offset) % 4;
				const int edgeCount = count / 4 + (offset < count % 4 ? 1 : 0);
				const bool vertical = edge % 2 == 0;
				const float span = (edgeCount - 1) * draft.pitch;
				if (span + 2.f * radius > (vertical ? draft.body.h : draft.body.w))
					return "Increase the body size or reduce the pitch so the pads fit.";
				for (int pin = 0; pin < edgeCount; ++pin, ++index) {
					const float position = pin * draft.pitch - span * 0.5f;
					switch (edge) {
						case 0: addPad(label(index), -halfWidth, position, radius); break;
						case 1: addPad(label(index), position, halfHeight, radius); break;
						case 2: addPad(label(index), halfWidth, -position, radius); break;
						case 3: addPad(label(index), -position, -halfHeight, radius); break;
					}
				}
			}
			break;
		}
		case ComponentPadLayout::BallGrid: break;
	}
	return nullptr;
}

bool BoardView::ComponentNameInUse(const std::string &name) const {
	auto matches = [&](const std::shared_ptr<Component> &part) {
		return ImStricmp(part->name.c_str(), name.c_str()) == 0 ||
		       ImStricmp(part->original_name.c_str(), name.c_str()) == 0;
	};
	return std::any_of(m_board->Components().begin(), m_board->Components().end(), matches) ||
	       std::any_of(m_absorbedComponents.begin(), m_absorbedComponents.end(),
	           [&](const std::pair<const std::string, std::shared_ptr<Component>> &part) { return matches(part.second); });
}

void BoardView::StartAddComponent() {
	m_componentDraft = ComponentDraft{};
	m_componentDraft.body.side = m_current_side;
	m_componentDraft.body.revision = m_boardState.activeRevision;
	m_openAddComponentDialog = true;
	m_closeAddComponentDialog = false;
}

void BoardView::AddComponentDialog() {
	const bool opening = m_openAddComponentDialog;
	if (opening) {
		ImGui::OpenPopup("Add Component");
		m_openAddComponentDialog = false;
	}
	const ImVec2 display = ImGui::GetIO().DisplaySize;
	const float width = std::max(1.f, std::min(float(DPI(500)), display.x - DPI(16)));
	ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f),
	    ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.f), ImVec2(width, display.y));
	if (!ImGui::BeginPopupModal("Add Component", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
		return;
	if (m_closeAddComponentDialog || !m_validBoard) {
		m_closeAddComponentDialog = false;
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	auto &draft = m_componentDraft;
	ImGui::PushItemWidth(DPI(175));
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
	ImGui::Separator();
	int layout = static_cast<int>(draft.layout);
	if (ImGui::Combo("Pad layout", &layout, kLayouts, IM_ARRAYSIZE(kLayouts))) {
		draft.layout = static_cast<ComponentPadLayout>(layout);
		draft.firstPosition = 0;
		if (draft.layout == ComponentPadLayout::TwoRows) draft.pinCount = std::max(2, draft.pinCount);
		if (draft.layout == ComponentPadLayout::FourSides) draft.pinCount = std::max(4, draft.pinCount);
	}
	if (draft.layout == ComponentPadLayout::BallGrid) {
		ImGui::InputInt("Rows", &draft.rows);
		ImGui::InputInt("Columns", &draft.cols);
		ImGui::InputFloat("Ball pitch (mil)", &draft.ballPitch, 0.f, 0.f, "%.2f");
		ImGui::InputFloat("Ball diameter (mil)", &draft.ballDiameter, 0.f, 0.f, "%.2f");
		ImGui::InputFloat("Ball center to edge (mil)", &draft.margin, 0.f, 0.f, "%.2f");
		ImGui::Combo("A1 corner", &draft.firstPosition, kCorners, 4);
	} else {
		if (ImGui::BeginCombo("Starting dimensions", "Choose a package preset")) {
			for (const auto &preset : kPresets) {
				if (!ImGui::Selectable(preset.name)) continue;
				draft.layout = preset.layout;
				draft.pinCount = preset.count;
				draft.body.w = preset.width;
				draft.body.h = preset.height;
				draft.pitch = preset.pitch;
				draft.firstPosition = preset.layout == ComponentPadLayout::TwoRows ? 3 : 0;
			}
			ImGui::EndCombo();
		}
		ImGui::InputInt("Pad count", &draft.pinCount);
		ImGui::InputFloat("Body width (mil)", &draft.body.w, 0.f, 0.f, "%.2f");
		ImGui::InputFloat("Body height (mil)", &draft.body.h, 0.f, 0.f, "%.2f");
		if (draft.pinCount > 1) {
			ImGui::InputFloat("Pad pitch (mil)", &draft.pitch, 0.f, 0.f, "%.2f");
			if (draft.layout == ComponentPadLayout::Horizontal) {
				const char *positions[] = {"Left", "Right"};
				ImGui::Combo("First pad", &draft.firstPosition, positions, 2);
			} else if (draft.layout == ComponentPadLayout::Vertical) {
				const char *positions[] = {"Top", "Bottom"};
				ImGui::Combo("First pad", &draft.firstPosition, positions, 2);
			} else {
				ImGui::Combo("First pad corner", &draft.firstPosition, kCorners, 4);
			}
		}
		ImGui::InputText("First pad label", &draft.firstLabel);
	}
	ImGui::PopItemWidth();

	ComponentFootprint footprint;
	const char *error = BuildComponentFootprint(footprint);
	if (!error) {
		DrawDialogPreview(footprint);
		ImGui::Text("%zu pads  |  %.2f × %.2f mil body", footprint.pads.size(), footprint.body.w, footprint.body.h);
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
		m_pendingFootprint = std::move(footprint);
		m_componentPlacementError = nullptr;
		m_placingComponent = true;
		m_componentPlacementPressed = false;
		m_stickyTypeIdx = -1;
		m_stickyBoxSelecting = false;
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
	const auto &body = m_pendingFootprint.body;
	if (ImGui::SmallButton("Cancel")) {
		CancelComponentPlacement();
		return;
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Edit footprint")) {
		CancelComponentPlacement();
		m_openAddComponentDialog = true;
		return;
	}
	ImGui::SameLine();
	if (m_current_side != body.side) {
		if (ImGui::SmallButton(body.side == kBoardSideTop ? "Show top side" : "Show bottom side")) FlipBoard(1);
		ImGui::SameLine();
		ImGui::TextUnformatted("Switch to the component's side to place it.");
	} else if (m_componentPlacementError) {
		ImGui::TextColored(ImVec4(1.f, 0.67f, 0.36f, 1.f), "%s", m_componentPlacementError);
	} else {
		ImGui::Text("Click to place %s  |  Esc or right-click to cancel", body.name.c_str());
	}
}

void BoardView::CancelComponentPlacement() {
	if (m_placingComponent) m_needsRedraw = true;
	m_placingComponent = false;
	m_componentPlacementPressed = false;
	m_componentPlacementError = nullptr;
	m_pendingFootprint = ComponentFootprint{};
}

bool BoardView::HandleComponentPlacementInput() {
	if (!m_placingComponent) return false;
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
	const bool canPlace = hovered && m_current_side == m_pendingFootprint.body.side;
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_componentPlacementPressed = canPlace;
	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
		const bool clicked = m_componentPlacementPressed && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left);
		m_componentPlacementPressed = false;
		if (canPlace && clicked) PlaceComponent(ScreenToCoord(io.MousePos.x, io.MousePos.y));
	}
	return true;
}

void BoardView::DrawComponentPlacement() {
	if (!m_placingComponent || !ImGui::IsWindowHovered() || m_current_side != m_pendingFootprint.body.side)
		return;
	const ImVec2 mouse = ImGui::GetMousePos();
	const ImVec2 position = ScreenToCoord(mouse.x, mouse.y);
	// The board renderer caches its draw-list buffers, so draw the moving preview separately.
	const ImDrawList *boardDraw = ImGui::GetWindowDrawList();
	ImDrawList &overlay = *ImGui::GetForegroundDrawList();
	overlay.PushClipRect(boardDraw->GetClipRectMin(), boardDraw->GetClipRectMax(), true);
	DrawFootprint(overlay, m_pendingFootprint, m_scale, [&](float x, float y) {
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
	ComponentFootprint footprint = m_pendingFootprint;
	auto &body = footprint.body;
	if (ComponentNameInUse(body.name)) {
		m_componentPlacementError = "That reference designator is in use. Edit the footprint to change it.";
		return;
	}
	body.x = center.x;
	body.y = center.y;
	for (auto &pad : footprint.pads) {
		pad.x += center.x;
		pad.y += center.y;
	}
	// Store explicit pad positions for every layout, including BGA orientation.
	if (!m_boardState.CreateUserComponent(body, footprint.pads)) {
		m_componentPlacementError = "Could not save the component. Click to retry or edit the footprint.";
		return;
	}

	auto comp = MakeUserComponent(body);
	for (const auto &pad : footprint.pads) MakeUserComponentPin(comp, pad);
	auto refreshSearch = [this]() {
		searcher.setParts(m_board->Components());
		std::vector<std::string> names;
		for (const auto &part : m_board->Components()) names.push_back(part->name);
		scparts.setDictionary(names);
		m_needsRedraw = true;
	};
	auto insert = [this, comp, refreshSearch]() {
		m_board->Components().push_back(comp);
		auto &pins = m_board->Pins();
		pins.insert(pins.end(), comp->pins.begin(), comp->pins.end());
		refreshSearch();
	};
	insert();

	if (!body.revision.empty() && !m_boardState.activeRevision.empty() && body.revision != m_boardState.activeRevision)
		m_boardState.SetActiveRevision(body.revision);
	ClearAllHighlights();
	if (BoardElementIsVisible(comp)) {
		comp->visualmode = Component::CVMSelected;
		m_partHighlighted.push_back(comp);
	}
	PushCheckedUndo("Add " + body.name,
	    [this, comp, refreshSearch]() {
		    if (!m_boardState.RemoveUserComponentWithPins(comp->original_name)) return false;
		    ClearAllHighlights();
		    auto &pins = m_board->Pins();
		    pins.erase(std::remove_if(pins.begin(), pins.end(),
		        [&](const std::shared_ptr<Pin> &pin) { return pin->component == comp; }), pins.end());
		    auto &parts = m_board->Components();
		    parts.erase(std::remove(parts.begin(), parts.end(), comp), parts.end());
		    refreshSearch();
		    return true;
	    },
	    [this, footprint, comp, insert]() {
		    auto body = footprint.body;
		    if (ComponentNameInUse(body.name)) return false;
		    const auto &revisions = m_boardState.revisions;
		    if (std::find(revisions.begin(), revisions.end(), body.revision) == revisions.end()) body.revision.clear();
		    if (!m_boardState.CreateUserComponent(body, footprint.pads)) return false;
		    comp->revision = body.revision;
		    insert();
		    return true;
	    });
	CancelComponentPlacement();
}
