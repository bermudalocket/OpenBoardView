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

void BoardView::RenderPinContextMenu(ContextMenuState &context) {
	char (&contextbufnew)[10240] = context.newAnnotationBuffer;
	std::string &pin = context.pin;
	std::string &pin_num = context.pinNumber;
	std::string &pin_original_num = context.pinOriginalNumber;
	std::string &pin_owner_original = context.pinOwnerOriginal;
	std::string &net = context.netName;
	bool &has_pin_ctx = context.hasPinContext;
	Net *&s_ctxNet = context.net;
	Component *&s_ctxComp = context.component;
	Pin *&s_ctxPin = context.pinEntity;
	// ── PIN ─────────────────────────────────────────────────────
	if (has_pin_ctx && s_ctxPin && s_ctxComp && !pin_original_num.empty()) {
		ImGui::Separator();
		ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.5f, 1.0f), "Pin: %s", (pin.empty() ? pin_num : pin).c_str());
		RenderMaxVoltageEditor(context.pinMaxVoltage, pin_owner_original, pin_original_num,
		    s_ctxComp->name + " pin " + pin_num);
		// Pin net change
		{
			static char net_change_buf[256] = "";
			static std::vector<std::string> s_recentPinNetNames;
			if (ImGui::IsWindowAppearing())
				strncpy(net_change_buf, net.c_str(), sizeof(net_change_buf) - 1);
			ImGui::Text("Net:");
			ImGui::SameLine();
			ImGui::SetNextItemWidth(140);
			ImGui::InputText("##pinnetinput", net_change_buf, sizeof(net_change_buf));
			// Quick access: last few names used, so a repeated label doesn't need
			// retyping on the on-screen keyboard. Clicking one only fills the
			// textbox -- it doesn't assign the net or close the popover.
			for (size_t i = 0; i < s_recentPinNetNames.size() && i < 3; ++i) {
				ImGui::SameLine();
				ImGui::PushID((int)i);
				if (ImGui::SmallButton(s_recentPinNetNames[i].c_str())) {
					strncpy(net_change_buf, s_recentPinNetNames[i].c_str(), sizeof(net_change_buf) - 1);
					net_change_buf[sizeof(net_change_buf) - 1] = '\0';
				}
				ImGui::PopID();
			}
			ImGui::SameLine();
			if (ImGui::Button("Set##setpinnet")) {
				std::string target_orig;
				for (auto &n : m_board->Nets()) {
					if (n->name == net_change_buf || n->original_name == net_change_buf) {
						target_orig = n->original_name; break;
					}
				}
				// If not found, use the typed string as a new net name
				if (target_orig.empty()) target_orig = net_change_buf;
				if (!target_orig.empty()) {
					PushPinNetUndo(pin_owner_original, pin_original_num, target_orig);
					DoSetPinNet(pin_owner_original, pin_original_num, target_orig);

					std::string typed = net_change_buf;
					auto dup = std::find(s_recentPinNetNames.begin(), s_recentPinNetNames.end(), typed);
					if (dup != s_recentPinNetNames.end()) s_recentPinNetNames.erase(dup);
					s_recentPinNetNames.insert(s_recentPinNetNames.begin(), typed);
					if (s_recentPinNetNames.size() > 3) s_recentPinNetNames.resize(3);
				}
				contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("GND##pinnetgnd")) {
				std::string gnd_orig;
				for (auto &n : m_board->Nets()) {
					if (n->is_ground) { gnd_orig = n->original_name; break; }
				}
				if (!gnd_orig.empty()) {
					PushPinNetUndo(pin_owner_original, pin_original_num, gnd_orig);
					DoSetPinNet(pin_owner_original, pin_original_num, gnd_orig);
					m_needsRedraw = true; contextbufnew[0] = 0;
					m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
			}
			if (s_ctxNet) {
				ImGui::SameLine();
				if (ImGui::Button("Rename Net##frompin")) {
					m_renameType     = "net";
					m_renameOriginal = s_ctxNet->original_name;
					strncpy(m_renameBuf, s_ctxNet->name.c_str(), sizeof(m_renameBuf) - 1);
					m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
					m_showRenameDialog = true;
					contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
			}
		}

		// Per-pin empty/DNP
		{
			std::string pin_key = pin_owner_original + ":" + pin_original_num;
			bool pin_is_empty   = m_boardState.pinEmpty.count(pin_key) > 0;
			std::string pelbl   = pin_is_empty ? "Mark pin as POPULATED" : "Mark pin as EMPTY";
			std::string compOrig = pin_owner_original;

			// A DNP/empty pin has no functional connection -- detach it from its
			// current net (if any) and return that net's original_name so undo can
			// restore it. Also clears any persisted net override so the pin doesn't
			// come back connected after a reload.
			auto detachPinNet = [this](const std::string &compOriginal, const std::string &pinOriginal) -> std::string {
				std::string oldNetOriginal;
				for (auto &pin : m_board->Pins()) {
					if (!pin->GetComponent()) continue;
					const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
					if (owner != compOriginal) continue;
					if (pin->original_number != pinOriginal) continue;
					if (pin->net) {
						oldNetOriginal = pin->net->original_name;
						auto &npins = pin->net->pins;
						npins.erase(std::remove(npins.begin(), npins.end(), pin), npins.end());
						pin->net = nullptr;
					}
					break;
				}
				m_boardState.RemovePinNet(compOriginal, pinOriginal);
				return oldNetOriginal;
			};
			auto markPinEmpty = [this, detachPinNet](const std::string &compOriginal, const std::string &pinOriginal) {
				detachPinNet(compOriginal, pinOriginal);
				m_boardState.SetPinEmpty(compOriginal, pinOriginal);
			};
			auto pushPinEmptyUndo = [this, markPinEmpty](const std::string &compOriginal, const std::string &pinOriginal, bool wasEmpty, const std::string &oldNetOriginal) {
				PushUndo(wasEmpty ? "Unmark pin empty: " + pinOriginal : "Mark pin empty: " + pinOriginal,
				    [this, compOriginal, pinOriginal, wasEmpty, oldNetOriginal, markPinEmpty]() {
					    if (wasEmpty) {
						    markPinEmpty(compOriginal, pinOriginal);
					    } else {
						    m_boardState.RemovePinEmpty(compOriginal, pinOriginal);
						    if (!oldNetOriginal.empty()) DoSetPinNet(compOriginal, pinOriginal, oldNetOriginal);
					    }
				    },
				    [this, compOriginal, pinOriginal, wasEmpty, markPinEmpty]() {
					    if (wasEmpty) m_boardState.RemovePinEmpty(compOriginal, pinOriginal);
					    else          markPinEmpty(compOriginal, pinOriginal);
				    });
			};
			if (ImGui::Button(pelbl.c_str())) {
				std::string oldNetOriginal;
				if (pin_is_empty) {
					m_boardState.RemovePinEmpty(compOrig, pin_original_num);
				} else {
					oldNetOriginal = detachPinNet(compOrig, pin_original_num);
					m_boardState.SetPinEmpty(compOrig, pin_original_num);
				}
				pushPinEmptyUndo(compOrig, pin_original_num, pin_is_empty, oldNetOriginal);
				m_needsRedraw = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			if (!pin_is_empty) {
				ImGui::SameLine();
				if (ImGui::SmallButton("DNP##pindq")) {
					std::string oldNetOriginal = detachPinNet(compOrig, pin_original_num);
					m_boardState.SetPinEmpty(compOrig, pin_original_num);
					pushPinEmptyUndo(compOrig, pin_original_num, false, oldNetOriginal);
					m_needsRedraw = true; contextbufnew[0] = 0;
					m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
			}
		}

		// Rename pin
		{
			if (ImGui::Button("Rename pin")) {
				m_renameType            = "pin";
				m_renameOriginal        = pin_original_num;
				m_renamePinCompOriginal = pin_owner_original;
				strncpy(m_renameBuf, pin_num.c_str(), sizeof(m_renameBuf) - 1);
				m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
				m_showRenameDialog = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Set Function##ctxpinfunction")) {
				m_renameType            = "pinfunction";
				m_renameOriginal        = pin_original_num;
				m_renamePinCompOriginal = pin_owner_original;
				std::string existingFunc;
				auto pfit = m_boardState.pinFunctions.find(pin_owner_original + ":" + pin_original_num);
				if (pfit != m_boardState.pinFunctions.end()) existingFunc = pfit->second;
				strncpy(m_renameBuf, existingFunc.c_str(), sizeof(m_renameBuf) - 1);
				m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
				m_showRenameDialog = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}

		// Delete pin (any component -- board-file or user-added; persists across reload)
		{
			ImGui::SameLine();
			if (ImGui::Button("Delete Pin##ctxdeletepin")) {
				std::shared_ptr<Pin> removedPin;
				for (auto &p : m_board->Pins()) if (p.get() == s_ctxPin) { removedPin = p; break; }
				std::shared_ptr<Component> ownerComp;
				for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { ownerComp = c; break; }
				if (removedPin && ownerComp) {
					std::shared_ptr<Net> ownerNet;
					if (removedPin->net) {
						for (auto &n : m_board->Nets()) if (n.get() == removedPin->net) { ownerNet = n; break; }
					}
					std::string compOriginal = pin_owner_original;
					std::string pinOriginal  = pin_original_num;

					auto doDelete = [this, removedPin, ownerComp, ownerNet, compOriginal, pinOriginal]() {
						auto &pins = m_board->Pins();
						pins.erase(std::remove(pins.begin(), pins.end(), removedPin), pins.end());
						auto &cp = ownerComp->pins;
						cp.erase(std::remove(cp.begin(), cp.end(), removedPin), cp.end());
						if (ownerNet) {
							auto &npins = ownerNet->pins;
							npins.erase(std::remove(npins.begin(), npins.end(), removedPin), npins.end());
						}
						removedPin->net = nullptr;
						m_boardState.SetPinDeleted(compOriginal, pinOriginal);
						m_sizeBucketsDirty = true;
						m_needsRedraw = true;
					};
					auto doRestore = [this, removedPin, ownerComp, ownerNet, compOriginal, pinOriginal]() {
						m_boardState.RemovePinDeleted(compOriginal, pinOriginal);
						ownerComp->pins.push_back(removedPin);
						m_board->Pins().push_back(removedPin);
						if (ownerNet) {
							ownerNet->pins.push_back(removedPin);
							removedPin->net = ownerNet.get();
						}
						m_needsRedraw = true;
					};
					doDelete();
					PushUndo("Delete pin " + pinOriginal + " from " + ownerComp->name, doRestore, doDelete);
				}
				m_needsRedraw = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}

		// Remove pad (user-placed components only)
		{
			bool pinIsUserComp = std::any_of(m_boardState.userComponents.begin(), m_boardState.userComponents.end(),
			    [&](const BoardState::UserComponent &uc) { return uc.name == s_ctxComp->original_name; });
			if (pinIsUserComp) {
				ImGui::SameLine();
				if (ImGui::Button("Move Pad##ctxmovepad")) {
					for (auto &p : m_board->Pins()) {
						if (p.get() == s_ctxPin) { m_padMoving = p; break; }
					}
					for (auto &c : m_board->Components()) {
						if (c.get() == s_ctxComp) { m_padMoveComp = c; break; }
					}
					if (m_padMoving && m_padMoveComp) m_padMoveActive = true;
					m_needsRedraw = true;
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Remove Pad##ctxremovepad")) {
					std::shared_ptr<Pin> removedPin;
					for (auto &p : m_board->Pins()) if (p.get() == s_ctxPin) { removedPin = p; break; }
					std::shared_ptr<Component> ownerComp;
					for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { ownerComp = c; break; }
					BoardState::UserComponentPin ucpSnapshot;
					for (auto &p : m_boardState.userComponentPins)
						if (p.comp_name == s_ctxComp->original_name && p.number == pin_original_num) { ucpSnapshot = p; break; }

					if (removedPin) {
						ClearAllHighlights();
						RemovePinFromNet(removedPin);
					}
					auto &boardPins = m_board->Pins();
					boardPins.erase(std::remove_if(boardPins.begin(), boardPins.end(),
					    [&](const std::shared_ptr<Pin> &p) { return p.get() == s_ctxPin; }), boardPins.end());
					if (ownerComp) {
						auto &cp = ownerComp->pins;
						cp.erase(std::remove_if(cp.begin(), cp.end(),
						    [&](const std::shared_ptr<Pin> &p) { return p.get() == s_ctxPin; }), cp.end());
					}
					m_boardState.RemoveUserComponentPin(s_ctxComp->original_name, pin_original_num);
					m_sizeBucketsDirty = true;

					if (removedPin && ownerComp) {
						PushUndo("Remove pad " + pin_original_num + " from " + ownerComp->name,
						    [this, removedPin, ownerComp, ucpSnapshot]() {
							    m_boardState.AddUserComponentPin(ucpSnapshot);
							    ownerComp->pins.push_back(removedPin);
							    m_board->Pins().push_back(removedPin);
							    if (removedPin->net) removedPin->net->pins.push_back(removedPin);
							    m_needsRedraw = true;
						    },
						    [this, removedPin, ownerComp]() {
							    ClearAllHighlights();
							    RemovePinFromNet(removedPin);
							    auto &pins = m_board->Pins();
							    pins.erase(std::remove(pins.begin(), pins.end(), removedPin), pins.end());
							    auto &cp = ownerComp->pins;
							    cp.erase(std::remove(cp.begin(), cp.end(), removedPin), cp.end());
							    m_boardState.RemoveUserComponentPin(ownerComp->original_name, removedPin->original_number);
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


}
