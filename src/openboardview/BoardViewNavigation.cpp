#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "GUI/DPI.h"
#include "PDFBridge/PDFBridge.h"
#include "PDFBridge/PDFFile.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#define DIR_RIGHT 4
#define DIR_DOWN 2

void BoardView::Rotate(int count) {
	// too lazy to do math
	while (count > 0) {
		const ImVec2 viewportCenter = BoardViewportCenter();
		ImVec2 boardCenter = ScreenToCoord(viewportCenter.x, viewportCenter.y);
		m_rotation = (m_rotation + 1) & 3;
		float dx   = m_dx;
		float dy   = m_dy;
		if (m_current_side == 0) {
			m_dx = -dy;
			m_dy = dx;
		} else {
			m_dx = dy;
			m_dy = -dx;
		}
		ImVec2 rotatedBoardCenter = ScreenToCoord(viewportCenter.x, viewportCenter.y);
		m_dx += rotatedBoardCenter.x - boardCenter.x;
		m_dy += rotatedBoardCenter.y - boardCenter.y;
		--count;
		m_needsRedraw = true;
	}
	while (count < 0) {
		const ImVec2 viewportCenter = BoardViewportCenter();
		ImVec2 boardCenter = ScreenToCoord(viewportCenter.x, viewportCenter.y);
		m_rotation = (m_rotation - 1) & 3;
		float dx   = m_dx;
		float dy   = m_dy;
		if (m_current_side == 1) {
			m_dx = -dy;
			m_dy = dx;
		} else {
			m_dx = dy;
			m_dy = -dx;
		}
		ImVec2 rotatedBoardCenter = ScreenToCoord(viewportCenter.x, viewportCenter.y);
		m_dx += rotatedBoardCenter.x - boardCenter.x;
		m_dy += rotatedBoardCenter.y - boardCenter.y;
		++count;
		m_needsRedraw = true;
	}
}

void BoardView::Mirror(void) {
	auto &outline = m_board->OutlinePoints();
	auto &segments = m_board->OutlineSegments();
	ImVec2 min, max;

	// find the orthagonal bounding box
	min.x = min.y = FLT_MAX;
	max.x = max.y = -FLT_MAX;
	for (auto &p : outline) {
		if (p->x < min.x) min.x = p->x;
		if (p->y < min.y) min.y = p->y;
		if (p->x > max.x) max.x = p->x;
		if (p->y > max.y) max.y = p->y;
	}
	for (const auto &seg : segments) {
		min.x = std::min({min.x, seg.first.x, seg.second.x});
		min.y = std::min({min.y, seg.first.y, seg.second.y});
		max.x = std::max({max.x, seg.first.x, seg.second.x});
		max.y = std::max({max.y, seg.first.y, seg.second.y});
	}
	if (max.x == -FLT_MAX) return;

	for (auto &p : outline) {
		p->x = max.x - p->x;
	}
	for (auto &seg : segments) {
		seg.first.x  = max.x - seg.first.x;
		seg.second.x = max.x - seg.second.x;
	}
	m_daughterboardMirrorOffset = max.x - m_daughterboardMirrorOffset;
	m_daughterboardMirrored = !m_daughterboardMirrored;
	m_mx = max.x - m_mx;
	boardMinMaxDone = false;
	m_needsRedraw = true;

	for (auto &p : m_board->Pins()) {
		p->position.x = max.x - p->position.x;
	}

	for (auto &part : m_board->Components()) {
		part->centerpoint.x = max.x - part->centerpoint.x;
		part->resizeCenterOffset.x = -part->resizeCenterOffset.x;
		part->p1.x = max.x - part->p1.x;
		part->p2.x = max.x - part->p2.x;
		if (part->outline_done) {
			const float oldMinX = part->omin.x;
			const float oldMaxX = part->omax.x;
			part->omin.x = max.x - oldMaxX;
			part->omax.x = max.x - oldMinX;
			for (size_t i = 0; i < part->outline.size(); i++) {
				part->outline[i].x = max.x - part->outline[i].x;
			}
		}

		for (size_t i = 0; i < part->hull.size(); i++) {
			part->hull[i].x = max.x - part->hull[i].x;
		}
	}

	for (auto &ann : m_annotations.annotations) {
		ann.x  = max.x - ann.x;
		ann.lx = max.x - ann.lx;
	}
}

void BoardView::SetTarget(float x, float y) {
	const ImVec2 center = BoardViewportCenter();
	const ImVec2 coord = ScreenToCoord(center.x, center.y);
	m_dx += coord.x - x;
	m_dy += coord.y - y;
}

