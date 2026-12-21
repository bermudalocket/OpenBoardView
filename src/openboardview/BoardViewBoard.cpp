#include "platform.h" // Should be kept first
#include "LengthInputs.h"
#include "BoardView.h"
#include "Board.h"
#include "BRDBoard.h"
#include "FileFormats/BRDFileBase.h"
#include "GUI/DPI.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {
constexpr float kMinBoardSizeMils = 1.f;
constexpr float kMaxBoardSizeMils = 1000000.f;
constexpr float kBoundsEpsilonMils = 1e-3f;

BoardState::BoardOutlineBounds ComputeBoundsFromGeometry(
    const std::vector<Point> &points,
    const std::vector<std::pair<Point, Point>> &segments) {
	float minX = FLT_MAX, maxX = -FLT_MAX, minY = FLT_MAX, maxY = -FLT_MAX;
	auto include = [&](const Point &p) {
		if (p.x < minX) minX = p.x;
		if (p.x > maxX) maxX = p.x;
		if (p.y < minY) minY = p.y;
		if (p.y > maxY) maxY = p.y;
	};
	for (const auto &p : points) include(p);
	for (const auto &s : segments) {
		include(s.first);
		include(s.second);
	}
	BoardState::BoardOutlineBounds bounds;
	if (maxX > minX && maxY > minY && std::isfinite(minX) && std::isfinite(maxX) &&
	    std::isfinite(minY) && std::isfinite(maxY)) {
		bounds.valid = true;
		bounds.minX = minX;
		bounds.minY = minY;
		bounds.maxX = maxX;
		bounds.maxY = maxY;
	}
	return bounds;
}

BoardState::BoardOutlineBounds ComputeBoardBounds(Board &board) {
	float minX = FLT_MAX, maxX = -FLT_MAX, minY = FLT_MAX, maxY = -FLT_MAX;
	auto include = [&](const Point &p) {
		if (p.x < minX) minX = p.x;
		if (p.x > maxX) maxX = p.x;
		if (p.y < minY) minY = p.y;
		if (p.y > maxY) maxY = p.y;
	};
	for (const auto &pa : board.OutlinePoints()) include(*pa);
	for (const auto &s : board.OutlineSegments()) {
		include(s.first);
		include(s.second);
	}
	BoardState::BoardOutlineBounds bounds;
	if (maxX > minX && maxY > minY && std::isfinite(minX) && std::isfinite(maxX) &&
	    std::isfinite(minY) && std::isfinite(maxY)) {
		bounds.valid = true;
		bounds.minX = minX;
		bounds.minY = minY;
		bounds.maxX = maxX;
		bounds.maxY = maxY;
	}
	return bounds;
}

bool BoundsNearlyEqual(const BoardState::BoardOutlineBounds &a, const BoardState::BoardOutlineBounds &b) {
	if (!a.valid && !b.valid) return true;
	if (a.valid != b.valid) return false;
	return std::fabs(a.minX - b.minX) <= kBoundsEpsilonMils &&
	       std::fabs(a.minY - b.minY) <= kBoundsEpsilonMils &&
	       std::fabs(a.maxX - b.maxX) <= kBoundsEpsilonMils &&
	       std::fabs(a.maxY - b.maxY) <= kBoundsEpsilonMils;
}

bool BoardDimensionsInRange(const BoardState::BoardOutlineBounds &bounds) {
	return bounds.IsValid() &&
	       bounds.Width() >= kMinBoardSizeMils && bounds.Width() <= kMaxBoardSizeMils &&
	       bounds.Height() >= kMinBoardSizeMils && bounds.Height() <= kMaxBoardSizeMils;
}

BoardState::BoardOutlineBounds TransformBoundsX(const BoardState::BoardOutlineBounds &bounds,
                                                bool mirrored, float mirrorOffset, bool toDisplay) {
	if (!bounds.IsValid()) return {};
	BoardState::BoardOutlineBounds out = bounds;
	if (mirrored) {
		out.minX = mirrorOffset - bounds.maxX;
		out.maxX = mirrorOffset - bounds.minX;
	} else {
		const float shift = toDisplay ? mirrorOffset : -mirrorOffset;
		out.minX = bounds.minX + shift;
		out.maxX = bounds.maxX + shift;
	}
	return out.IsValid() ? out : BoardState::BoardOutlineBounds{};
}

