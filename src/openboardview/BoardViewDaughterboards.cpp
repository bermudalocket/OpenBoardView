#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>

namespace {
bool ParseOutline(const char *json, BoardState::DaughterboardOutline &vertices) {
	if (!json) return false;
	auto take = [&](char token) {
		while (*json == ' ' || *json == '\t' || *json == '\r' || *json == '\n') ++json;
		if (*json != token) return false;
		if (token != '\0') ++json;
		return true;
	};
	auto readNumber = [&](float &value) {
		while (*json == ' ' || *json == '\t' || *json == '\r' || *json == '\n') ++json;
		const char *start = json;
		auto readDigits = [&]() {
			const char *digits = json;
			while (*json >= '0' && *json <= '9') ++json;
			return json != digits;
		};
		if (*json == '-') ++json;
		if (*json == '0') ++json;
		else if (!readDigits()) return false;
		if (*json == '.') {
			++json;
			if (!readDigits()) return false;
		}
		if (*json == 'e' || *json == 'E') {
			++json;
			if (*json == '+' || *json == '-') ++json;
			if (!readDigits()) return false;
		}
		std::istringstream input(std::string(start, json));
		input.imbue(std::locale::classic());
		return bool(input >> value) && std::isfinite(value);
	};
	if (!take('[')) return false;
	do {
		BoardState::OutlineVertex vertex;
		if (!take('[') || !readNumber(vertex.x) || !take(',') || !readNumber(vertex.y) || !take(']'))
			return false;
		vertices.push_back(vertex);
	} while (take(','));
	if (!take(']') || !take('\0')) return false;
	if (vertices.size() > 1 && vertices.front().x == vertices.back().x && vertices.front().y == vertices.back().y)
		vertices.pop_back();
	return vertices.size() >= 3;
}

bool OutlineHasArea(const BoardState::DaughterboardOutline &vertices) {
	if (vertices.size() < 3) return false;
	const auto &origin = vertices.front();
	double twiceArea = 0;
	for (size_t i = 1; i + 1 < vertices.size(); ++i) {
		const auto &a = vertices[i];
		const auto &b = vertices[i + 1];
		twiceArea += (double(a.x) - origin.x) * (double(b.y) - origin.y) -
		             (double(a.y) - origin.y) * (double(b.x) - origin.x);
	}
	return std::isfinite(twiceArea) && twiceArea != 0;
}
} // namespace

void BoardView::DaughterboardOutlineMenu() {
	if (!ImGui::BeginMenu("Daughterboard Outlines")) return;

	const bool busy = m_placingComponent || m_placingReferenceShape || m_componentMoveActive || m_padMoveActive ||
	    m_dragging_token != 0 || m_stickyBoxSelecting;
	const bool editing = m_drawingDaughterboardOutline || m_transformingDaughterboardOutline;
	ImGui::BeginDisabled(busy || editing);
	if (ImGui::MenuItem("Draw outline")) {
		m_drawingDaughterboardOutline = true;
		m_padConnectionStart.reset();
		m_undoRedoError.clear();
	}
	if (ImGui::MenuItem("Paste JSON outline")) {
		BoardState::DaughterboardOutline vertices;
		if (ParseOutline(ImGui::GetClipboardText(), vertices) && OutlineHasArea(vertices)) {
			m_daughterboardOutlineDraft = std::move(vertices);
			m_transformingDaughterboardOutline = true;
			m_padConnectionStart.reset();
			m_undoRedoError.clear();
		} else {
			m_undoRedoError = "Copy a JSON list of [x, y] vertices enclosing an area, then paste it again.";
		}
	}
	ImGui::EndDisabled();

	if (ImGui::BeginMenu("Move or resize outline", !busy && !editing && !m_boardState.daughterboardOutlines.empty())) {
		for (const auto &entry : m_boardState.daughterboardOutlines) {
			const std::string label = "Outline " + std::to_string(entry.first);
			if (ImGui::MenuItem(label.c_str())) {
				m_editingDaughterboardOutline = entry.first;
				m_daughterboardOutlineDraft = entry.second;
				m_transformingDaughterboardOutline = true;
				m_padConnectionStart.reset();
				m_undoRedoError.clear();
			}
			if (ImGui::IsItemHovered()) m_hoveredDaughterboardOutline = entry.first;
		}
		ImGui::EndMenu();
	}

	int64_t removeId = 0;
	if (ImGui::BeginMenu("Remove outline", !busy && !editing &&
	                     !m_boardState.daughterboardOutlines.empty())) {
		for (const auto &entry : m_boardState.daughterboardOutlines) {
			const std::string label = "Outline " + std::to_string(entry.first);
			if (ImGui::MenuItem(label.c_str())) removeId = entry.first;
			if (ImGui::IsItemHovered()) m_hoveredDaughterboardOutline = entry.first;
		}
		ImGui::EndMenu();
	}
	ImGui::EndMenu();

	if (removeId) {
		const auto outline = m_boardState.daughterboardOutlines.at(removeId);
		auto remove = [this, removeId]() { return m_boardState.DeleteDaughterboardOutline(removeId); };
		if (remove()) {
			PushCheckedUndo("remove daughterboard outline", [this, removeId, outline]() {
				auto id = removeId;
				return m_boardState.SaveDaughterboardOutline(id, outline);
			}, remove);
		} else {
			m_undoRedoError = "Could not remove the daughterboard outline.";
		}
	}
}