bool BoardView::PartIsHighlighted(const std::shared_ptr<Component> &component) const {
	if (!component) return false;
	if (m_pinSelected && m_pinSelected->GetComponent() == component) return true;
	return std::find(m_partHighlighted.begin(), m_partHighlighted.end(), component) != m_partHighlighted.end();
}

bool BoardView::AnyItemVisible(void) {
	bool any_visible = false;

	if (m_searchComponents) {
		for (auto &p : m_partHighlighted) {
			any_visible |= BoardElementIsVisible(p);
		}
	}

	if (!any_visible) {
		if (m_searchNets) {
			for (auto &p : m_pinHighlighted) {
				any_visible |= BoardElementIsVisible(p->GetComponent());
			}
		}
	}

	return any_visible;
}

void BoardView::FindNetNoClear(const char *name) {
	if (!m_file || !m_board || !(*name)) return;

	auto results = searcher.nets(name);

	for (auto &net : results) {
		for (auto &pin : net->pins) m_pinHighlighted.push_back(pin);
	}
}

void BoardView::FindNet(const char *name) {
	m_pinHighlighted.clear();
	FindNetNoClear(name);
}

void BoardView::FindComponentNoClear(const char *name) {
	if (!m_file || !m_board || !name) return;

	auto results = searcher.parts(name);

	for (auto &p : results) {
		m_partHighlighted.push_back(p);

		for (auto &pin : p->pins) {
			m_pinHighlighted.push_back(pin);
		}
	}
	m_needsRedraw = true;
}

void BoardView::FindComponent(const char *name) {
	if (!m_file || !m_board) return;

	m_pinHighlighted.clear();
	m_partHighlighted.clear();

	FindComponentNoClear(name);
}

void BoardView::SearchCompoundNoClear(const char *item) {
	if (*item == '\0') return;
	if (debug) fprintf(stderr, "Searching for '%s'\n", item);
	if (m_searchComponents) FindComponentNoClear(item);
	if (m_searchNets) FindNetNoClear(item);
	if ((!m_partHighlighted.empty() || !m_pinHighlighted.empty()) && !AnyItemVisible())
		FlipBoard(1); // passing 1 to override flipBoard parameter
}

void BoardView::SearchCompound(const char *item) {
	m_pinHighlighted.clear();
	m_partHighlighted.clear();
	//	ClearAllHighlights();
	if (*item == '\0') return;

	SearchCompoundNoClear(item);
}

void BoardView::SetLastFileOpenName(const std::string &name) {
	m_lastFileOpenName = name;
}

void BoardView::FlipBoard(int mode) {
	ImVec2 mpos = ImGui::GetMousePos();
	auto io     = ImGui::GetIO();

	if (mode == 1)
		mode = 0;
	else
		mode = config.flipMode;

	const ImVec2 pivotScreen = (io.KeyShift ^ mode) ? mpos : BoardViewportCenter();
	const ImVec2 pivotBoard  = ScreenToCoord(pivotScreen.x, pivotScreen.y);

	m_current_side ^= 1;
	if (m_flipVertically) {
		m_rotation = (m_rotation + 2) & 3;
	}
	const ImVec2 after = CoordToScreen(pivotBoard.x, pivotBoard.y);
	const ImVec2 td    = ScreenToCoord(pivotScreen.x - after.x, pivotScreen.y - after.y, 0.0f);
	m_dx += td.x;
	m_dy += td.y;
	m_needsRedraw = true;
}

void BoardView::HandlePDFBridgeSelection() {
	if (pdfBridge.HasNewSelection()) {
		auto selection = pdfBridge.GetSelection();
		if (selection.empty()) {
			m_pinHighlighted.clear();
			m_partHighlighted.clear();
		} else {
			SearchCompound(selection.c_str());
			CenterZoomSearchResults();
		}
	};
}

BitVec::~BitVec() {
	free(m_bits);
}

void BitVec::Resize(uint32_t new_size) {
	if (new_size > m_size) {
		uint32_t bytelen     = 4 * ((m_size + 31) / 32);
		uint32_t new_bytelen = 4 * ((new_size + 31) / 32);
		uint32_t *new_bits   = (uint32_t *)malloc(new_bytelen);
		if (m_bits) {
			memcpy(new_bits, m_bits, bytelen);
			free(m_bits);
			memset((char *)new_bits + bytelen, 0, new_bytelen - bytelen);
		} else {
			memset(new_bits, 0, new_bytelen);
		}
		m_bits = new_bits;
	}
	m_size = new_size;
}