void DrawDashedPreviewLine(ImDrawList *draw, ImVec2 a, ImVec2 b, ImU32 color, float thickness) {
	const double dx = double(b.x) - a.x;
	const double dy = double(b.y) - a.y;
	const double total = std::hypot(dx, dy);
	if (total < 1.0 || !std::isfinite(total)) return;
	const double nx = dx / total, ny = dy / total;
	double begin = 0.0, end = total;
	auto clipAxis = [&](double start, double dir, double low, double high) {
		if (dir == 0.0) return start >= low && start <= high;
		double near = (low - start) / dir;
		double far = (high - start) / dir;
		if (far < near) std::swap(near, far);
		begin = std::max(begin, near);
		end = std::min(end, far);
		return begin < end;
	};
	const ImVec2 low = draw->GetClipRectMin();
	const ImVec2 high = draw->GetClipRectMax();
	const float margin = thickness + 2.f;
	if (!clipAxis(a.x, nx, low.x - margin, high.x + margin) ||
	    !clipAxis(a.y, ny, low.y - margin, high.y + margin)) return;
	const double dash = DPIF(8.f);
	const double gap = DPIF(5.f);
	const double period = dash + gap;
	double pos = std::floor(begin / period) * period;
	for (; pos < end; pos += period) {
		const double segStart = std::max(begin, pos);
		const double segEnd = std::min(end, pos + dash);
		if (segEnd <= segStart) continue;
		draw->AddLine(
		    ImVec2(static_cast<float>(a.x + nx * segStart), static_cast<float>(a.y + ny * segStart)),
		    ImVec2(static_cast<float>(a.x + nx * segEnd), static_cast<float>(a.y + ny * segEnd)),
		    color, thickness);
	}
}
} // namespace

struct BoardView::BoardResizeState {
	bool window = false;
	int mode = 0; // 0 = Dimensions & Anchor, 1 = Adjust Edges
	float widthMm = 0.f;
	float heightMm = 0.f;
	bool lockAspect = false;
	float aspectRatio = 1.f;
	int anchorX = 0; // -1 = Left, 0 = Center, +1 = Right
	int anchorY = 0; // -1 = Bottom, 0 = Center, +1 = Top
	float edgeLeftMm = 0.f;
	float edgeRightMm = 0.f;
	float edgeBottomMm = 0.f;
	float edgeTopMm = 0.f;
	BoardState::BoardOutlineBounds baseDisplayBounds;
	BoardState::BoardOutlineBounds previewDisplayBounds;
	bool syncedMirrored = false;
	float syncedMirrorOffset = 0.f;
	std::string error;

	void SyncFrom(const BoardState::BoardOutlineBounds &displayBounds, bool mirrored, float mirrorOffset) {
		baseDisplayBounds = displayBounds;
		previewDisplayBounds = displayBounds;
		syncedMirrored = mirrored;
		syncedMirrorOffset = mirrorOffset;
		widthMm = displayBounds.IsValid() ? displayBounds.Width() * LengthInputs::MmPerMil : 0.f;
		heightMm = displayBounds.IsValid() ? displayBounds.Height() * LengthInputs::MmPerMil : 0.f;
		if (heightMm > 0.f && widthMm > 0.f) aspectRatio = widthMm / heightMm;
		edgeLeftMm = 0.f;
		edgeRightMm = 0.f;
		edgeBottomMm = 0.f;
		edgeTopMm = 0.f;
		error.clear();
	}

	void SyncEdgesFromPreview() {
		if (!baseDisplayBounds.IsValid() || !previewDisplayBounds.IsValid()) return;
		edgeLeftMm = (baseDisplayBounds.minX - previewDisplayBounds.minX) * LengthInputs::MmPerMil;
		edgeRightMm = (previewDisplayBounds.maxX - baseDisplayBounds.maxX) * LengthInputs::MmPerMil;
		edgeBottomMm = (baseDisplayBounds.minY - previewDisplayBounds.minY) * LengthInputs::MmPerMil;
		edgeTopMm = (previewDisplayBounds.maxY - baseDisplayBounds.maxY) * LengthInputs::MmPerMil;
	}

