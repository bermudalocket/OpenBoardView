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
	Component *&s_ctxComp = context.component;
	// Duplicate (works on any component -- board-file or user-added)
	{
		if (ImGui::Button("Duplicate")) {
			std::shared_ptr<Component> newComp;
			for (auto &c : m_board->Components()) {
				if (c.get() == s_ctxComp) { newComp = DuplicateComponent(c.get()); break; }
			}
			if (newComp) {
				for (auto &c : m_board->Components()) c->visualmode = Component::CVMNormal;
				m_partHighlighted.clear(); m_pinHighlighted.clear(); m_pinSelected = nullptr;
				newComp->visualmode = Component::CVMSelected;
				m_partHighlighted.push_back(newComp);

				std::vector<std::shared_ptr<Pin>> newPins(newComp->pins.begin(), newComp->pins.end());
				PushUndo("Duplicate " + newComp->name,
				    [this, newComp, newPins]() {
					    m_boardState.RemoveUserComponent(newComp->original_name);
					    m_boardState.RemoveAllUserComponentPins(newComp->original_name);
					    auto &pins = m_board->Pins();
					    pins.erase(std::remove_if(pins.begin(), pins.end(),
					        [&](auto &p){ return p->component.get() == newComp.get(); }), pins.end());
					    auto &comps = m_board->Components();
					    comps.erase(std::remove(comps.begin(), comps.end(), newComp), comps.end());
					    m_partHighlighted.erase(std::remove(m_partHighlighted.begin(), m_partHighlighted.end(), newComp), m_partHighlighted.end());
					    searcher.setParts(m_board->Components());
					    std::vector<std::string> pn; for (auto &p : m_board->Components()) pn.push_back(p->name);
					    scparts.setDictionary(pn);
					    m_needsRedraw = true;
				    },
				    [this, newComp, newPins]() {
					    m_board->Components().push_back(newComp);
					    for (auto &p : newPins) m_board->Pins().push_back(p);
					    m_needsRedraw = true;
				    });
			}
			m_needsRedraw = true; contextbufnew[0] = 0;
			m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
	}

	// Remove user-added component or BGA; Add Pad for user components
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
						for (auto &p : s_ctxComp->pins) {
							BoardState::UserComponentPin ucp;
							ucp.comp_name = oname;
							ucp.number    = p->original_number;
							ucp.x         = p->position.x;
							ucp.y         = p->position.y;
							ucp.diameter  = p->diameter;
							m_boardState.AddUserComponentPin(ucp);
						}
					}
				}
				m_fineTuneCompOriginal = oname;
				m_fineTuneSelectedPins.clear();
				m_fineTuneDraggingPin.clear();
				m_showFineTuneDialog = true;
				contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}

		if (isUserComp || isUserBGA) {
			std::string rlbl = "Remove from board";
			if (ImGui::Button(rlbl.c_str())) {
				std::shared_ptr<Component> removedComp;
				for (auto &c : m_board->Components()) if (c->original_name == oname) { removedComp = c; break; }
				std::vector<std::shared_ptr<Pin>> removedPins;
				for (auto &p : m_board->Pins())
					if (p->component && p->component->original_name == oname) removedPins.push_back(p);
				BoardState::UserComponent ucSnapshot;
				std::vector<BoardState::UserComponentPin> ucpSnapshot;
				BoardState::UserBGA bgaSnapshot;
				for (auto &p : m_boardState.userComponentPins) if (p.comp_name == oname) ucpSnapshot.push_back(p);
				if (isUserComp) {
					for (auto &uc : m_boardState.userComponents) if (uc.name == oname) { ucSnapshot = uc; break; }
					m_boardState.RemoveUserComponent(oname);
				}
				if (isUserBGA) {
					for (auto &b : m_boardState.userBGAs) if (b.name == oname) { bgaSnapshot = b; break; }
					m_boardState.RemoveUserBGA(oname);
				}
				if (isUserComp || isUserBGA) {
					m_boardState.RemoveAllUserComponentPins(oname);
				}
				if (isUserBGA || isUserComp) {
					auto &pins = m_board->Pins();
					pins.erase(std::remove_if(pins.begin(), pins.end(),
					    [&](const std::shared_ptr<Pin> &p) {
						    return p->component && p->component->original_name == oname;
					    }), pins.end());
				}
				auto &comps = m_board->Components();
				comps.erase(std::remove_if(comps.begin(), comps.end(),
				    [&](const std::shared_ptr<Component> &c) { return c->original_name == oname; }), comps.end());
				m_partHighlighted.erase(std::remove_if(m_partHighlighted.begin(), m_partHighlighted.end(),
				    [&](const std::shared_ptr<Component> &c) { return c->original_name == oname; }), m_partHighlighted.end());
				searcher.setParts(m_board->Components());
				std::vector<std::string> pnames;
				for (auto &p : m_board->Components()) pnames.push_back(p->name);
				scparts.setDictionary(pnames);
				if (removedComp) {
					bool wasUserComp = isUserComp, wasUserBGA = isUserBGA;
					PushUndo("Remove " + removedComp->name,
					    [this, removedComp, removedPins, wasUserComp, wasUserBGA, ucSnapshot, ucpSnapshot, bgaSnapshot]() {
						    if (wasUserComp) m_boardState.AddUserComponent(ucSnapshot);
						    if (wasUserBGA)  m_boardState.AddUserBGA(bgaSnapshot);
						    for (auto &p : ucpSnapshot) m_boardState.AddUserComponentPin(p);
						    m_board->Components().push_back(removedComp);
						    for (auto &p : removedPins) m_board->Pins().push_back(p);
						    searcher.setParts(m_board->Components());
						    std::vector<std::string> pn; for (auto &p : m_board->Components()) pn.push_back(p->name);
						    scparts.setDictionary(pn);
						    m_needsRedraw = true;
					    },
					    [this, oname, wasUserComp, wasUserBGA]() {
						    if (wasUserComp) m_boardState.RemoveUserComponent(oname);
						    if (wasUserBGA)  m_boardState.RemoveUserBGA(oname);
						    if (wasUserComp || wasUserBGA) m_boardState.RemoveAllUserComponentPins(oname);
						    auto &pins = m_board->Pins();
						    pins.erase(std::remove_if(pins.begin(), pins.end(), [&](auto &p){ return p->component && p->component->original_name == oname; }), pins.end());
						    auto &comps2 = m_board->Components();
						    comps2.erase(std::remove_if(comps2.begin(), comps2.end(), [&](auto &c){ return c->original_name == oname; }), comps2.end());
						    m_partHighlighted.erase(std::remove_if(m_partHighlighted.begin(), m_partHighlighted.end(), [&](auto &c){ return c->original_name == oname; }), m_partHighlighted.end());
						    searcher.setParts(m_board->Components());
						    std::vector<std::string> pn; for (auto &p : m_board->Components()) pn.push_back(p->name);
						    scparts.setDictionary(pn);
						    m_needsRedraw = true;
					    });
				}
				m_needsRedraw = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}
	}
}
