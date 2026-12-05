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
				m_fineTuneCompOriginal = oname;
				m_fineTuneSelectedPins.clear();
				m_fineTuneDraggingPin.clear();
				m_showFineTuneDialog = true;
				contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}

		if ((isUserComp || isUserBGA) && ImGui::Button("Remove from board")) {
			auto &parts = m_board->Components();
			auto found = std::find_if(parts.begin(), parts.end(),
			    [&](const std::shared_ptr<Component> &part) { return part.get() == s_ctxComp; });
			if (found == parts.end()) return;
			const auto component = *found;
			BoardState::UserComponent body;
			BoardState::UserBGA bga;
			std::vector<BoardState::UserComponentPin> pads;
			for (const auto &entry : m_boardState.userComponents) if (entry.name == oname) body = entry;
			for (const auto &entry : m_boardState.userBGAs) if (entry.name == oname) bga = entry;
			for (const auto &entry : m_boardState.userComponentPins) if (entry.comp_name == oname) pads.push_back(entry);

			auto remove = [this, component, isUserBGA]() {
				if (!m_boardState.RemoveUserComponentWithPins(component->original_name, isUserBGA)) return false;
				RemoveFootprint(component);
				return true;
			};
			if (remove()) {
				PushCheckedUndo("Remove " + component->name,
				    [this, component, body, bga, pads, isUserBGA]() mutable {
					    if (ComponentNameInUse(component->original_name)) return false;
					    auto &revision = isUserBGA ? bga.revision : body.revision;
					    const auto &revisions = m_boardState.revisions;
					    if (std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) revision.clear();
					    if (isUserBGA ? !m_boardState.CreateUserBGA(bga, pads)
					                  : !m_boardState.CreateUserComponent(body, pads)) return false;
					    component->revision = revision;
					    InsertFootprint(component);
					    return true;
				    }, remove);
				contextbufnew[0] = 0;
				m_annotationnew_retain = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			} else {
				m_undoRedoError = "Could not remove " + component->name + ". You can retry.";
			}
		}
	}
}
