#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "annotations.h"
#include "ComponentTypes.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "QuickEditLayout.h"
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

void BoardView::RenderPadConnectionControls(ContextMenuState &context) {
	const BoardState::PadIdentity endpoint{context.pinOwnerOriginal, context.pinOriginalNumber};
	const auto *net = context.pinEntity->net;
	const bool canQuickResolve = CanQuickResolve(*context.pinEntity);
	ImGui::BeginDisabled(m_componentMoveActive || m_padMoveActive);
	const bool start = ImGui::SmallButton("Draw connection from this pad");
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Save a dashed link to another pad while keeping both net assignments.");
	if (start) {
		const auto &pins = m_board->Pins();
		const auto pin = std::find_if(pins.begin(), pins.end(), [&](const std::shared_ptr<Pin> &candidate) {
			return candidate.get() == context.pinEntity;
		});
		if (pin != pins.end()) {
			m_padConnectionStart = *pin;
			m_stickyTypeIdx = -1;
			m_stickyAlignPins = false;
			m_stickyDeletePin = false;
			m_stickyQuickResolve = false;
			m_stickySetNet = false;
			m_stickyBoxSelecting = false;
			m_undoRedoError.clear();
			ImGui::CloseCurrentPopup();
			return;
		}
	}

	const auto renderConnection = [&](const BoardState::PadConnection &connection, const std::string &resolvedNet) {
		if (connection.first != endpoint && connection.second != endpoint) return false;
		const auto &other = connection.first == endpoint ? connection.second : connection.first;
		std::string label = other.first + " pad " + other.second;
		for (const auto &pin : m_board->Pins()) {
			const auto owner = pin->GetComponent();
			if (owner && PadIdentityFor(*pin, *owner) == other) {
				label = owner->name + " pad " + pin->number;
				break;
			}
		}
		ImGui::PushID(&connection);
		bool quickResolve = false, assign = false, remove = false;
		if (resolvedNet.empty()) {
			if (canQuickResolve) {
				quickResolve = ImGui::SmallButton("Quick Resolve");
				ImGui::SetItemTooltip("Assign both pads to %s.", net->name.c_str());
				ImGui::SameLine();
			}
			const bool editing = context.resolvingPeer == other;
			const bool clicked = ImGui::SmallButton(editing ? "Cancel" : "Resolve...");
			if (clicked) {
				context.resolvingPeer = editing ? BoardState::PadIdentity{} : other;
				context.resolutionNet.clear();
				context.resolutionError.clear();
			}
			ImGui::SameLine();
			if (context.resolvingPeer != other) {
				remove = ImGui::SmallButton("Remove connection");
				ImGui::SameLine();
			}
			ImGui::TextWrapped("To %s", label.c_str());
			if (context.resolvingPeer == other) {
				ImGui::TextWrapped("Assign both pads to the same board net. Revision overrides stay in effect.");
				if (clicked) ImGui::SetKeyboardFocusHere();
				ImGui::SetNextItemWidth(-FLT_MIN);
				assign = ImGui::InputTextWithHint("##resolutionNet", "Existing or new net name",
				                                  &context.resolutionNet, ImGuiInputTextFlags_EnterReturnsTrue);
				if (ImGui::Button("Assign net")) assign = true;
				if (!context.resolutionError.empty()) ImGui::TextWrapped("%s", context.resolutionError.c_str());
			}
		} else {
			const auto alias = m_boardState.netRenames.find(resolvedNet);
			const auto &name = alias == m_boardState.netRenames.end() ? resolvedNet : alias->second;
			remove = ImGui::SmallButton("Forget resolution");
			ImGui::SetItemTooltip("Remove this record and keep both pin nets.");
			ImGui::SameLine();
			ImGui::TextWrapped("Resolved connection to %s on net %s", label.c_str(), name.c_str());
		}
		ImGui::PopID();
		if (quickResolve) {
			if (ResolvePadConnection(connection, net->name, context.resolutionError)) return true;
			context.resolvingPeer = other;
			context.resolutionNet = net->name;
			return false;
		}
		if (assign) return ResolvePadConnection(connection, context.resolutionNet, context.resolutionError);
		return remove && ChangePadConnection(connection, false);
	};
	for (const auto &connection : m_boardState.padConnections) {
		if (renderConnection(connection, {})) {
			ImGui::CloseCurrentPopup();
			return;
		}
	}
	for (const auto &record : m_boardState.resolvedPadConnections) {
		if (renderConnection(record.first, record.second)) {
			ImGui::CloseCurrentPopup();
			return;
		}
	}
}

