#include "platform.h"
#include "BoardView.h"
#include "LengthInputs.h"

#include <algorithm>
#include <cmath>

struct BoardView::ReferenceShapeState {
	bool window = false;
	bool placing = false;
	bool pressed = false;
	float widthMm = 5.f, heightMm = 5.f;
	int kind = 0;
	int64_t moveId = 0;
	std::string error;
};

bool BoardView::IsPlacingReferenceShape() const {
	return m_referenceShape && m_referenceShape->placing;
}

void BoardView::OpenReferenceShapeWindow() {
	if (!m_referenceShape) m_referenceShape = std::make_shared<ReferenceShapeState>();
	m_referenceShape->window = true;
}

void BoardView::ResetReferenceShapes() {
	if (!m_referenceShape) return;
	m_referenceShape->placing = false;
	m_referenceShape->pressed = false;
	m_referenceShape->moveId = 0;
	m_referenceShape->window = false;
	m_referenceShape->error.clear();
}

void BoardView::ReferenceShapeControls() {
	if (!m_referenceShape || !m_referenceShape->window) return;
	auto &rs = *m_referenceShape;
	if (ImGui::Begin("Reference Shapes", &rs.window, ImGuiWindowFlags_AlwaysAutoResize)) {
		const char *kinds[] = {"Rectangle", "Ellipse", "Circle"};
		ImGui::Combo("Shape", &rs.kind, kinds, 3);
		ImGui::InputFloat(rs.kind == 2 ? "Diameter (mm)" : "Width (mm)", &rs.widthMm, 0.f, 0.f, "%.3f");
		if (rs.kind != 2)
			ImGui::InputFloat("Height (mm)", &rs.heightMm, 0.f, 0.f, "%.3f");
		const float height = rs.kind == 2 ? rs.widthMm : rs.heightMm;
		bool valid = std::isfinite(rs.widthMm) && std::isfinite(height) &&
		             rs.widthMm > 0 && height > 0 && rs.widthMm <= 25400 && height <= 25400;
		ImGui::BeginDisabled(!valid || HasActiveBoardMode());
		if (ImGui::Button("Place shape")) {
			ClearStickyModes();
			rs.moveId = 0;
			rs.placing = true;
			rs.pressed = false;
			rs.error.clear();
			rs.window = false;
		}
		ImGui::EndDisabled();
		if (!rs.error.empty()) ImGui::TextUnformatted(rs.error.c_str());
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
				rs.moveId = id;
				if (m_current_side != shape.side) FlipBoard(1);
				rs.placing = true;
				rs.pressed = false;
				rs.error.clear();
				rs.window = false;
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
					rs.error = "Could not delete shape.";
				}
				break;
			}
		}
	}
	ImGui::End();
}

bool BoardView::HandleReferenceShapeInput() {
	if (!m_referenceShape || !m_referenceShape->placing) return false;
	auto &rs = *m_referenceShape;
	const bool hovered = ImGui::IsWindowHovered();
	if ((ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) ||
	    (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
		rs.placing = false;
		rs.pressed = false;
		rs.moveId = 0;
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
	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) rs.pressed = hovered;
	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
		bool place = hovered && rs.pressed && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < io.MouseDragThreshold * io.MouseDragThreshold;
		rs.pressed = false;
		if (place) {
			BoardState::ReferenceShape shape;
			BoardState::ReferenceShape previous{};
			const bool moving = rs.moveId != 0;
			if (moving) {
				const auto found = m_boardState.referenceShapes.find(rs.moveId);
				if (found == m_boardState.referenceShapes.end()) {
					rs.placing = false;
					rs.moveId = 0;
					return true;
				}
				previous = found->second;
				shape = previous;
				shape.side = m_current_side;
			} else {
				shape.width = rs.widthMm / LengthInputs::MmPerMil;
				shape.height = (rs.kind == 2 ? rs.widthMm : rs.heightMm) / LengthInputs::MmPerMil;
				shape.ellipse = rs.kind != 0;
				shape.side = m_current_side;
			}
			const auto pos = DaughterboardMouseCoord(io.MousePos);
			shape.x = pos.x;
			shape.y = pos.y;
			int64_t id = rs.moveId;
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
				rs.placing = false;
				rs.moveId = 0;
				m_needsRedraw = true;
			} else {
				rs.error = "Could not save shape.";
				rs.window = true;
				rs.placing = false;
				rs.moveId = 0;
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
	const bool placing = m_referenceShape && m_referenceShape->placing;
	const int64_t moveId = m_referenceShape ? m_referenceShape->moveId : 0;
	for (const auto &entry : m_boardState.referenceShapes)
		if (entry.second.side == m_current_side && (!placing || entry.first != moveId))
			drawShape(entry.second, draw);
	if (!placing || !ImGui::IsWindowHovered()) return;
	auto &rs = *m_referenceShape;
	BoardState::ReferenceShape preview;
	if (rs.moveId) {
		const auto found = m_boardState.referenceShapes.find(rs.moveId);
		if (found == m_boardState.referenceShapes.end()) {
			rs.placing = false;
			rs.moveId = 0;
			return;
		}
		preview = found->second;
	} else {
		preview.width = rs.widthMm / LengthInputs::MmPerMil;
		preview.height = (rs.kind == 2 ? rs.widthMm : rs.heightMm) / LengthInputs::MmPerMil;
		preview.ellipse = rs.kind != 0;
	}
	const auto pos = DaughterboardMouseCoord(ImGui::GetMousePos());
	preview.x = pos.x;
	preview.y = pos.y;
	drawShape(preview, draw);
}
