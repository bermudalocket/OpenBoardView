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
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>


void BoardView::RenderTransistorContextMenu(ContextMenuState &context) {
	const Component &comp = *context.component;
	const std::string &original = comp.original_name;
	const char *const presets[] = {"NPN", "PNP", "NMOS", "PMOS", BoardState::TransistorDetails::kPreBiasedBJT};
	auto saved = m_boardState.GetTransistorDetails(original);
	auto &draft = context.transistorDraft;
	auto &custom = context.editingCustomTransistorSubtype;
	const char *current = saved.SubtypeLabel();
	bool savedCustom = *current != '\0' &&
	    std::none_of(std::begin(presets), std::end(presets), [&](const char *preset) { return strcmp(preset, current) == 0; });
	if (context.transistorOriginal != original) {
		context.transistorOriginal = original;
		draft = saved;
		custom = savedCustom;
		context.transistorSaveFailed = false;
	}

	auto save = [&](const BoardState::TransistorDetails &next) {
		auto apply = [this, original](const BoardState::TransistorDetails &details) {
			if (!m_boardState.SetTransistorDetails(original, details)) return false;
			m_needsRedraw = true;
			return true;
		};
		context.transistorSaveFailed = !apply(next);
		if (context.transistorSaveFailed) return false;
		auto updated = m_boardState.GetTransistorDetails(original);
		PushUndo("Set transistor details: " + comp.name,
		    [apply, saved]() { apply(saved); }, [apply, updated]() { apply(updated); });
		draft = saved = updated;
		return true;
	};

	ImGui::PushID("transistor");
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Transistor subtype");
	const char *chosen = nullptr;
	for (const char *preset : presets) {
		ImGui::SameLine();
		bool active = strcmp(current, preset) == 0;
		if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
		if (ImGui::SmallButton(preset)) chosen = preset;
		if (active) ImGui::PopStyleColor();
	}
	if (chosen && (strcmp(current, chosen) == 0 || save({chosen, "", ""}))) {
		if (custom) draft = saved;
		custom = false;
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Custom") && !custom) {
		draft = saved;
		if (!savedCustom) draft.subtype.clear();
		custom = true;
		context.transistorSaveFailed = false;
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Clear") && (saved.subtype.empty() || save({}))) {
		draft = saved;
		custom = false;
		context.transistorSaveFailed = false;
	}

	bool commit = false;
	if (custom) {
		ImGui::SetNextItemWidth(DPI(190));
		commit = ImGui::InputText("Custom subtype", &draft.subtype, ImGuiInputTextFlags_EnterReturnsTrue);
	}
	const bool editResistors = draft.IsPreBiasedBJT();
	if (editResistors) {
		ImGui::SetNextItemWidth(DPI(190));
		commit |= ImGui::InputTextWithHint("R1 (input to base)", "e.g. 4.7k", &draft.r1, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SetNextItemWidth(DPI(190));
		commit |= ImGui::InputTextWithHint("R2 (base to emitter)", "e.g. 10k", &draft.r2, ImGuiInputTextFlags_EnterReturnsTrue);
	}
	if (custom || editResistors) {
		bool changed = draft.subtype != saved.subtype ||
		    (editResistors && (draft.r1 != saved.r1 || draft.r2 != saved.r2));
		ImGui::BeginDisabled(!changed);
		bool clicked = ImGui::SmallButton(custom ? "Apply custom subtype" : "Apply resistor values");
		ImGui::EndDisabled();
		if (changed && (clicked || commit) && save(draft) && saved.subtype.empty()) custom = false;
	}
	if (context.transistorSaveFailed) ImGui::TextUnformatted("Could not save transistor details.");
	ImGui::PopID();
}

void BoardView::RenderComponentContextMenu(ContextMenuState &context, const ImVec2 &pos) {
	char (&contextbufnew)[10240] = context.newAnnotationBuffer;
	std::string &partn = context.componentName;
	Component *&s_ctxComp = context.component;
	// ── COMPONENT ───────────────────────────────────────────────
	if (s_ctxComp && !partn.empty()) {
		ImGui::Separator();
		ImGui::TextColored(ImVec4(0.6f, 0.85f, 1.0f, 1.0f), "Component: %s", partn.c_str());
		if (ImGui::Button("Quick Edit...##quickeditopen")) {
			m_quickEditCompOriginal = s_ctxComp->original_name;
			strncpy(m_quickEditNameBuf, s_ctxComp->name.c_str(), sizeof(m_quickEditNameBuf) - 1);
			m_quickEditNameBuf[sizeof(m_quickEditNameBuf) - 1] = '\0';
			m_showQuickEditDialog = true;
			contextbufnew[0] = 0;
			m_annotationnew_retain = false;
			m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		if (s_ctxComp->component_type == kComponentTypeTransistor) RenderTransistorContextMenu(context);
		if (!s_ctxComp->is_dummy() && (s_ctxComp->component_type == kComponentTypeTestPad ||
		    m_boardState.testPadOutlines.count(s_ctxComp->original_name) ||
		    std::any_of(s_ctxComp->pins.begin(), s_ctxComp->pins.end(),
		        [](const std::shared_ptr<Pin> &pin) { return pin->type == Pin::kPinTypeTestPad; }))) {
			bool round = TestPadPackageOutline(*s_ctxComp) == BoardState::kTestPadOutlineCircle;
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted("Test pad package outline");
			ImGui::SameLine();
			if (round) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
			bool circleClicked = ImGui::Button("Circle##testpadoutline");
			if (round) ImGui::PopStyleColor();
			ImGui::SameLine();
			if (!round) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
			bool squareClicked = ImGui::Button("Square##testpadoutline");
			if (!round) ImGui::PopStyleColor();
			if (circleClicked || squareClicked) {
				const std::string original = s_ctxComp->original_name;
				auto it = m_boardState.testPadOutlines.find(original);
				auto oldShape = it == m_boardState.testPadOutlines.end() ? BoardState::kDefaultTestPadOutline : it->second;
				auto newShape = circleClicked ? BoardState::kTestPadOutlineCircle : BoardState::kTestPadOutlineSquare;
				auto apply = [this, original](BoardState::TestPadOutline shape) {
					if (!m_boardState.SetTestPadOutline(original, shape)) return false;
					m_needsRedraw = true;
					return true;
				};
				if (oldShape != newShape && apply(newShape)) {
					PushUndo("Set test pad package outline: " + s_ctxComp->name,
					    [apply, oldShape]() { apply(oldShape); }, [apply, newShape]() { apply(newShape); });
				}
				contextbufnew[0] = 0;
				m_annotationnew_retain = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			if (s_ctxComp->pins.size() == 2 && ImGui::Button("Split into two test pads")) {
				if (SplitTestPad(*s_ctxComp, context.pinEntity)) {
					contextbufnew[0] = 0;
					m_annotationnew_retain = false;
					m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
					return;
				} else {
					m_undoRedoError = "Could not split this test pad.";
				}
			}
		}
		ImGui::Separator();

		// Offer to combine nearby one-pin parts. Their pins keep their own net
		// assignments, so the components do not need to share a net.
		if (s_ctxComp->pins.size() == 1) {
			const auto &terminal = s_ctxComp->pins.front();
			std::vector<std::shared_ptr<Component>> candidates;
			for (auto &neighbor : m_board->Components()) candidates.push_back(neighbor);
			for (auto &neighbor : candidates) {
				if (neighbor.get() == s_ctxComp || neighbor->pins.size() != 1 || !BoardElementIsVisible(neighbor)) continue;
				auto otherTerminal = neighbor->pins.front();
				float dx = otherTerminal->position.x - terminal->position.x;
				float dy = otherTerminal->position.y - terminal->position.y;
				bool testPadPair = terminal->type == Pin::kPinTypeTestPad ||
				                   otherTerminal->type == Pin::kPinTypeTestPad ||
				                   s_ctxComp->component_type == kComponentTypeTestPad ||
				                   neighbor->component_type == kComponentTypeTestPad;
				float proximity = testPadPair ? 25.f : 100.f;
				float maxDistance = (terminal->diameter + otherTerminal->diameter) * 0.5f + proximity;
				if (dx * dx + dy * dy > maxDistance * maxDistance) continue;
				std::string button = "Merge with " + neighbor->name + "##merge_" + neighbor->original_name;
				if (!ImGui::Button(button.c_str())) continue;
				std::string survivor = s_ctxComp->original_name;
				std::string absorbed = neighbor->original_name;
				std::string label = "Merge " + s_ctxComp->name + " + " + neighbor->name;
				if (!DoMergeSingleTerminalComponents(survivor, absorbed, true)) {
					m_undoRedoError = "Could not save the merge. You can retry.";
					break;
				}
				PushCheckedUndo(label,
				    [this, survivor, absorbed]() { return DoMergeSingleTerminalComponents(survivor, absorbed, false); },
				    [this, survivor, absorbed]() { return DoMergeSingleTerminalComponents(survivor, absorbed, true); });
				contextbufnew[0] = 0;
				m_annotationnew_retain = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
				break;
			}
		}

		// Rename REFDES + quick-prefix shortcuts
		{
			std::string lbl = "Rename REFDES";
			if (ImGui::Button(lbl.c_str())) {
				m_renameType     = "component";
				m_renameOriginal = s_ctxComp->original_name;
				strncpy(m_renameBuf, s_ctxComp->name.c_str(), sizeof(m_renameBuf) - 1);
				m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
				m_showRenameDialog                    = true;
				contextbufnew[0] = 0;
				m_annotationnew_retain  = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			const struct { const char *lbl; const char *prefix; } prefixQ[] = {
			    {"R##pq", "R"}, {"C##pq", "C"}, {"L##pq", "L"}, {"D##pq", "D"},
			    {"U##pq", "U"}, {"Q##pq", "Q"}, {"J##pq", "J"}, {"F##pq", "F"},
			    {"Y##pq", "Y"}, {"TP##pq", "TP"}, {"FL##pq", "FL"},
			};
			for (const auto &p : prefixQ) {
				ImGui::SameLine();
				if (ImGui::SmallButton(p.lbl)) {
					size_t i = 0;
					while (i < partn.size() && !(partn[i] >= '0' && partn[i] <= '9')) ++i;
					std::string original = s_ctxComp->original_name;
					std::string oldName  = s_ctxComp->name;
					EComponentType oldType = s_ctxComp->component_type;
					std::string newName = std::string(p.prefix) + partn.substr(i);
					EComponentType newType = ClassifyByRefdes(p.prefix);
					DoRenameComponent(original, newName);
					DoSetComponentType(original, newType);
					PushUndo("Rename " + oldName + " -> " + newName,
					    [this, original, oldName, oldType]() { DoRenameComponent(original, oldName); DoSetComponentType(original, oldType); },
					    [this, original, newName, newType]() { DoRenameComponent(original, newName); DoSetComponentType(original, newType); });
					m_needsRedraw = true;
					contextbufnew[0] = 0;
					m_annotationnew_retain  = false;
					m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
					break;
				}
			}
		}

		if (s_ctxComp->component_type == kComponentTypeIC) {
			if (ImGui::Button("Set IC name / top mark")) {
				m_icDetailsOriginal = s_ctxComp->original_name;
				strncpy(m_icNameBuf, s_ctxComp->ic_name.c_str(), sizeof(m_icNameBuf) - 1);
				m_icNameBuf[sizeof(m_icNameBuf) - 1] = '\0';
				strncpy(m_icTopMarkBuf, s_ctxComp->top_mark.c_str(), sizeof(m_icTopMarkBuf) - 1);
				m_icTopMarkBuf[sizeof(m_icTopMarkBuf) - 1] = '\0';
				m_showICDetailsDialog = true;
				contextbufnew[0] = 0;
				m_annotationnew_retain = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}

		// Measurement + type + value shortcuts
		{
			const std::string revision = m_boardState.activeRevision;
			const auto &cur = m_boardState.GetComponentMeasurement(s_ctxComp->original_name);
			if (!revision.empty()) ImGui::TextDisabled("Values for %s", revision.c_str());
			std::string mlbl = cur.empty() ? "Set value" : ("Value: " + cur);
			if (ImGui::Button(mlbl.c_str())) {
				OpenComponentValueDialog(*s_ctxComp);
				contextbufnew[0] = 0;
				m_annotationnew_retain  = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			// A diode's subtype is a quick edit like the preset values below.
			// Keep this keyed to the REFDES prefix so reclassifying a component
			// doesn't make the controls disappear before it can be changed back.
			bool hasDiodeRefdes = !s_ctxComp->name.empty() &&
			                      (s_ctxComp->name[0] == 'D' || s_ctxComp->name[0] == 'd');
			if (hasDiodeRefdes) {
				const struct { const char *label; const char *name; EComponentType type; } diodeTypes[] = {
				    {"Silicon##dtype", "Silicon", kComponentTypeDiode},
				    {"Schottky##dtype", "Schottky", kComponentTypeSchottkyDiode},
				    {"Zener##dtype", "Zener", kComponentTypeZenerDiode},
				    {"TVS##dtype", "TVS", kComponentTypeTVSDiode},
				    {"Photodiode##dtype", "Photodiode", kComponentTypePhotodiode},
				    {"Varactor##dtype", "Varactor", kComponentTypeVaractorDiode},
				    {"PIN##dtype", "PIN", kComponentTypePINDiode},
				    {"LED##dtype", "LED", kComponentTypeLED},
				};
				for (const auto &entry : diodeTypes) {
					if (ImGui::GetCurrentWindow()->DC.CursorPos.x > ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(entry.name).x - ImGui::GetStyle().FramePadding.x * 2.f)
						ImGui::NewLine();
					else
						ImGui::SameLine();
					bool selected = s_ctxComp->component_type == entry.type;
					if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
					bool clicked = ImGui::SmallButton(entry.label);
					if (selected) ImGui::PopStyleColor();
					if (!clicked) continue;
					std::string original = s_ctxComp->original_name;
					std::string display = s_ctxComp->name;
					EComponentType oldType = s_ctxComp->component_type;
					EComponentType newType = entry.type;
					DoSetComponentType(original, newType);
					PushUndo("Classify diode: " + display + " as " + entry.name,
					    [this, original, oldType]() { DoSetComponentType(original, oldType); },
					    [this, original, newType]() { DoSetComponentType(original, newType); });
					m_needsRedraw = true;
					ImGui::CloseCurrentPopup();
					break;
				}
			}
			bool hasInductorRefdes = !s_ctxComp->name.empty() &&
			                         (s_ctxComp->name[0] == 'L' || s_ctxComp->name[0] == 'l');
			if (hasInductorRefdes) {
				bool isRFInductor = s_ctxComp->component_type == kComponentTypeRFInductor;
				if (isRFInductor) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
				bool clicked = ImGui::SmallButton("RF inductor##ltype");
				if (isRFInductor) ImGui::PopStyleColor();
				if (clicked && !isRFInductor) {
					std::string original = s_ctxComp->original_name;
					std::string display = s_ctxComp->name;
					EComponentType oldType = s_ctxComp->component_type;
					DoSetComponentType(original, kComponentTypeRFInductor);
					PushUndo("Classify inductor: " + display + " as RF inductor",
					    [this, original, oldType]() { DoSetComponentType(original, oldType); },
					    [this, original]() { DoSetComponentType(original, kComponentTypeRFInductor); });
					m_needsRedraw = true;
					ImGui::CloseCurrentPopup();
				}
			}
			// Sets the component's type directly (the only thing that drives its color/outline —
			// see ComponentTypes.h). Optionally renames the REFDES to match and/or stashes a
			// measurement value; neither of those feeds back into the type anymore.
			auto doSetType = [&](const char *prefix, const char *meas) {
				std::string original = s_ctxComp->original_name;
				std::string oldName   = s_ctxComp->name;
				EComponentType oldType = s_ctxComp->component_type;
				const std::string oldMeas = m_boardState.GetAssignedComponentMeasurement(original, revision);
				const std::string newMeas = meas ? meas : oldMeas;
				const bool setMeasurement = meas && oldMeas != newMeas;
				if (setMeasurement && !m_boardState.SetComponentMeasurement(original, newMeas, revision)) return;
				std::string newName = oldName;
				EComponentType newType = oldType;
				bool renamed = prefix && *prefix;
				if (renamed) {
					size_t i = 0;
					while (i < partn.size() && !(partn[i] >= '0' && partn[i] <= '9')) ++i;
					newName = std::string(prefix) + partn.substr(i);
					newType = ClassifyByRefdes(prefix);
					DoRenameComponent(original, newName);
					DoSetComponentType(original, newType);
				}
				PushUndo("Set " + oldName + " -> " + newName + (setMeasurement ? (" = " + newMeas) : "") +
				             (setMeasurement && !revision.empty() ? " (" + revision + ")" : ""),
				    [this, original, renamed, oldName, oldType, oldMeas, revision, setMeasurement]() {
					    if (renamed) { DoRenameComponent(original, oldName); DoSetComponentType(original, oldType); }
					    if (setMeasurement) m_boardState.SetComponentMeasurement(original, oldMeas, revision);
				    },
				    [this, original, renamed, newName, newType, newMeas, revision, setMeasurement]() {
					    if (renamed) { DoRenameComponent(original, newName); DoSetComponentType(original, newType); }
					    if (setMeasurement) m_boardState.SetComponentMeasurement(original, newMeas, revision);
				    });
				m_needsRedraw = true;
				contextbufnew[0] = 0;
				m_annotationnew_retain  = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			};
			const struct { const char *lbl; const char *prefix; const char *meas; } typeQ[] = {
			    {"R##tq","R",nullptr},{"C##tq","C",nullptr},{"L##tq","L",nullptr},
			    {"D##tq","D",nullptr},{"D\xe2\x86\x94##tq","D","diode"},
			    {"IC##tq","U",nullptr},{"Q##tq","Q",nullptr},{"FL##tq","FL",nullptr},{"FB##tq","FB",nullptr},
			};
			for (const auto &q : typeQ) {
				ImGui::SameLine();
				if (ImGui::SmallButton(q.lbl)) { doSetType(q.prefix, q.meas); break; }
			}
			auto smartUnitForType = [](EComponentType type) -> const char * {
				switch (type) {
					case kComponentTypeResistor: return "\xCE\xA9"; // Ω
					case kComponentTypeCapacitor: return "F";
					case kComponentTypeInductor:
					case kComponentTypeRFInductor:
					case kComponentTypeFerriteBead: return "H";
					default: return nullptr;
				}
			};
			for (size_t i = 0; i < config.quickValueButtons.size(); ++i) {
				const QuickValueButton &q = config.quickValueButtons[i];
				const char *unit = q.mode == 2 ? smartUnitForType(s_ctxComp->component_type) : nullptr;
				if (q.mode == 2 && !unit) continue;
				if (i && i % 8 != 0) ImGui::SameLine();
				std::string buttonLabel = q.label + "##quickvalue" + std::to_string(i);
				if (q.mode == 2) {
					ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.38f, 0.75f));
					ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.62f, 0.48f, 0.95f));
					ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.42f, 0.32f, 1.00f));
				}
				bool clicked = ImGui::SmallButton(buttonLabel.c_str());
				if (q.mode == 2) ImGui::PopStyleColor(3);
				if (!clicked) continue;
				if (q.mode == 0) { doSetType("R", q.value.c_str()); break; }
				if (q.mode == 1) { doSetType("C", q.value.c_str()); break; }
				std::string newMeas = q.value;
				bool hasUnit = !newMeas.empty() && (newMeas.back() == 'F' || newMeas.back() == 'H' || newMeas.back() == 'f' || newMeas.back() == 'h' ||
				    (newMeas.size() >= 2 && static_cast<unsigned char>(newMeas[newMeas.size() - 2]) == 0xCE && static_cast<unsigned char>(newMeas.back()) == 0xA9));
				if (!hasUnit) {
					if (s_ctxComp->component_type == kComponentTypeResistor && newMeas.size() && newMeas.back() == 'u') {
						newMeas.pop_back();
						newMeas += "\xCE\xBC";
					}
					newMeas += unit;
				}
				if (!ChangeComponentValue(*s_ctxComp, revision, newMeas)) break;
				contextbufnew[0] = 0;
				m_annotationnew_retain = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
				break;
			}
		}

		// Mark component empty/DNP
		{
			ImGui::TextDisabled("Board-wide state (all revisions)");
			bool is_empty = m_boardState.componentEmpty.count(s_ctxComp->original_name) > 0;
			std::string elbl = is_empty ? "Mark as POPULATED" : "Mark as EMPTY";
			auto pushEmptyUndo = [this](const std::string &original, bool wasEmpty, const std::string &compName) {
				PushUndo(wasEmpty ? "Unmark empty: " + compName : "Mark empty: " + compName,
				    [this, original, wasEmpty]() { if (wasEmpty) m_boardState.SetComponentEmpty(original); else m_boardState.RemoveComponentEmpty(original); },
				    [this, original, wasEmpty]() { if (wasEmpty) m_boardState.RemoveComponentEmpty(original); else m_boardState.SetComponentEmpty(original); });
			};
			if (ImGui::Button(elbl.c_str())) {
				std::string original = s_ctxComp->original_name;
				if (is_empty) m_boardState.RemoveComponentEmpty(original);
				else          m_boardState.SetComponentEmpty(original);
				pushEmptyUndo(original, is_empty, s_ctxComp->name);
				m_needsRedraw = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			if (!is_empty) {
				ImGui::SameLine();
				if (ImGui::SmallButton("DNP##dq")) {
					std::string original = s_ctxComp->original_name;
					m_boardState.SetComponentEmpty(original);
					pushEmptyUndo(original, false, s_ctxComp->name);
					m_needsRedraw = true; contextbufnew[0] = 0;
					m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
			}
		}
		if (!m_boardState.revisions.empty()) {
			if (m_boardState.activeRevision.empty()) {
				if (std::find(m_boardState.revisions.begin(), m_boardState.revisions.end(), m_contextRevision) == m_boardState.revisions.end())
					m_contextRevision = m_boardState.revisions.front();
				if (ImGui::BeginCombo("Revision to edit", m_contextRevision.c_str())) {
					for (const auto &candidate : m_boardState.revisions)
						if (ImGui::Selectable(candidate.c_str(), m_contextRevision == candidate)) m_contextRevision = candidate;
					ImGui::EndCombo();
				}
			}
			const std::string revision = m_boardState.activeRevision.empty() ? m_contextRevision : m_boardState.activeRevision;
			const std::string original = s_ctxComp->original_name;
			int state = revision.empty() ? BoardState::kRevisionDefault : m_boardState.GetRevisionComponentState(revision, original);
			const char *stateNames[] = {"Use board-wide state", "Populated", "EMPTY / DNP", "Not present"};
			const char *preview = stateNames[state >= 0 && state <= BoardState::kRevisionAbsent ? state : 0];
			if (!revision.empty() && ImGui::BeginCombo("Revision status", preview)) {
				for (int nextState = BoardState::kRevisionDefault; nextState <= BoardState::kRevisionAbsent; ++nextState) {
					if (!ImGui::Selectable(stateNames[nextState], state == nextState)) continue;
					if (state != nextState) {
						auto applyState = [this, revision, original](int value) {
							if (value == BoardState::kRevisionDefault)
								m_boardState.RemoveRevisionComponentState(revision, original);
							else
								m_boardState.SetRevisionComponentState(revision, original, value);
							m_needsRedraw = true;
						};
						int oldState = state;
						applyState(nextState);
						PushUndo("Change " + s_ctxComp->name + " status for " + revision,
						    [applyState, oldState]() { applyState(oldState); },
						    [applyState, nextState]() { applyState(nextState); });
						contextbufnew[0] = 0;
						m_annotationnew_retain = false;
						m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
				}
				ImGui::EndCombo();
			}
		}

		RenderComponentTransformContextMenu(context);
		RenderComponentActionsContextMenu(context, pos);
	}


}