	void UpdateFromDimensions() {
		const float wMils = widthMm / LengthInputs::MmPerMil;
		const float hMils = heightMm / LengthInputs::MmPerMil;
		previewDisplayBounds = BoardState::BoardOutlineBounds::Anchored(baseDisplayBounds, wMils, hMils, anchorX, anchorY);
		SyncEdgesFromPreview();
		error.clear();
	}

	void UpdateFromEdges() {
		previewDisplayBounds = BoardState::BoardOutlineBounds::EdgeAdjusted(
		    baseDisplayBounds,
		    edgeLeftMm / LengthInputs::MmPerMil,
		    edgeRightMm / LengthInputs::MmPerMil,
		    edgeBottomMm / LengthInputs::MmPerMil,
		    edgeTopMm / LengthInputs::MmPerMil);
		if (previewDisplayBounds.IsValid()) {
			widthMm = previewDisplayBounds.Width() * LengthInputs::MmPerMil;
			heightMm = previewDisplayBounds.Height() * LengthInputs::MmPerMil;
			if (lockAspect && heightMm > 0.f && widthMm > 0.f) aspectRatio = widthMm / heightMm;
		}
		error.clear();
	}
};

/**
 * CenterView
 *
 * Resets the scale and transformation back to original.
 * Does NOT change the rotation (yet?)
 *
 * PLD20160621-1715
 *
 */
void BoardView::CenterView(void) {
	// ImVec2 view = ImGui::GetIO().DisplaySize;
	ImVec2 view = m_board_surface;

	float dx = 1.1f * (m_boardWidth);
	float dy = 1.1f * (m_boardHeight);
	float sx = dx > 0 ? view.x / dx : 1.0f;
	float sy = dy > 0 ? view.y / dy : 1.0f;

	//  m_rotation = 0;
	m_scale_floor = m_scale = sx < sy ? sx : sy;
	SetTarget(m_mx, m_my);
	m_needsRedraw = true;
}

void BoardView::InitializeBoardView() {
	const auto bounds = ComputeBoardBounds(*m_board);
	const float min_x = bounds.valid ? bounds.minX : 0.f;
	const float max_x = bounds.valid ? bounds.maxX : 0.f;
	const float min_y = bounds.valid ? bounds.minY : 0.f;
	const float max_y = bounds.valid ? bounds.maxY : 0.f;

	// ImVec2 view = ImGui::GetIO().DisplaySize;
	ImVec2 view = m_board_surface;

	m_mx = (min_x + max_x) / 2.0f;
	m_my = (min_y + max_y) / 2.0f;

	float dx = 1.1f * (max_x - min_x);
	float dy = 1.1f * (max_y - min_y);
	float sx = dx > 0 ? view.x / dx : 1.0f;
	float sy = dy > 0 ? view.y / dy : 1.0f;

	m_scale_floor = m_scale = sx < sy ? sx : sy;
	m_boardWidth            = max_x - min_x;
	m_boardHeight           = max_y - min_y;
	SetTarget(m_mx, m_my);

	m_pinHighlighted.reserve(m_board->Components().size());
	m_partHighlighted.reserve(m_board->Components().size());
	m_pinSelected = nullptr;
	m_firstFrame  = true;
	m_needsRedraw = true;
}

void BoardView::CaptureOriginalBoardOutline() {
	m_originalOutlinePoints.clear();
	m_originalOutlineSegments.clear();
	m_originalOutlineBounds = {};
	if (!m_board) return;
	const auto &points = m_board->OutlinePoints();
	m_originalOutlinePoints.reserve(points.size());
	for (const auto &pt : points) m_originalOutlinePoints.push_back(*pt);
	m_originalOutlineSegments = m_board->OutlineSegments();
	m_originalOutlineBounds = ComputeBoundsFromGeometry(m_originalOutlinePoints, m_originalOutlineSegments);
}

