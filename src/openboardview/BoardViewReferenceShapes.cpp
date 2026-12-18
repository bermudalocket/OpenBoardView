#include "platform.h"
#include "BoardView.h"
#include "LengthInputs.h"

#include <algorithm>
#include <cmath>

void BoardView::ReferenceShapeControls() {
	if (!m_referenceShapeWindow) return;
	if (ImGui::Begin("Reference Shapes", &m_referenceShapeWindow, ImGuiWindowFlags_AlwaysAutoResize)) {
		const char *kinds[] = {"Rectangle", "Ellipse", "Circle"};
		ImGui::Combo("Shape", &m_referenceKind, kinds, 3);
		ImGui::InputFloat(m_referenceKind == 2 ? "Diameter (mm)" : "Width (mm)", &m_referenceWidthMm, 0.f, 0.f, "%.3f");
		if (m_referenceKind != 2)
			ImGui::InputFloat("Height (mm)", &m_referenceHeightMm, 0.f, 0.f, "%.3f");
		const float height = m_referenceKind == 2 ? m_referenceWidthMm : m_referenceHeightMm;
		bool valid = std::isfinite(m_referenceWidthMm) && std::isfinite(height) &&
		             m_referenceWidthMm > 0 && height > 0 && m_referenceWidthMm <= 25400 && height <= 25400;
		ImGui::BeginDisabled(!valid || HasActiveBoardMode());
		if (ImGui::Button("Place shape")) {
			ClearStickyModes();
			m_referenceMoveId = 0;
			m_placingReferenceShape = true;
			m_referenceShapePressed = false;
			m_referenceError.clear();
			m_referenceShapeWindow = false;
		}
		ImGui::EndDisabled();
		if (!m_referenceError.empty()) ImGui::TextUnformatted(m_referenceError.c_str());
		ImGui::Separator();
		for (auto it = m_boardState.referenceShapes.begin(); it != m_boardState.referenceShapes.end(); ++it) {
			const auto id = it->first;
			const auto shape = it->second;
			ImGui::PushID(static_cast<int>(id));
			ImGui::Text("#%lld  %s  %.3f x %.3f mm  %s", static_cast<long long>(id),
			            shape.ellipse ? "Ellipse" : "Rectangle", shape.width * LengthInputs::MmPerMil, shape.height * LengthInputs::MmPerMil,
			            shape.side == kBoardSideBottom ? "Bottom" : "Top");
			ImGui::SameLine();
			ImGui::BeginDisabled(HasActiveBoardMode());
			if (ImGui::Button("Move")) {
				ClearStickyModes();
				m_referenceMoveId = id;
				if (m_current_side != shape.side) FlipBoard(1);
				m_placingReferenceShape = true;
				m_referenceShapePressed = false;
				m_referenceError.clear();
				m_referenceShapeWindow = false;
			}
			ImGui::SameLine();
			bool remove = ImGui::Button("Delete");
			ImGui::EndDisabled();
			ImGui::PopID();
			if (remove) {
				auto doDelete = [this, id]() {
					const bool ok = m_boardState.DeleteReferenceShape(id);
					if (ok) m_needsRedraw = true;
					return ok;
				};
				if (doDelete()) {
					PushCheckedUndo("Delete reference shape",
					    [this, id, shape]() {
						    int64_t savedId = id;
						    const bool ok = m_boardState.SaveReferenceShape(savedId, shape);
						    if (ok) m_needsRedraw = true;
						    return ok;
					    },
					    doDelete);
				} else {
					m_referenceError = "Could not delete shape.";
				}
				break;
			}
		}
	}
	ImGui::End();
}

