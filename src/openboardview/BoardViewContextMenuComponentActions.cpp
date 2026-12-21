#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "annotations.h"
#include "ComponentTypes.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>


void BoardView::RenderComponentActionsContextMenu(ContextMenuState &context, const ImVec2 &pos) {
	char (&contextbufnew)[10240] = context.newAnnotationBuffer;
	Component *s_ctxComp = context.component.get();
	if (s_ctxComp->component_type == kComponentTypeConnector && ImGui::BeginMenu("Renumber pins")) {
		if (ImGui::MenuItem("Interleaved")) RenumberConnector(context.component, true);
		if (ImGui::MenuItem("Clockwise")) RenumberConnector(context.component, false);
		ImGui::EndMenu();
	}

	// Duplicate (works on any component -- board-file or user-added)
	{
		if (ImGui::Button("Duplicate")) {
			std::shared_ptr<Component> newComp;
			for (auto &c : m_board->Components()) {
				if (c.get() == s_ctxComp) { newComp = DuplicateComponent(c.get()); break; }
			}
			if (newComp) SelectDuplicatedComponent(newComp);
			m_needsRedraw = true; contextbufnew[0] = 0;
			m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SetItemTooltip("Duplicate footprint with unconnected pads");
		ImGui::SameLine();
		if (ImGui::Button("Duplicate with pins")) {
			std::shared_ptr<Component> srcComp;
			for (auto &c : m_board->Components()) {
				if (c.get() == s_ctxComp) { srcComp = c; break; }
			}
			if (srcComp) StartDuplicateComponentWithPins(srcComp);
			m_needsRedraw = true; contextbufnew[0] = 0;
			m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SetItemTooltip("Duplicate preserving pin names/functions and smartly preserving or renaming nets");
		if (s_ctxComp->pins.size() >= 2) {
			ImGui::SameLine();
			if (ImGui::Button("Auto-color nets...")) {
				OpenAutoColorNetsDialog({}, context.component);
				contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SetItemTooltip("Assign a color gradient across this component's nets");
		}
	}

	// Edit pads on user-added components and BGAs.
	{
		const std::string &oname = s_ctxComp->original_name;
		bool isUserComp = std::any_of(m_boardState.userComponents.begin(), m_boardState.userComponents.end(),
		    [&](const BoardState::UserComponent &uc) { return uc.name == oname; });
		bool isUserBGA = std::any_of(m_boardState.userBGAs.begin(), m_boardState.userBGAs.end(),
		    [&](const BoardState::UserBGA &b) { return b.name == oname; });

		if (isUserComp) {
			if (ImGui::Button("Add Pad here")) {
				std::shared_ptr<Component> compSP;
				for (auto &c : m_board->Components()) {
					if (c.get() == s_ctxComp) { compSP = c; break; }
				}
				if (compSP) {
					int maxNum = 0;
					for (auto &p : compSP->pins) {
						try { int n = std::stoi(p->original_number); if (n > maxNum) maxNum = n; } catch (...) {}
					}
					std::string newNum = std::to_string(maxNum + 1);
					constexpr float kSnapGrid = 5.0f;
					float px = roundf(pos.x / kSnapGrid) * kSnapGrid;
					float py = roundf(pos.y / kSnapGrid) * kSnapGrid;
					px = std::clamp(px, compSP->omin.x, compSP->omax.x);
					py = std::clamp(py, compSP->omin.y, compSP->omax.y);
					BoardState::UserComponentPin ucp;
					ucp.comp_name = oname;
					ucp.number    = newNum;
					ucp.x         = px;
					ucp.y         = py;
					ucp.diameter  = 10.f;
					m_boardState.AddUserComponentPin(ucp);
					auto pin             = std::make_shared<Pin>();
					pin->type            = Pin::kPinTypeComponent;
					pin->board_side      = compSP->board_side;
					pin->number          = newNum;
					pin->original_number = newNum;
					pin->name            = newNum;
					pin->position.x      = px;
					pin->position.y      = py;
					pin->diameter        = ucp.diameter;
					pin->net             = nullptr;
					pin->component       = compSP;
					compSP->pins.push_back(pin);
					m_board->Pins().push_back(pin);
					m_sizeBucketsDirty = true;
					PushUndo("Add pad " + newNum + " to " + compSP->name,
					    [this, compSP, pin, oname, newNum]() {
						    m_boardState.RemoveUserComponentPin(oname, newNum);
						    auto &pins = m_board->Pins();
						    pins.erase(std::remove(pins.begin(), pins.end(), pin), pins.end());
						    auto &cpins = compSP->pins;
						    cpins.erase(std::remove(cpins.begin(), cpins.end(), pin), cpins.end());
						    m_needsRedraw = true;
					    },
					    [this, compSP, pin, ucp]() {
						    m_boardState.AddUserComponentPin(ucp);
						    compSP->pins.push_back(pin);
						    m_board->Pins().push_back(pin);
						    m_needsRedraw = true;
					    });
					m_needsRedraw = true; contextbufnew[0] = 0;
					m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::SameLine();
		}
		if (isUserComp || isUserBGA) {
			if (ImGui::Button("Fine-tune\xe2\x80\xa6##finetuneopen")) {
				// BGAs are normally regenerated from rows/cols/pitch on every reload;
				// the first time Fine-Tune opens for one, snapshot its current pins into
				// userComponentPins so per-pin edits (drag/delete/regenerate) persist
				// instead of being silently overwritten by that regeneration.
				if (isUserBGA) {
					bool hasOverrides = std::any_of(m_boardState.userComponentPins.begin(), m_boardState.userComponentPins.end(),
					    [&](const BoardState::UserComponentPin &p) { return p.comp_name == oname; });
					if (!hasOverrides) {
						std::vector<BoardState::UserComponentPin> pads;
						pads.reserve(s_ctxComp->pins.size());
						for (const auto &pin : s_ctxComp->pins)
							pads.push_back({oname, pin->original_number, pin->position.x, pin->position.y, pin->diameter});
						if (!m_boardState.SaveUserPadSnapshot(oname, pads)) {
							m_undoRedoError = "Could not save the BGA pad snapshot. You can retry.";
							return;
						}
					}
				}
				OpenFineTuneDialog(oname);
				contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}
	}
}
