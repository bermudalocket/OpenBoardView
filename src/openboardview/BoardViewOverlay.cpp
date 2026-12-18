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
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {
	struct SidebarTab {
		BoardView::SidebarView view;
		const char *label;
		const char *compactLabel;
		const char *childId;
	};

	constexpr SidebarTab sidebarTabs[] = {
	    {BoardView::SidebarView::Parts, "Part List###parts", "Part\nList###parts", "##partList"},
	    {BoardView::SidebarView::Nets, "Net List###nets", "Net\nList###nets", "##netList"},
	    {BoardView::SidebarView::ComponentsBySize, "Components By Size###sizes", "Components\nBy Size###sizes", "##componentsBySize"},
	    {BoardView::SidebarView::Issues, "Issues###issues", "Issues###issues", "##issues"},
	};
	constexpr size_t sidebarTabCount = sizeof(sidebarTabs) / sizeof(sidebarTabs[0]);
	constexpr float sidebarButtonSpacing = 1.f;

	float SidebarButtonWidth(const char *label) {
		return ImGui::CalcTextSize(label, nullptr, true).x + 2.f * ImGui::GetStyle().FramePadding.x;
	}

	float SidebarHeaderWidth(bool compact) {
		float width = (sidebarTabCount - 1) * sidebarButtonSpacing;
		for (const auto &tab : sidebarTabs)
			width += SidebarButtonWidth(compact ? tab.compactLabel : tab.label);
		return width;
	}
}

void BoardView::ShowNetList() {
	if (!m_netList) m_netList.reset(new NetList(
	    [this](const Net &net) {
		    ClearAllHighlights();
		    m_pinHighlighted = net.pins;

		    std::shared_ptr<Pin> target;
		    for (const auto &pin : net.pins) {
			    if (!pin || !std::isfinite(pin->position.x) || !std::isfinite(pin->position.y)) continue;
			    const auto part = pin->GetComponent();
			    if (!part || !ComponentIsPresentInActiveRevision(part.get())) continue;
			    if (pin->board_side == m_current_side || pin->board_side == kBoardSideBoth) {
				    target = pin;
				    break;
			    }
			    if (!target) target = pin;
		    }
		    if (!target) return;
		    if (!BoardElementIsVisible(target)) FlipBoard(1);

		    if (config.infoPanelCenterZoomNets) {
			    const float testPadRadius = DefaultTestPadOutlineSize(*target->GetComponent()) * 0.5f;
			    float radius = testPadRadius > 0.f ? testPadRadius : target->diameter;
			    if (radius <= 0.f) radius = m_pinDiameter * 0.5f;
			    m_scale = std::max(m_scale, DPIF(18.f) / radius);
		    }
		    SetTarget(target->position.x, target->position.y);
		    m_needsRedraw = true;
	    },
	    [this](const Net &net) { OpenNetRename(net, net.name); },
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
	    }));
	m_netList->Draw(m_board.get(), m_boardState, m_netListVersion);
}

void BoardView::FocusSidebarComponent(const std::shared_ptr<Component> &part) {
	ClearAllHighlights();
	m_partHighlighted.push_back(part);
	part->visualmode = part->CVMSelected;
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
}

void BoardView::ShowPartList() {
	if (!m_partList) m_partList.reset(new PartList(
	    [this](std::shared_ptr<Component> part) {
		    FocusSidebarComponent(part);
	    },
	    [this](const std::shared_ptr<Component> &component) {
		    OpenComponentContextMenu(component, ComponentEditorFocus::Name);
	    },
	    [this](const std::shared_ptr<Component> &component) {
		    OpenComponentContextMenu(component, ComponentEditorFocus::Value);
	    },
	    [this](const Component &component) {
		    ChangeComponentValue(component, m_boardState.activeRevision, "");
	    },
	    [this](const std::shared_ptr<Component> &component) { DeleteComponent(component); },
	    [this](const Component &component, ComponentVisibilityAction action) { ChangeComponentVisibility(component, action); }));
	m_partList->Draw(m_board.get(), m_boardState, m_partListVersion);
}

void BoardView::ShowIssues() {
	ImGui::TextWrapped("Two-terminal components on the same net");
	bool foundIssue = false;
	for (const auto &part : m_board->Components()) {
		if (!part || part->is_dummy() || part->component_type == kComponentTypeTestPad || part->pins.size() != 2)
			continue;
		const auto &first = part->pins[0];
		const auto &second = part->pins[1];
		if (!first || !second || !first->net || first->net != second->net) continue;
		const auto &net = *first->net;
		if (net.original_name == "UNCONNECTED" || SDL_strcasecmp(net.name.c_str(), "NC") == 0)
			continue;
		if (!ComponentIsPresentInActiveRevision(part.get()) ||
		    m_boardState.GetComponentState(part->original_name, m_boardState.activeRevision) == BoardState::COPPER_BYPASSED)
			continue;

		foundIssue = true;
		ImGui::PushID(part.get());
		const std::string label = part->name + " — " + net.name;
		if (ImGui::Selectable(label.c_str(), contains(part, m_partHighlighted))) FocusSidebarComponent(part);
		if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) OpenComponentContextMenu(part, ComponentEditorFocus::Default);
		ImGui::PopID();
	}
	if (!foundIssue) ImGui::TextDisabled("No matching components.");
}