bool BoardView::HandleReferenceShapeInput() {
	if (!m_placingReferenceShape) return false;
	const bool hovered = ImGui::IsWindowHovered();
	if ((ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) ||
	    (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
		m_placingReferenceShape = false;
		m_referenceShapePressed = false;
		m_referenceMoveId = 0;
		return true;
	}
	const ImGuiIO &io = ImGui::GetIO();
	if (hovered) {
		if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
			const auto drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Middle);
			const auto delta = ScreenToCoord(drag.x, drag.y, 0.f);
			m_dx += delta.x;
			m_dy += delta.y;
			ImGui::ResetMouseDragDelta(ImGuiMouseButton_Middle);
			m_needsRedraw = true;
		}
		if (io.MouseWheel != 0.f) Zoom(io.MousePos.x, io.MousePos.y, io.MouseWheel * config.zoomFactor);
	}
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_referenceShapePressed = hovered;
	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
		bool place = hovered && m_referenceShapePressed && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < io.MouseDragThreshold * io.MouseDragThreshold;
		m_referenceShapePressed = false;
		if (place) {
			BoardState::ReferenceShape shape;
			BoardState::ReferenceShape previous{};
			const bool moving = m_referenceMoveId != 0;
			if (moving) {
				const auto found = m_boardState.referenceShapes.find(m_referenceMoveId);
				if (found == m_boardState.referenceShapes.end()) {
					m_placingReferenceShape = false;
					m_referenceMoveId = 0;
					return true;
				}
				previous = found->second;
				shape = previous;
				shape.side = m_current_side;
			} else {
				shape.width = m_referenceWidthMm / LengthInputs::MmPerMil;
				shape.height = (m_referenceKind == 2 ? m_referenceWidthMm : m_referenceHeightMm) / LengthInputs::MmPerMil;
				shape.ellipse = m_referenceKind != 0;
				shape.side = m_current_side;
			}
			const auto pos = DaughterboardMouseCoord(io.MousePos);
			shape.x = pos.x;
			shape.y = pos.y;
			int64_t id = m_referenceMoveId;
			if (m_boardState.SaveReferenceShape(id, shape)) {
				auto saveShape = [this, id](const BoardState::ReferenceShape &s) {
					int64_t savedId = id;
					const bool ok = m_boardState.SaveReferenceShape(savedId, s);
					if (ok) m_needsRedraw = true;
					return ok;
				};
				PushCheckedUndo(moving ? "Move reference shape" : "Add reference shape",
				    [this, id, moving, previous, saveShape]() {
					    if (moving) return saveShape(previous);
					    const bool ok = m_boardState.DeleteReferenceShape(id);
					    if (ok) m_needsRedraw = true;
					    return ok;
				    },
				    [shape, saveShape]() { return saveShape(shape); });
				m_placingReferenceShape = false;
				m_referenceMoveId = 0;
				m_needsRedraw = true;
			} else {
				m_referenceError = "Could not save shape.";
				m_referenceShapeWindow = true;
				m_placingReferenceShape = false;
				m_referenceMoveId = 0;
			}
		}
	}
	return true;
}

void BoardView::DrawReferenceShapes() {
	auto drawShape = [&](const BoardState::ReferenceShape &shape, ImDrawList *draw) {
		ImVec2 points[64];
		int count = shape.ellipse ? 64 : 4;
		for (int i = 0; i < count; ++i) {
			float x, y;
			if (shape.ellipse) {
				float angle = 6.28318530718f * i / count;
				x = std::cos(angle);
				y = std::sin(angle);
			} else {
				const float xs[] = {-1, 1, 1, -1};
				const float ys[] = {-1, -1, 1, 1};
				x = xs[i];
				y = ys[i];
			}
			points[i] = CoordToScreen(DaughterboardOutlineX(shape.x + x * shape.width * 0.5f), shape.y + y * shape.height * 0.5f);
		}
		draw->AddPolyline(points, count, IM_COL32(255, 205, 70, 230), ImDrawFlags_Closed, 2.f);
	};
	auto *draw = ImGui::GetWindowDrawList();
	for (const auto &entry : m_boardState.referenceShapes)
		if (entry.second.side == m_current_side && (!m_placingReferenceShape || entry.first != m_referenceMoveId))
			drawShape(entry.second, draw);
	if (!m_placingReferenceShape || !ImGui::IsWindowHovered()) return;
	BoardState::ReferenceShape preview;
	if (m_referenceMoveId) {
		const auto found = m_boardState.referenceShapes.find(m_referenceMoveId);
		if (found == m_boardState.referenceShapes.end()) {
			m_placingReferenceShape = false;
			m_referenceMoveId = 0;
			return;
		}
		preview = found->second;
	} else {
		preview.width = m_referenceWidthMm / LengthInputs::MmPerMil;
		preview.height = (m_referenceKind == 2 ? m_referenceWidthMm : m_referenceHeightMm) / LengthInputs::MmPerMil;
		preview.ellipse = m_referenceKind != 0;
	}
	const auto pos = DaughterboardMouseCoord(ImGui::GetMousePos());
	preview.x = pos.x;
	preview.y = pos.y;
	drawShape(preview, draw);
}