void BoardView::CancelDaughterboardOutline() {
	m_drawingDaughterboardOutline = false;
	m_transformingDaughterboardOutline = false;
	m_editingDaughterboardOutline = 0;
	m_outlineDragHandle = 0;
	m_outlineDragVertices.clear();
	m_daughterboardOutlineDraft.clear();
}

void BoardView::FinishDaughterboardOutline() {
	const auto &draft = m_daughterboardOutlineDraft;
	if (!OutlineHasArea(draft)) {
		m_undoRedoError = "The outline needs to enclose an area.";
		return;
	}

	int64_t id = m_editingDaughterboardOutline;
	const auto existing = m_boardState.daughterboardOutlines.find(id);
	if (id && existing == m_boardState.daughterboardOutlines.end()) {
		CancelDaughterboardOutline();
		m_undoRedoError = "The outline was removed before the changes were applied.";
		return;
	}
	const auto original = id ? existing->second : BoardState::DaughterboardOutline{};
	if (!m_boardState.SaveDaughterboardOutline(id, draft)) {
		m_undoRedoError = "Could not save the daughterboard outline. You can retry.";
		return;
	}
	auto save = [this, id](const BoardState::DaughterboardOutline &outline) {
		auto savedId = id;
		return m_boardState.SaveDaughterboardOutline(savedId, outline);
	};
	PushCheckedUndo(original.empty() ? "add daughterboard outline" : "transform daughterboard outline",
	                [this, id, original, save]() {
		                return original.empty() ? m_boardState.DeleteDaughterboardOutline(id) : save(original);
	                }, [draft, save]() { return save(draft); });
	m_undoRedoError.clear();
	CancelDaughterboardOutline();
}

float BoardView::DaughterboardOutlineX(float x) const {
	return (m_daughterboardMirrored ? -x : x) + m_daughterboardMirrorOffset;
}

void BoardView::HandleDaughterboardOutlineInput() {
	if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) return;
	if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
		CancelDaughterboardOutline();
		m_undoRedoError.clear();
		return;
	}
	if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) {
		if (!m_outlineDragHandle) FinishDaughterboardOutline();
		return;
	}

	const bool boardHovered = ImGui::IsWindowHovered();
	auto &draft = m_daughterboardOutlineDraft;
	if (m_drawingDaughterboardOutline && !draft.empty() && (ImGui::IsKeyPressed(ImGuiKey_Backspace) ||
	                       (boardHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)))) {
		draft.pop_back();
		m_undoRedoError.clear();
	}
	if (!boardHovered && !m_outlineDragHandle) return;

	const auto &io = ImGui::GetIO();
	const auto mouse = io.MousePos;
	if (!m_outlineDragHandle && io.MouseWheel != 0.f) Zoom(mouse.x, mouse.y, io.MouseWheel * config.zoomFactor);
	if (!m_outlineDragHandle && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
		const auto delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Middle);
		const auto offset = ScreenToCoord(delta.x, delta.y, 0.f);
		m_dx += offset.x;
		m_dy += offset.y;
		ImGui::ResetMouseDragDelta(ImGuiMouseButton_Middle);
		m_needsRedraw = true;
	}
	if (m_transformingDaughterboardOutline) {
		HandleDaughterboardTransform();
		return;
	}
	// Finish on release so the closing click is consumed by drawing mode.
	if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left)) return;
	const auto drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
	if (drag.x != 0.f || drag.y != 0.f) return;

	if (draft.size() >= 3) {
		const auto &first = draft.front();
		const auto start = CoordToScreen(DaughterboardOutlineX(first.x), first.y);
		if (std::hypot(mouse.x - start.x, mouse.y - start.y) <= DPIF(8.f)) {
			FinishDaughterboardOutline();
			return;
		}
	}
	const auto point = DaughterboardMouseCoord(mouse);
	const float x = point.x;
	if (!std::isfinite(x) || !std::isfinite(point.y)) return;
	if (std::any_of(draft.begin(), draft.end(), [&](const BoardState::OutlineVertex &vertex) {
		return vertex.x == x && vertex.y == point.y;
	})) return;
	draft.push_back({x, point.y});
	m_undoRedoError.clear();
}

