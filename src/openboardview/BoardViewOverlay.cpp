#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "NetList.h"
#include "PartList.h"
#include "GUI/DPI.h"
#include "GUI/widgets.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

void BoardView::ShowNetList(bool *p_open) {
	static NetList netList(
	    keybindings,
	    std::bind(&BoardView::FindNet, this, std::placeholders::_1),
	    std::bind(&BoardView::DoRenameNet, this, std::placeholders::_1, std::placeholders::_2),
	    [this](const std::string &original) -> std::string {
		    auto it = m_boardState.netVoltages.find(original);
		    if (it == m_boardState.netVoltages.end()) return "";
		    const auto &ve = it->second;
		    char buf[64];
		    std::string exp_s = ve.has_expected ? (snprintf(buf, sizeof(buf), "%gV", ve.expected), std::string(buf)) : "?";
		    std::string act_s = ve.has_actual   ? (snprintf(buf, sizeof(buf), "%gV", ve.actual),   std::string(buf)) : "?";
		    if (!ve.has_expected && !ve.has_actual) return "";
		    return exp_s + " / " + act_s;
	    },
	    [this](const std::string &original, const std::string &display) {
		    m_voltageDialogNetOriginal = original;
		    m_voltageDialogNetDisplay  = display;
		    auto it = m_boardState.netVoltages.find(original);
		    if (it != m_boardState.netVoltages.end()) {
			    if (it->second.has_expected)
				    snprintf(m_voltageExpectedBuf, sizeof(m_voltageExpectedBuf), "%g", it->second.expected);
			    else
				    m_voltageExpectedBuf[0] = '\0';
			    if (it->second.has_actual)
				    snprintf(m_voltageActualBuf, sizeof(m_voltageActualBuf), "%g", it->second.actual);
			    else
				    m_voltageActualBuf[0] = '\0';
		    } else {
			    m_voltageExpectedBuf[0] = '\0';
			    m_voltageActualBuf[0]   = '\0';
		    }
		    m_showVoltageDialog = true;
	    });
	netList.Draw("Net List", p_open, m_board);
}

void BoardView::ShowPartList(bool *p_open) {
	static PartList partList(
	    keybindings,
	    std::bind(&BoardView::FindComponent, this, std::placeholders::_1),
	    [this](std::shared_ptr<Component> part) {
		    if (!BoardElementIsVisible(part)) FlipBoard();
		    if (part->centerpoint.x && part->centerpoint.y) {
			    ImVec2 psz;

			    /*
			     * Check to see if we need to zoom BACK a bit to fit the part in to view
			     */
			    const auto outline = ComponentDisplayOutline(*part);
			    psz = ImVec2(abs(outline[2].x - outline[0].x) * m_scale / m_board_surface.x,
			                 abs(outline[2].y - outline[0].y) * m_scale / m_board_surface.y);
			    if ((psz.x > 1) || (psz.y > 1)) {
				    if (psz.x > psz.y) {
					    m_scale /= (config.partZoomScaleOutFactor * psz.x);
				    } else {
					    m_scale /= (config.partZoomScaleOutFactor * psz.y);
				    }
			    }

			    SetTarget(part->centerpoint.x, part->centerpoint.y);
		    } else if (!part->pins.empty()) {
			    SetTarget(part->pins[0]->position.x, part->pins[0]->position.y);
		    }
		    m_needsRedraw = 1;
	    },
	    std::bind(&BoardView::DoRenameComponent, this, std::placeholders::_1, std::placeholders::_2),
	    [this](const Component &component) { OpenQuickEdit(component, QuickEditFocus::Value); },
	    [this](const Component &component) {
		    ChangeComponentValue(component, m_boardState.activeRevision, "");
	    });
	partList.Draw("Part List", p_open, m_board, m_boardState, m_menu_height);
}

void BoardView::RenderOverlay() {

	ShowInfoPane();

	if (m_showNetList) {
		ShowNetList(&m_showNetList);
	}
	if (m_showPartList) {
		ShowPartList(&m_showPartList);
	}
}