void BoardView::RenderPinContextMenu(ContextMenuState &context) {
	char (&contextbufnew)[10240] = context.newAnnotationBuffer;
	std::string &pin = context.pin;
	std::string &pin_num = context.pinNumber;
	std::string &pin_original_num = context.pinOriginalNumber;
	std::string &pin_owner_original = context.pinOwnerOriginal;
	Component *s_ctxComp = context.component.get();
	Pin *&s_ctxPin = context.pinEntity;
	// ── PIN ─────────────────────────────────────────────────────
	if (s_ctxPin && s_ctxComp && !pin_original_num.empty()) {
		ImGui::Spacing();
		ImGui::PushStyleColor(ImGuiCol_Text, QuickEditLayout::PinHeadingColor());
		ImGui::SeparatorText(("Pin · " + (pin.empty() ? pin_num : pin)).c_str());
		ImGui::PopStyleColor();

		if (!QuickEditLayout::BeginFieldTable("##qe_pin_tbl", 68.f)) return;

		// Pin net change
		QuickEditLayout::FieldRow("Pin Net");
		{
			auto &net_change_buf = context.pinNetDraft;
			static std::vector<std::string> s_recentPinNetNames;
			const auto &revision = m_boardState.activeRevision;
			const std::string key = pin_owner_original + ":" + pin_original_num;
			const auto overrideNet = m_boardState.GetRevisionPinNet(revision, key);
			const auto setNet = [&](const std::string &net) {
				if (!revision.empty() && context.pinNetForRevision) {
					context.pinNetSaveFailed = !ChangeRevisionPinNet(key, net);
					return !context.pinNetSaveFailed;
				}
				PushPinNetUndo(pin_owner_original, pin_original_num, net);
				DoSetPinNet(pin_owner_original, pin_original_num, net);
				return true;
			};
			const auto &style = ImGui::GetStyle();
			const float btnsW = QuickEditLayout::ButtonWidth("Set") + style.ItemSpacing.x +
			                    QuickEditLayout::ButtonWidth("GND") + style.ItemSpacing.x;
			ImGui::SetNextItemWidth(std::max(DPIF(80), ImGui::GetContentRegionAvail().x - btnsW));
			const bool enterNet = ImGui::InputText("##pinnetinput", net_change_buf, sizeof(net_change_buf),
			    ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::SameLine();
			if (ImGui::SmallButton("Set##setpinnet") || enterNet) {
				if (net_change_buf[0]) {
					if (!setNet(NetOriginalNameForInput(net_change_buf))) { ImGui::EndTable(); return; }

					std::string typed = net_change_buf;
					auto dup = std::find(s_recentPinNetNames.begin(), s_recentPinNetNames.end(), typed);
					if (dup != s_recentPinNetNames.end()) s_recentPinNetNames.erase(dup);
					s_recentPinNetNames.insert(s_recentPinNetNames.begin(), typed);
					if (s_recentPinNetNames.size() > 3) s_recentPinNetNames.resize(3);
				}
				contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::EndTable();
				ImGui::CloseCurrentPopup();
				return;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("GND##pinnetgnd")) {
				std::string gnd_orig;
				for (auto &n : m_board->Nets()) {
					if (n->is_ground) { gnd_orig = n->original_name; break; }
				}
				if (!gnd_orig.empty() && setNet(gnd_orig)) {
					m_needsRedraw = true; contextbufnew[0] = 0;
					m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::EndTable();
					ImGui::CloseCurrentPopup();
					return;
				}
			}
			if (!revision.empty()) {
				ImGui::Checkbox(("Set for " + revision + " only###pinNetScope").c_str(), &context.pinNetForRevision);
				if (!overrideNet.empty()) {
					QuickEditLayout::SameLineIfFits("Use default##pinnet");
					if (ImGui::SmallButton("Use default##pinnet")) {
						context.pinNetSaveFailed = !ChangeRevisionPinNet(key, "");
						if (!context.pinNetSaveFailed) {
							ImGui::EndTable();
							ImGui::CloseCurrentPopup();
							return;
						}
					}
					ImGui::SetItemTooltip("Use board default net");
				}
			}
			if (context.pinNetSaveFailed) ImGui::TextUnformatted("Could not save the pin net override.");
			if (!s_recentPinNetNames.empty()) {
				ImGui::TextDisabled("Recent:");
				for (const auto &name : s_recentPinNetNames) {
					QuickEditLayout::SameLineIfFits(name.c_str());
					if (ImGui::SmallButton(name.c_str())) {
						strncpy(net_change_buf, name.c_str(), sizeof(net_change_buf) - 1);
						net_change_buf[sizeof(net_change_buf) - 1] = '\0';
					}
				}
			}
		}

		// Pin max voltage
		QuickEditLayout::FieldRow("Pin Vmax");
		if (RenderMaxVoltageEditor(context.pinMaxVoltage, pin_owner_original, pin_original_num,
		    s_ctxComp->name + " pin " + pin_num, false)) {
			ImGui::EndTable();
			ImGui::CloseCurrentPopup();
			return;
		}

		// Pin Edit actions
		QuickEditLayout::FieldRow("Pin Edit");
		if (ImGui::SmallButton("Rename pin")) {
			m_renameType            = "pin";
			m_renameOriginal        = pin_original_num;
			m_renamePinCompOriginal = pin_owner_original;
			strncpy(m_renameBuf, pin_num.c_str(), sizeof(m_renameBuf) - 1);
			m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
			m_showRenameDialog = true; contextbufnew[0] = 0;
			m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		QuickEditLayout::SameLineIfFits("Set Function");
		if (ImGui::SmallButton("Set Function##ctxpinfunction")) {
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

		// Per-pin empty/DNP (consolidated into a single toggle button)
		{
			std::string pin_key = pin_owner_original + ":" + pin_original_num;
			bool pin_is_empty   = m_boardState.pinEmpty.count(pin_key) > 0;
			const char *pelbl   = pin_is_empty ? "Mark Populated" : "Mark Empty / DNP";
			std::string compOrig = pin_owner_original;

			auto detachPinNet = [this](const std::string &compOriginal, const std::string &pinOriginal) -> std::string {
				std::string oldNetOriginal;
				for (auto &pin : m_board->Pins()) {
					if (!pin->GetComponent()) continue;
					const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
					if (owner != compOriginal) continue;
					if (pin->original_number != pinOriginal) continue;
					RestoreBoardPinNet(pin);
					if (pin->net) oldNetOriginal = pin->net->original_name;
					AssignPinNet(pin, "");
					break;
				}
				m_boardState.RemovePinNet(compOriginal, pinOriginal);
				return oldNetOriginal;
			};
			auto markPinEmpty = [this, detachPinNet](const std::string &compOriginal, const std::string &pinOriginal) {
				detachPinNet(compOriginal, pinOriginal);
				m_boardState.SetPinEmpty(compOriginal, pinOriginal);
				RefreshRevisionPinNets();
			};
			auto pushPinEmptyUndo = [this, markPinEmpty](const std::string &compOriginal, const std::string &pinOriginal, bool wasEmpty, const std::string &oldNetOriginal) {
				PushUndo(wasEmpty ? "Unmark pin empty: " + pinOriginal : "Mark pin empty: " + pinOriginal,
				    [this, compOriginal, pinOriginal, wasEmpty, oldNetOriginal, markPinEmpty]() {
					    if (wasEmpty) {
						    markPinEmpty(compOriginal, pinOriginal);
					    } else {
						    m_boardState.RemovePinEmpty(compOriginal, pinOriginal);
						    if (!oldNetOriginal.empty()) DoSetPinNet(compOriginal, pinOriginal, oldNetOriginal);
						    else RefreshRevisionPinNets();
					    }
				    },
				    [this, compOriginal, pinOriginal, wasEmpty, markPinEmpty]() {
					    if (wasEmpty) {
						    m_boardState.RemovePinEmpty(compOriginal, pinOriginal);
						    RefreshRevisionPinNets();
					    } else {
						    markPinEmpty(compOriginal, pinOriginal);
					    }
				    });
			};
			QuickEditLayout::SameLineIfFits(pelbl);
			if (ImGui::SmallButton(pelbl)) {
				std::string oldNetOriginal;
				if (pin_is_empty) {
					m_boardState.RemovePinEmpty(compOrig, pin_original_num);
				} else {
					oldNetOriginal = detachPinNet(compOrig, pin_original_num);
					m_boardState.SetPinEmpty(compOrig, pin_original_num);
				}
				RefreshRevisionPinNets();
				pushPinEmptyUndo(compOrig, pin_original_num, pin_is_empty, oldNetOriginal);
				m_needsRedraw = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}

		// Delete pin (any component -- board-file or user-added; persists across reload)
		{
			QuickEditLayout::SameLineIfFits("Delete Pin");
			if (ImGui::SmallButton("Delete Pin##ctxdeletepin")) {
				const auto pin = std::find_if(m_board->Pins().begin(), m_board->Pins().end(),
				    [&](const std::shared_ptr<Pin> &candidate) { return candidate.get() == s_ctxPin; });
				if (pin != m_board->Pins().end()) DeletePin(*pin);
				m_needsRedraw = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}

		// Move/Remove pad (user-placed components only)
		{
			bool pinIsUserComp = std::any_of(m_boardState.userComponents.begin(), m_boardState.userComponents.end(),
			    [&](const BoardState::UserComponent &uc) { return uc.name == s_ctxComp->original_name; });
			if (pinIsUserComp) {
				QuickEditLayout::SameLineIfFits("Move Pad");
				if (ImGui::SmallButton("Move Pad##ctxmovepad")) {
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
				QuickEditLayout::SameLineIfFits("Remove Pad");
				if (ImGui::SmallButton("Remove Pad##ctxremovepad")) {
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
							    RefreshRevisionPinNets();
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

		// Temporary pad connections
		QuickEditLayout::FieldRow("Pad Link");
		RenderPadConnectionControls(context);

		ImGui::EndTable();
	}
}