std::pair<ImVec2, ImVec2> BoardView::DaughterboardTransformHandles(
    const BoardState::DaughterboardOutline &vertices) const {
	ImVec2 low(vertices.front().x, vertices.front().y), high = low;
	for (const auto &vertex : vertices) {
		low.x = std::min(low.x, vertex.x);
		low.y = std::min(low.y, vertex.y);
		high.x = std::max(high.x, vertex.x);
		high.y = std::max(high.y, vertex.y);
	}
	return {ImVec2(float((double(low.x) + high.x) * .5), float((double(low.y) + high.y) * .5)), high};
}

ImVec2 BoardView::DaughterboardMouseCoord(ImVec2 mouse) {
	auto point = ScreenToCoord(mouse.x, mouse.y);
	point.x = (m_daughterboardMirrored ? -1.f : 1.f) * (point.x - m_daughterboardMirrorOffset);
	return point;
}

void BoardView::HandleDaughterboardTransform() {
	const auto mouse = ImGui::GetMousePos();
	auto &draft = m_daughterboardOutlineDraft;
	if (!m_outlineDragHandle && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
		const auto handles = DaughterboardTransformHandles(draft);
		auto hit = [&](ImVec2 vertex) {
			const auto screen = CoordToScreen(DaughterboardOutlineX(vertex.x), vertex.y);
			return std::hypot(mouse.x - screen.x, mouse.y - screen.y) <= DPIF(8.f);
		};
		if (hit(handles.second)) m_outlineDragHandle = 2;
		else if (hit(handles.first)) m_outlineDragHandle = 1;
		if (m_outlineDragHandle) {
			m_outlineDragStart = DaughterboardMouseCoord(mouse);
			m_outlineDragVertices = draft;
		}
	}
	if (!m_outlineDragHandle) return;

	const auto position = DaughterboardMouseCoord(mouse);
	const double dx = double(position.x) - m_outlineDragStart.x;
	const double dy = double(position.y) - m_outlineDragStart.y;
	const auto handles = DaughterboardTransformHandles(m_outlineDragVertices);
	const auto center = handles.first;
	const double width = double(handles.second.x) - center.x;
	const double height = double(handles.second.y) - center.y;
	const bool resize = m_outlineDragHandle == 2;
	const double scale = resize ? std::max(.001, 1 + (dx * width + dy * height) / (width * width + height * height)) : 1.;
	for (size_t i = 0; i < draft.size(); ++i) {
		const auto &vertex = m_outlineDragVertices[i];
		draft[i].x = float(center.x + (double(vertex.x) - center.x) * scale + (resize ? 0. : dx));
		draft[i].y = float(center.y + (double(vertex.y) - center.y) * scale + (resize ? 0. : dy));
	}
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
		m_outlineDragHandle = 0;
		m_outlineDragVertices.clear();
	}
}