void BoardView::UpdateBoardSurface(const ImVec2 &displaySize) {
	m_sidebar_width = std::floor(std::min(DPIF(300.f), displaySize.x * 0.55f));
	const float remainingWidth = displaySize.x - m_sidebar_width;
	const float maxInfoWidth = std::min(displaySize.x * 0.34f, remainingWidth * 0.65f);
	m_info_surface.x = config.showInfoPanel ?
	    std::min(std::max(DPIF(100.f), DPIF(config.infoPanelWidth)), maxInfoWidth) : 0.f;
	m_board_surface = ImVec2(std::max(1.f, remainingWidth - m_info_surface.x),
	                         std::max(1.f, displaySize.y - m_menu_height - m_status_height));
	m_info_surface.y = m_board_surface.y;
}

ImVec2 BoardView::BoardViewportCenter() const {
	return ImVec2(m_sidebar_width + m_board_surface.x * 0.5f, m_menu_height + m_board_surface.y * 0.5f);
}

void BoardView::ShowSidebar() {
	ImGui::SetNextWindowPos(ImVec2(0.f, m_menu_height));
	ImGui::SetNextWindowSize(ImVec2(m_sidebar_width, m_board_surface.y));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
	const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
	    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoFocusOnAppearing;
	if (ImGui::Begin("Lists", nullptr, flags)) {
		const float spacingWidth = (sidebarTabCount - 1) * sidebarButtonSpacing;
		const float available = ImGui::GetContentRegionAvail().x;
		const bool compact = SidebarHeaderWidth(false) > available;
		const float totalButtonWidth = SidebarHeaderWidth(compact) - spacingWidth;
		const float height = ImGui::GetFrameHeight() + (compact ? ImGui::GetTextLineHeight() : 0.f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
		for (size_t i = 0; i < sidebarTabCount; ++i) {
			const auto &tab = sidebarTabs[i];
			if (i > 0) ImGui::SameLine(0.f, sidebarButtonSpacing);
			const bool active = m_sidebarView == tab.view;
			if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
			const char *label = compact ? tab.compactLabel : tab.label;
			const float width = i + 1 < sidebarTabCount ? (available - spacingWidth) * SidebarButtonWidth(label) / totalButtonWidth :
			                                             ImGui::GetContentRegionAvail().x;
			if (ImGui::Button(label, ImVec2(std::max(1.f, width), height))) m_sidebarView = tab.view;
			if (active) ImGui::PopStyleColor();
		}
		ImGui::PopStyleVar();
		ImGui::Separator();

		const char *childId = sidebarTabs[static_cast<size_t>(m_sidebarView)].childId;
		if (ImGui::BeginChild(childId)) {
			if (!m_board) {
				ImGui::TextUnformatted("No board currently loaded.");
			} else {
				switch (m_sidebarView) {
					case SidebarView::Parts: ShowPartList(); break;
					case SidebarView::Nets: ShowNetList(); break;
					case SidebarView::ComponentsBySize: ShowComponentsBySize(); break;
					case SidebarView::Issues: ShowIssues(); break;
				}
			}
		}
		ImGui::EndChild();
	}
	ImGui::End();
	ImGui::PopStyleVar();
}

void BoardView::RenderOverlay() {
	ShowInfoPane();
	ShowSidebar();
}

/** End overlay & windows region **/

/**
 * Drawing region
 *
 *
 *
 */

void BoardView::CenterZoomNet(const Net &net, bool selectParts) {
	ImVec2 min(FLT_MAX, FLT_MAX);
	ImVec2 max(-FLT_MAX, -FLT_MAX);
	for (const auto &pin : net.pins) {
		if (!pin) continue;
		if (selectParts && pin->GetComponent() && pin->type != Pin::kPinTypeTestPad &&
		    !contains(pin->GetComponent(), m_partHighlighted)) {
			pin->GetComponent()->visualmode = pin->GetComponent()->CVMSelected;
			m_partHighlighted.push_back(pin->GetComponent());
		}
		if (!BoardElementIsVisible(pin)) continue;
		min.x = std::min(min.x, pin->position.x);
		min.y = std::min(min.y, pin->position.y);
		max.x = std::max(max.x, pin->position.x);
		max.y = std::max(max.y, pin->position.y);
	}
	if (min.x > max.x || min.y > max.y) return;

	const float dx = max.x - min.x;
	const float dy = max.y - min.y;
	if (config.infoPanelCenterZoomNets && (dx > 0.f || dy > 0.f)) {
		const ImVec2 view = (m_rotation & 1) ? ImVec2(m_board_surface.y, m_board_surface.x) : m_board_surface;
		const float sx = dx > 0.f ? view.x / dx : FLT_MAX;
		const float sy = dy > 0.f ? view.y / dy : FLT_MAX;
		const float fitScale = std::min(sx, sy);
		const float paddedScale = fitScale / std::max(1.f, config.partZoomScaleOutFactor);
		m_scale = std::min(fitScale, std::max(m_scale_floor, paddedScale));
	}
	SetTarget(min.x + dx * 0.5f, min.y + dy * 0.5f);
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
	max.x = max.y = -FLT_MAX;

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
	if ((min.x == FLT_MAX) || (min.y == FLT_MAX) || (max.x == -FLT_MAX) || (max.y == -FLT_MAX)) return;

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
	max.x = max.y = -FLT_MAX;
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
