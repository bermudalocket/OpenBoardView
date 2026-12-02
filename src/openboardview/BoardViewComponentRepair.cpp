#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"

#include <algorithm>
#include <cmath>

namespace {
	bool IsFinite(ImVec2 point) {
		return std::isfinite(point.x) && std::isfinite(point.y);
	}

	bool IsValidOutline(const std::array<ImVec2, 4> &outline) {
		bool positive = false;
		for (size_t i = 0; i < outline.size(); ++i) {
			const ImVec2 &a = outline[i];
			const ImVec2 &b = outline[(i + 1) % outline.size()];
			const ImVec2 &c = outline[(i + 2) % outline.size()];
			if (!IsFinite(a)) return false;

			// Either winding is valid. Require all four corners to turn in the
			// same direction, with no collapsed edges or self-intersections.
			const double cross = (double(b.x) - a.x) * (double(c.y) - b.y) -
			                     (double(b.y) - a.y) * (double(c.x) - b.x);
			if (!std::isfinite(cross) || std::abs(cross) < 1e-6) return false;
			if (i == 0) positive = cross > 0;
			else if (positive != (cross > 0)) return false;
		}
		return true;
	}

	double SavedAngleRadians(const BoardState &state, const Component &part) {
		auto offset = state.componentOffsets.find(part.original_name);
		if (offset == state.componentOffsets.end() || !std::isfinite(offset->second.angle)) return 0.0;
		return std::remainder(double(offset->second.angle), 360.0) * M_PI / 180.0;
	}
}

bool BoardView::ComponentOutlineIsValid(const Component &part) const {
	return part.outline_done && IsFinite(part.centerpoint) && IsFinite(part.omin) && IsFinite(part.omax) &&
	       part.omax.x >= part.omin.x && part.omax.y >= part.omin.y && IsValidOutline(part.outline);
}

const char *BoardView::ComponentGeometryIssue(const Component &part) const {
	if (!part.outline_done) return "This component has no footprint outline.";
	if (!ComponentOutlineIsValid(part)) return "The footprint outline is collapsed or invalid.";

	auto size = m_boardState.componentSizes.find(part.original_name);
	if (size != m_boardState.componentSizes.end() &&
	    (!std::isfinite(size->second.w) || !std::isfinite(size->second.h) ||
	     size->second.w <= 0.f || size->second.h <= 0.f))
		return "The saved footprint dimensions are invalid.";

	return nullptr;
}

ImVec2 BoardView::ComponentRepairPosition(const Component &part) const {
	if (IsFinite(part.centerpoint)) return part.centerpoint;
	for (const auto &pin : part.pins) {
		ImVec2 pos(pin->position.x, pin->position.y);
		if (IsFinite(pos)) return pos;
	}
	return ImVec2(m_mx, m_my);
}

bool BoardView::RebuildComponentOutline(Component &part, float width, float height) const {
	if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.f || height <= 0.f) return false;

	const ImVec2 center = ComponentRepairPosition(part);
	const double angle = SavedAngleRadians(m_boardState, part);
	const double c = std::cos(angle), s = std::sin(angle);
	const float hw = width * 0.5f, hh = height * 0.5f;
	std::array<ImVec2, 4> outline{{{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}}};
	for (auto &pt : outline)
		pt = ImVec2(center.x + pt.x * c - pt.y * s, center.y + pt.x * s + pt.y * c);
	if (!IsValidOutline(outline)) return false;

	part.centerpoint = center;
	part.outline = outline;
	part.hull.clear();
	part.omin = part.omax = outline.front();
	for (const auto &pt : outline) {
		part.omin.x = std::min(part.omin.x, pt.x);
		part.omin.y = std::min(part.omin.y, pt.y);
		part.omax.x = std::max(part.omax.x, pt.x);
		part.omax.y = std::max(part.omax.y, pt.y);
	}
	part.outline_done = true;
	part.saved_size_applied = true;
	return true;
}

float BoardView::RenderComponentGeometryWarning() {
	if (!m_validBoard || m_componentsWithGeometryIssues.empty()) return 0.f;

	const float height = ImGui::GetFrameHeight();
	ImGui::SetNextWindowPos(ImVec2(0.f, m_menu_height));
	ImGui::SetNextWindowSize(ImVec2(ImGui::GetIO().DisplaySize.x, height));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
	if (ImGui::Begin("##componentGeometryWarning", nullptr,
	    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
	    ImGuiWindowFlags_NoFocusOnAppearing)) {
		ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(97, 59, 12, 255));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(124, 76, 15, 255));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(143, 88, 19, 255));
		ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 235, 202, 255));

		const size_t count = m_componentsWithGeometryIssues.size();
		const std::string label = count == 1
		    ? m_componentsWithGeometryIssues.front()->name + " needs footprint repair"
		    : std::to_string(count) + " components need footprint repair";
		ImGui::BeginDisabled(m_componentMoveActive || m_padMoveActive);
		if (ImGui::Button((label + "##repairFootprint").c_str(), ImVec2(ImGui::GetContentRegionAvail().x, height)))
			m_openComponentRepair = true;
		ImGui::EndDisabled();
		ImGui::PopStyleColor(4);
	}
	ImGui::End();
	ImGui::PopStyleVar(2);
	return height;
}