/** End overlay & windows region **/

/**
 * Drawing region
 *
 *
 *
 */

void BoardView::CenterZoomNet(std::string netname) {
	ImVec2 view = m_board_surface;
	ImVec2 min, max;
	int i = 0;

	if (!config.infoPanelCenterZoomNets) return;

	min.x = min.y = FLT_MAX;
	max.x = max.y = FLT_MIN;

	for (auto &pin : m_board->Pins()) {
		if (pin->net && pin->net->name == netname) {
			auto p = pin->position;
			if (p.x < min.x) min.x = p.x;
			if (p.y < min.y) min.y = p.y;
			if (p.x > max.x) max.x = p.x;
			if (p.y > max.y) max.y = p.y;

			if ((config.infoPanelSelectPartsOnNet) && (pin->type != Pin::kPinTypeTestPad)) {
				if (!contains(pin->component, m_partHighlighted)) {
					pin->component->visualmode = pin->component->CVMSelected;
					m_partHighlighted.push_back(pin->component);
				}
			}
		}
	}

	// Bounds check!
	if ((min.x == FLT_MAX) || (min.y == FLT_MAX) || (max.x == FLT_MIN) || (max.y == FLT_MIN)) return;

	if (debug) fprintf(stderr, "CenterzoomNet: bbox[%d]: %0.1f %0.1f - %0.1f %0.1f\n", i, min.x, min.y, max.x, max.y);

	float dx = (max.x - min.x);
	float dy = (max.y - min.y);
	float sx = dx > 0 ? view.x / dx : FLT_MAX;
	float sy = dy > 0 ? view.y / dy : FLT_MAX;

	m_scale = sx < sy ? sx : sy;
	if (m_scale == FLT_MAX) m_scale = m_scale_floor;
	m_scale /= config.partZoomScaleOutFactor;
	if (m_scale < m_scale_floor) m_scale = m_scale_floor;

	/*
	float dx = (max.x - min.x);
	float dy = (max.y - min.y);
	float sx = dx > 0 ? view.x / dx : 1.0f;
	float sy = dy > 0 ? view.y / dy : 1.0f;

	//  m_rotation = 0;
	m_scale = sx < sy ? sx : sy;
	m_scale /= config.partZoomScaleOutFactor;
	if (m_scale < m_scale_floor) m_scale = m_scale_floor;
	*/

	m_dx = (max.x - min.x) / 2 + min.x;
	m_dy = (max.y - min.y) / 2 + min.y;
	SetTarget(m_dx, m_dy);
	m_needsRedraw = true;
}

void BoardView::CenterZoomSearchResults(void) {
	// ImVec2 view = ImGui::GetIO().DisplaySize;
	ImVec2 view = m_board_surface;
	ImVec2 min, max;
	int i = 0;

	if (!config.showPins) config.showPins = true; // Louis Rossmann UI failure fix.

	if (!config.centerZoomSearchResults) return;

	min.x = min.y = FLT_MAX;
	max.x = max.y = FLT_MIN;

	for (auto &pp : m_pinHighlighted) {
		auto &p = pp->position;
		if (p.x < min.x) min.x = p.x;
		if (p.y < min.y) min.y = p.y;
		if (p.x > max.x) max.x = p.x;
		if (p.y > max.y) max.y = p.y;
		i++;
	}

	for (auto &pp : m_partHighlighted) {
		for (auto &pn : pp->pins) {
			auto &p = pn->position;
			if (p.x < min.x) min.x = p.x;
			if (p.y < min.y) min.y = p.y;
			if (p.x > max.x) max.x = p.x;
			if (p.y > max.y) max.y = p.y;
			i++;
		}
	}

	// Bounds check!
	if ((min.x == FLT_MAX) || (min.y == FLT_MAX) || (max.x == FLT_MIN) || (max.y == FLT_MIN)) return;

	if (debug) fprintf(stderr, "CenterzoomSearchResults: bbox[%d]: %0.1f %0.1f - %0.1f %0.1f\n", i, min.x, min.y, max.x, max.y);
	// fprintf(stderr, "CenterzoomSearchResults: bbox[%d]: %0.1f %0.1f - %0.1f %0.1f\n", i, min.x, min.y, max.x, max.y);

	float dx = (max.x - min.x);
	float dy = (max.y - min.y);
	float sx = dx > 0 ? view.x / dx : FLT_MAX;
	float sy = dy > 0 ? view.y / dy : FLT_MAX;

	m_scale = sx < sy ? sx : sy;
	if (m_scale == FLT_MAX) m_scale = m_scale_floor;
	m_scale /= config.partZoomScaleOutFactor;
	if (m_scale < m_scale_floor) m_scale = m_scale_floor;

	m_dx = (max.x - min.x) / 2 + min.x;
	m_dy = (max.y - min.y) / 2 + min.y;
	SetTarget(m_dx, m_dy);
	m_needsRedraw = true;
}