void BoardView::DrawDaughterboardOutlines(ImDrawList *draw) {
	const ImU32 accent = IM_COL32(255, 176, 60, 255);
	const float thickness = m_colors.boardOutlineThickness;
	auto screen = [this](const BoardState::OutlineVertex &vertex) {
		return CoordToScreen(DaughterboardOutlineX(vertex.x), vertex.y);
	};
	for (const auto &entry : m_boardState.daughterboardOutlines) {
		if (entry.first == m_editingDaughterboardOutline) continue;
		const auto &vertices = entry.second;
		const bool hovered = m_hoveredDaughterboardOutline == entry.first;
		const ImU32 color = hovered ? accent : m_colors.boardOutlineColor;
		auto previous = screen(vertices.back());
		for (const auto &vertex : vertices) {
			const auto point = screen(vertex);
			draw->AddLine(previous, point, color, hovered ? thickness + DPIF(2.f) : thickness);
			previous = point;
		}
	}
	const auto &draft = m_daughterboardOutlineDraft;
	if (draft.empty()) return;
	if (m_transformingDaughterboardOutline) {
		auto previous = screen(draft.back());
		for (const auto &vertex : draft) {
			const auto point = screen(vertex);
			draw->AddLine(previous, point, accent, thickness);
			previous = point;
		}
		const auto handles = DaughterboardTransformHandles(m_daughterboardOutlineDraft);
		const auto center = CoordToScreen(DaughterboardOutlineX(handles.first.x), handles.first.y);
		const auto corner = CoordToScreen(DaughterboardOutlineX(handles.second.x), handles.second.y);
		const float radius = DPIF(5.f);
		draw->AddCircleFilled(center, radius, accent);
		draw->AddRectFilled(ImVec2(corner.x - radius, corner.y - radius),
		                    ImVec2(corner.x + radius, corner.y + radius), accent);
		return;
	}
	auto previous = screen(draft.front());
	draw->AddCircleFilled(previous, DPIF(4.f), accent);
	for (size_t i = 1; i < draft.size(); ++i) {
		const auto point = screen(draft[i]);
		draw->AddLine(previous, point, accent, thickness);
		draw->AddCircleFilled(point, DPIF(2.5f), accent);
		previous = point;
	}
	if (ImGui::IsWindowHovered()) {
		auto target = ImGui::GetMousePos();
		const auto start = screen(draft.front());
		if (draft.size() >= 3 && std::hypot(target.x - start.x, target.y - start.y) <= DPIF(8.f)) {
			target = start;
			draw->AddCircle(start, DPIF(8.f), accent);
		}
		draw->AddLine(previous, target, accent, thickness);
	}
}

void BoardView::ShowDaughterboardDrawingControls() {
	ImGui::SetNextWindowPos(ImVec2(m_sidebar_width + DPIF(12.f), m_menu_height + DPIF(12.f)));
	ImGui::Begin("##daughterboardDrawing", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
	             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
	             ImGuiWindowFlags_NoFocusOnAppearing);
	if (m_transformingDaughterboardOutline) {
		ImGui::TextUnformatted("Drag the circle to move or the square to resize.");
		ImGui::BeginDisabled(m_outlineDragHandle != 0);
		if (ImGui::Button("Apply")) FinishDaughterboardOutline();
		ImGui::SameLine();
		if (ImGui::Button("Center in view")) {
			const auto center = DaughterboardTransformHandles(m_daughterboardOutlineDraft).first;
			const auto target = DaughterboardMouseCoord(ImVec2(m_sidebar_width + m_board_surface.x * .5f,
			                                                  m_menu_height + m_board_surface.y * .5f));
			for (auto &vertex : m_daughterboardOutlineDraft) {
				vertex.x = float(double(vertex.x) - center.x + target.x);
				vertex.y = float(double(vertex.y) - center.y + target.y);
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) {
			CancelDaughterboardOutline();
			m_undoRedoError.clear();
		}
		ImGui::End();
		return;
	}
	ImGui::TextUnformatted("Click to add corners. Click the first corner to close.");
	ImGui::BeginDisabled(m_daughterboardOutlineDraft.size() < 3);
	if (ImGui::Button("Finish")) FinishDaughterboardOutline();
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_daughterboardOutlineDraft.empty());
	if (ImGui::Button("Remove last corner")) {
		m_daughterboardOutlineDraft.pop_back();
		m_undoRedoError.clear();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Cancel")) {
		CancelDaughterboardOutline();
		m_undoRedoError.clear();
	}
	ImGui::End();
}