void BoardView::ApplyBoardOutlineBounds(bool preserveCamera) {
	if (!m_board || !m_originalOutlineBounds.IsValid()) return;
	const auto &target = m_boardState.boardOutlineBounds.IsValid()
	    ? m_boardState.boardOutlineBounds
	    : m_originalOutlineBounds;

	auto &points = m_board->OutlinePoints();
	if (points.size() != m_originalOutlinePoints.size()) {
		points.clear();
		points.reserve(m_originalOutlinePoints.size());
		for (const auto &pt : m_originalOutlinePoints) points.push_back(std::make_shared<Point>(pt));
	}
	for (size_t i = 0; i < m_originalOutlinePoints.size(); ++i) {
		const auto mapped = m_originalOutlineBounds.MapPoint(
		    m_originalOutlinePoints[i].x, m_originalOutlinePoints[i].y, target);
		points[i]->x = DaughterboardOutlineX(mapped.first);
		points[i]->y = mapped.second;
	}

	auto &segments = m_board->OutlineSegments();
	segments.resize(m_originalOutlineSegments.size());
	for (size_t i = 0; i < m_originalOutlineSegments.size(); ++i) {
		const auto a = m_originalOutlineBounds.MapPoint(
		    m_originalOutlineSegments[i].first.x, m_originalOutlineSegments[i].first.y, target);
		const auto b = m_originalOutlineBounds.MapPoint(
		    m_originalOutlineSegments[i].second.x, m_originalOutlineSegments[i].second.y, target);
		segments[i].first = Point(DaughterboardOutlineX(a.first), a.second);
		segments[i].second = Point(DaughterboardOutlineX(b.first), b.second);
	}

	const auto displayBounds = TransformBoundsX(target, m_daughterboardMirrored, m_daughterboardMirrorOffset, true);
	if (displayBounds.IsValid()) {
		const float newMx = (displayBounds.minX + displayBounds.maxX) * 0.5f;
		const float newMy = (displayBounds.minY + displayBounds.maxY) * 0.5f;
		if (preserveCamera) {
			m_dx += newMx - m_mx;
			m_dy += newMy - m_my;
		}
		m_mx = newMx;
		m_my = newMy;
		m_boardWidth = displayBounds.Width();
		m_boardHeight = displayBounds.Height();
		const float dx = 1.1f * m_boardWidth;
		const float dy = 1.1f * m_boardHeight;
		const float sx = dx > 0.f ? m_board_surface.x / dx : 1.0f;
		const float sy = dy > 0.f ? m_board_surface.y / dy : 1.0f;
		m_scale_floor = std::min(sx, sy);
	}
	boardMinMaxDone = false;
	m_needsRedraw = true;
}

bool BoardView::DoResizeBoard(const BoardState::BoardOutlineBounds &bounds, const std::string &label) {
	if (!m_board || !m_originalOutlineBounds.IsValid()) return false;
	BoardState::BoardOutlineBounds next;
	if (bounds.valid) {
		if (!BoardDimensionsInRange(bounds)) return false;
		if (!BoundsNearlyEqual(bounds, m_originalOutlineBounds)) next = bounds;
	}
	const auto previous = m_boardState.boardOutlineBounds;
	if (BoundsNearlyEqual(previous, next)) return true;

	auto apply = [this](const BoardState::BoardOutlineBounds &value) {
		const bool saved = value.valid
		    ? m_boardState.SetBoardOutlineBounds(value)
		    : m_boardState.ClearBoardOutlineBounds();
		if (!saved) return false;
		ApplyBoardOutlineBounds(true);
		return true;
	};
	if (!apply(next)) return false;
	PushCheckedUndo(label, [apply, previous]() { return apply(previous); }, [apply, next]() { return apply(next); });
	return true;
}