/*
 * EPC = External Pin Count; finds pins which are not contained within
 * the outline and flips the board outline if required, as it seems some
 * brd2 files are coming with a y-flipped outline
 */
int BoardView::EPCCheck(void) {
	int epc[2] = {0, 0};
	int side;
	auto &outline = m_board->OutlinePoints();
	ImVec2 min, max;

	if (outline.empty()) {
		return 1;
	};

	// find the orthagonal bounding box
	// probably can put this as a predefined
	min.x = min.y = FLT_MAX;
	max.x = max.y = FLT_MIN;
	for (auto &p : outline) {
		if (p->x < min.x) min.x = p->x;
		if (p->y < min.y) min.y = p->y;
		if (p->x > max.x) max.x = p->x;
		if (p->y > max.y) max.y = p->y;
	}

	for (side = 0; side < 2; side++) {
		for (auto &p : m_board->Pins()) {
			// auto p = pin.get();
			int l, r;
			int jump = 1;
			Point fp;

			l = 0;
			r = 0;

			for (size_t i = 0; i < outline.size() - 1; i++) {
				Point &pa = *outline[i];
				Point &pb = *outline[i + 1];

				// jump double/dud points
				if (pa.x == pb.x && pa.y == pb.y) continue;

				// if we encounter our hull/poly start point, then we've now created the
				// closed
				// hull, jump the next segment and reset the first-point
				if ((!jump) && (fp.x == pb.x) && (fp.y == pb.y)) {
					if (i < outline.size() - 2) {
						fp   = *outline[i + 2];
						jump = 1;
						i++;
					}
				} else {
					jump = 0;
				}

				// test to see if this segment makes the scan-cut.
				if ((pa.y > pb.y && p->position.y < pa.y && p->position.y > pb.y) ||
				    (pa.y < pb.y && p->position.y > pa.y && p->position.y < pb.y)) {
					ImVec2 intersect;

					intersect.y = p->position.y;
					if (pa.x == pb.x)
						intersect.x = pa.x;
					else
						intersect.x = (pb.x - pa.x) / (pb.y - pa.y) * (p->position.y - pa.y) + pa.x;

					if (intersect.x > p->position.x)
						r++;
					else if (intersect.x < p->position.x)
						l++;
				}
			} // if we did get an intersection

			// If either side has no intersections, then it's out of bounds (likely)
			if ((l % 2 == 0) && (r % 2 == 0)) epc[side]++;
		} // pins

		if (debug) fprintf(stderr, "EPC[%d]: %d\n", side, epc[side]);

		// flip the outline
		for (auto &p : outline) p->y = max.y - p->y;

	} // side

	if ((epc[0] || epc[1]) && (epc[0] > epc[1])) {
		for (auto &p : outline) p->y = max.y - p->y;
	}

	return 0;
}

/*
 * Experimenting to see how much CPU hit rescanning and
 * drawing the flood fill is (as pin-stripe) each time
 * as opposed to precalculated line list
 *
 * We also do this slightly differently, we ask for a
 * y-pixel delta and thickness of line
 *
 */