void BoardView::FocusComponentForRepair(const std::shared_ptr<Component> &part) {
	m_componentRepairTarget = part;
	m_componentRepairFailed = false;
	ClearAllHighlights();
	m_partHighlighted.push_back(part);
	if (!BoardElementIsVisible(part)) FlipBoard(1);

	const ImVec2 center = ComponentRepairPosition(*part);
	const ImVec2 viewportCenter = ScreenToCoord(m_board_surface.x * 0.5f, m_menu_height + m_board_surface.y * 0.5f);
	m_dx += viewportCenter.x - center.x;
	m_dy += viewportCenter.y - center.y;

	const double angle = SavedAngleRadians(m_boardState, *part);
	const double c = std::cos(angle), s = std::sin(angle);
	m_componentRepairWidth = 40.f;
	m_componentRepairHeight = 30.f;
	auto fit = [&](const Point &p, float padding) {
		if (!IsFinite(ImVec2(p.x, p.y))) return;
		const double x = double(p.x) - center.x, y = double(p.y) - center.y;
		m_componentRepairWidth = std::max(m_componentRepairWidth, float(2 * (std::abs(x * c + y * s) + padding)));
		m_componentRepairHeight = std::max(m_componentRepairHeight, float(2 * (std::abs(-x * s + y * c) + padding)));
	};
	for (const auto &pin : part->pins)
		fit(pin->position, std::max(10.f, pin->diameter));
	if (part->pins.empty() && (part->p1.x != part->p2.x || part->p1.y != part->p2.y)) {
		fit(part->p1, 0.f);
		fit(part->p2, 0.f);
	}
	m_needsRedraw = true;
}

void BoardView::ComponentRepairDialog() {
	const char *title = "Repair component footprint";
	if (m_openComponentRepair) {
		m_openComponentRepair = false;
		if (!m_componentsWithGeometryIssues.empty()) {
			FocusComponentForRepair(m_componentsWithGeometryIssues.front());
			ImGui::OpenPopup(title);
		}
	}
	if (!ImGui::IsPopupOpen(title)) return;

	const float margin = DPIF(12);
	const float displayWidth = ImGui::GetIO().DisplaySize.x;
	ImGui::SetNextWindowPos(ImVec2(displayWidth - margin, m_menu_height + margin),
	                        ImGuiCond_Appearing, ImVec2(1.f, 0.f));
	ImGui::SetNextWindowSize(ImVec2(std::max(1.f, std::min(DPIF(370), displayWidth - 2 * margin)), 0.f));
	if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
		return;

	auto target = m_componentRepairTarget;
	if (std::find(m_componentsWithGeometryIssues.begin(), m_componentsWithGeometryIssues.end(), target) ==
	    m_componentsWithGeometryIssues.end()) {
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	if (m_componentsWithGeometryIssues.size() > 1) {
		if (ImGui::BeginCombo("Component", target->name.c_str())) {
			for (const auto &part : m_componentsWithGeometryIssues) {
				ImGui::PushID(part.get());
				if (ImGui::Selectable(part->name.c_str(), part == target)) {
					FocusComponentForRepair(part);
					target = part;
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
	} else {
		ImGui::TextUnformatted(target->name.c_str());
	}
	if (const char *issue = ComponentGeometryIssue(*target)) ImGui::TextWrapped("%s", issue);
	ImGui::TextWrapped("Rebuild the outline around the component's location. Pins and nets stay as they are.");
	ImGui::SetNextItemWidth(DPIF(120));
	if (ImGui::InputFloat("Width (mils)", &m_componentRepairWidth, 0.f, 0.f, "%.2f"))
		m_componentRepairFailed = false;
	ImGui::SetNextItemWidth(DPIF(120));
	if (ImGui::InputFloat("Height (mils)", &m_componentRepairHeight, 0.f, 0.f, "%.2f"))
		m_componentRepairFailed = false;
	if (m_componentRepairFailed) ImGui::TextWrapped("Could not rebuild or save the footprint.");

	const bool valid = std::isfinite(m_componentRepairWidth) && std::isfinite(m_componentRepairHeight) &&
	                   m_componentRepairWidth > 0.f && m_componentRepairHeight > 0.f;
	ImGui::BeginDisabled(!valid);
	if (ImGui::Button("Rebuild outline")) {
		if (DoRepairComponentOutline(target, m_componentRepairWidth, m_componentRepairHeight))
			ImGui::CloseCurrentPopup();
		else
			m_componentRepairFailed = true;
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Close") || keybindings.isPressed("CloseDialog")) ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}