void BoardView::OpenResizeBoardDialog() {
	if (!m_validBoard || !m_board || !m_originalOutlineBounds.IsValid()) return;
	if (!m_boardResize) m_boardResize = std::make_shared<BoardResizeState>();
	const auto currentUnmirrored = m_boardState.boardOutlineBounds.IsValid()
	    ? m_boardState.boardOutlineBounds : m_originalOutlineBounds;
	const auto displayBounds = TransformBoundsX(
	    currentUnmirrored, m_daughterboardMirrored, m_daughterboardMirrorOffset, true);
	m_boardResize->SyncFrom(displayBounds, m_daughterboardMirrored, m_daughterboardMirrorOffset);
	m_boardResize->window = true;
}

void BoardView::ResetResizeBoardDialog() {
	if (!m_boardResize) return;
	m_boardResize->window = false;
	m_boardResize->error.clear();
}

void BoardView::ResizeBoardDialog() {
	if (!m_boardResize || !m_boardResize->window || !m_validBoard || !m_board || !m_originalOutlineBounds.IsValid())
		return;
	auto &rs = *m_boardResize;
	const auto currentUnmirrored = m_boardState.boardOutlineBounds.IsValid()
	    ? m_boardState.boardOutlineBounds : m_originalOutlineBounds;
	const auto currentDisplay = TransformBoundsX(
	    currentUnmirrored, m_daughterboardMirrored, m_daughterboardMirrorOffset, true);
	if (!BoundsNearlyEqual(rs.baseDisplayBounds, currentDisplay) ||
	    rs.syncedMirrored != m_daughterboardMirrored ||
	    rs.syncedMirrorOffset != m_daughterboardMirrorOffset) {
		rs.SyncFrom(currentDisplay, m_daughterboardMirrored, m_daughterboardMirrorOffset);
	}

	ImGui::SetNextWindowPos(ImVec2(m_sidebar_width + DPIF(20), m_menu_height + DPIF(20)), ImGuiCond_Appearing);
	if (!ImGui::Begin("Resize Board", &rs.window, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
		ImGui::End();
		return;
	}

	const float origWMm = m_originalOutlineBounds.Width() * LengthInputs::MmPerMil;
	const float origHMm = m_originalOutlineBounds.Height() * LengthInputs::MmPerMil;
	const float curWMm = currentDisplay.Width() * LengthInputs::MmPerMil;
	const float curHMm = currentDisplay.Height() * LengthInputs::MmPerMil;
	ImGui::Text("Original: %.2f x %.2f mm", origWMm, origHMm);
	ImGui::Text("Current:  %.2f x %.2f mm", curWMm, curHMm);
	ImGui::TextDisabled("Resizes the board outline only; components stay in place.");
	ImGui::Separator();

	if (ImGui::BeginTabBar("##boardResizeTabs")) {
		if (ImGui::BeginTabItem("Dimensions & Anchor")) {
			rs.mode = 0;
			ImGui::SetNextItemWidth(DPIF(120));
			if (ImGui::InputFloat("Width (mm)", &rs.widthMm, 0.f, 0.f, "%.3f")) {
				if (rs.lockAspect && rs.aspectRatio > 0.f && std::isfinite(rs.widthMm) && rs.widthMm > 0.f)
					rs.heightMm = rs.widthMm / rs.aspectRatio;
				rs.UpdateFromDimensions();
			}
			ImGui::SetNextItemWidth(DPIF(120));
			if (ImGui::InputFloat("Height (mm)", &rs.heightMm, 0.f, 0.f, "%.3f")) {
				if (rs.lockAspect && rs.aspectRatio > 0.f && std::isfinite(rs.heightMm) && rs.heightMm > 0.f)
					rs.widthMm = rs.heightMm * rs.aspectRatio;
				rs.UpdateFromDimensions();
			}
			if (ImGui::Checkbox("Lock aspect ratio", &rs.lockAspect) && rs.lockAspect &&
			    rs.widthMm > 0.f && rs.heightMm > 0.f) {
				rs.aspectRatio = rs.widthMm / rs.heightMm;
			}

			ImGui::Spacing();
			ImGui::TextUnformatted("Anchor (fixed point):");
			static const char *const kLabels[3][3] = {
			    {"TL", "T", "TR"},
			    {"L",  "C", "R"},
			    {"BL", "B", "BR"},
			};
			static const char *const kTooltips[3][3] = {
			    {"Anchor Top-Left",    "Anchor Top",    "Anchor Top-Right"},
			    {"Anchor Left",        "Anchor Center", "Anchor Right"},
			    {"Anchor Bottom-Left", "Anchor Bottom", "Anchor Bottom-Right"},
			};
			const float buttonSize = DPIF(34);
			for (int row = 0; row < 3; ++row) {
				const int ay = 1 - row; // row 0 = Top (+1), row 1 = Center (0), row 2 = Bottom (-1)
				for (int col = 0; col < 3; ++col) {
					const int ax = col - 1; // col 0 = Left (-1), col 1 = Center (0), col 2 = Right (+1)
					if (col > 0) ImGui::SameLine();
					const bool selected = (rs.anchorX == ax && rs.anchorY == ay);
					if (selected) {
						ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
					}
					if (ImGui::Button(kLabels[row][col], ImVec2(buttonSize, buttonSize))) {
						rs.anchorX = ax;
						rs.anchorY = ay;
						rs.UpdateFromDimensions();
					}
					if (selected) ImGui::PopStyleColor();
					if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kTooltips[row][col]);
				}
			}
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem("Adjust Edges")) {
			rs.mode = 1;
			ImGui::TextDisabled("Positive expands outward, negative trims inward.");
			ImGui::SetNextItemWidth(DPIF(120));
			if (ImGui::InputFloat("Top (mm)", &rs.edgeTopMm, 0.f, 0.f, "%.3f")) rs.UpdateFromEdges();
			ImGui::SetNextItemWidth(DPIF(120));
			if (ImGui::InputFloat("Bottom (mm)", &rs.edgeBottomMm, 0.f, 0.f, "%.3f")) rs.UpdateFromEdges();
			ImGui::SetNextItemWidth(DPIF(120));
			if (ImGui::InputFloat("Left (mm)", &rs.edgeLeftMm, 0.f, 0.f, "%.3f")) rs.UpdateFromEdges();
			ImGui::SetNextItemWidth(DPIF(120));
			if (ImGui::InputFloat("Right (mm)", &rs.edgeRightMm, 0.f, 0.f, "%.3f")) rs.UpdateFromEdges();
			if (ImGui::SmallButton("Reset edge deltas")) {
				rs.edgeLeftMm = rs.edgeRightMm = rs.edgeBottomMm = rs.edgeTopMm = 0.f;
				rs.UpdateFromEdges();
			}
			if (rs.previewDisplayBounds.IsValid()) {
				ImGui::Text("New size: %.2f x %.2f mm",
				            rs.previewDisplayBounds.Width() * LengthInputs::MmPerMil,
				            rs.previewDisplayBounds.Height() * LengthInputs::MmPerMil);
			}
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}

	const bool readOnly = m_boardState.IsReadOnly();
	const bool validSize = BoardDimensionsInRange(rs.previewDisplayBounds);
	const bool changed = validSize && !BoundsNearlyEqual(rs.previewDisplayBounds, currentDisplay);
	const bool hasOverride = m_boardState.boardOutlineBounds.IsValid();

	if (readOnly) {
		ImGui::TextWrapped("Board state database is read-only.");
	} else if (!validSize) {
		ImGui::TextWrapped("Width and height must each be between 0.0254 and 25,400 mm.");
	} else if (!rs.error.empty()) {
		ImGui::TextWrapped("%s", rs.error.c_str());
	}

	ImGui::Separator();
	ImGui::BeginDisabled(readOnly || !changed);
	if (ImGui::Button("Apply")) {
		const auto targetUnmirrored = TransformBoundsX(
		    rs.previewDisplayBounds, m_daughterboardMirrored, m_daughterboardMirrorOffset, false);
		char label[96];
		snprintf(label, sizeof(label), "Resize board to %.2f x %.2f mm",
		         targetUnmirrored.Width() * LengthInputs::MmPerMil,
		         targetUnmirrored.Height() * LengthInputs::MmPerMil);
		if (DoResizeBoard(targetUnmirrored, label)) {
			rs.window = false;
		} else {
			rs.error = "Could not save board size.";
		}
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(readOnly || !hasOverride);
	if (ImGui::Button("Revert to Original")) {
		if (DoResizeBoard(BoardState::BoardOutlineBounds{}, "Revert board size to original")) {
			const auto origDisplay = TransformBoundsX(
			    m_originalOutlineBounds, m_daughterboardMirrored, m_daughterboardMirrorOffset, true);
			rs.SyncFrom(origDisplay, m_daughterboardMirrored, m_daughterboardMirrorOffset);
		} else {
			rs.error = "Could not revert board size.";
		}
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Close") ||
	    (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
	     !ImGui::IsAnyItemActive() && keybindings.isPressed("CloseDialog"))) {
		rs.window = false;
	}
	ImGui::End();
}

void BoardView::DrawBoardResizePreview(ImDrawList *draw) {
	if (!draw || !m_boardResize || !m_boardResize->window || !m_originalOutlineBounds.IsValid()) return;
	const auto &rs = *m_boardResize;
	if (!BoardDimensionsInRange(rs.previewDisplayBounds)) return;

	const auto targetUnmirrored = TransformBoundsX(
	    rs.previewDisplayBounds, m_daughterboardMirrored, m_daughterboardMirrorOffset, false);
	if (!targetUnmirrored.IsValid()) return;

	const ImU32 accent = IM_COL32(255, 176, 60, 235);
	const float thickness = m_colors.boardOutlineThickness + DPIF(1.f);
	auto mapScreen = [&](const Point &pt) {
		const auto mapped = m_originalOutlineBounds.MapPoint(pt.x, pt.y, targetUnmirrored);
		return CoordToScreen(DaughterboardOutlineX(mapped.first), mapped.second);
	};

	if (!BoundsNearlyEqual(rs.previewDisplayBounds, rs.baseDisplayBounds)) {
		if (m_originalOutlinePoints.size() >= 2) {
			int jump = 1;
			Point fp = m_originalOutlinePoints[0];
			for (size_t i = 0; i + 1 < m_originalOutlinePoints.size(); ++i) {
				const Point &pa = m_originalOutlinePoints[i];
				const Point &pb = m_originalOutlinePoints[i + 1];
				if (pa.x == pb.x && pa.y == pb.y) continue;
				if (!jump && fp.x == pb.x && fp.y == pb.y) {
					if (i + 2 < m_originalOutlinePoints.size()) {
						fp = m_originalOutlinePoints[i + 2];
						jump = 1;
						++i;
					}
				} else {
					jump = 0;
				}
				DrawDashedPreviewLine(draw, mapScreen(pa), mapScreen(pb), accent, thickness);
			}
		}
		for (const auto &seg : m_originalOutlineSegments) {
			if (seg.first.x == seg.second.x && seg.first.y == seg.second.y) continue;
			DrawDashedPreviewLine(draw, mapScreen(seg.first), mapScreen(seg.second), accent, thickness);
		}
	}

	// Highlight the pinned anchor point when using Dimensions & Anchor mode.
	if (rs.mode == 0 && rs.baseDisplayBounds.IsValid()) {
		const float ax = rs.anchorX < 0 ? rs.baseDisplayBounds.minX
		               : rs.anchorX > 0 ? rs.baseDisplayBounds.maxX
		               : (rs.baseDisplayBounds.minX + rs.baseDisplayBounds.maxX) * 0.5f;
		const float ay = rs.anchorY < 0 ? rs.baseDisplayBounds.minY
		               : rs.anchorY > 0 ? rs.baseDisplayBounds.maxY
		               : (rs.baseDisplayBounds.minY + rs.baseDisplayBounds.maxY) * 0.5f;
		const ImVec2 screenAnchor = CoordToScreen(ax, ay);
		draw->AddCircleFilled(screenAnchor, DPIF(5.f), accent);
		draw->AddCircle(screenAnchor, DPIF(5.5f), IM_COL32(255, 255, 255, 220), 0, DPIF(1.5f));
	}
}
