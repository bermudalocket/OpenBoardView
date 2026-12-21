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
#include "imgui/misc/cpp/imgui_stdlib.h"
#include "utils.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>


bool BoardView::RenderComponentProperties(const Component &comp, ComponentPropertyEditors &editors, bool sidebar) {
	const auto type = comp.component_type;
	bool saved = false;
	if (IsFilterType(type)) {
		const EComponentType choices[] = {
		    kComponentTypeDiplexer, kComponentTypeFilterFerriteBead, kComponentTypeRFChoke, kComponentTypeEMIFilter
		};
		auto label = [](EComponentType choice) {
			return choice == kComponentTypeFilterFerriteBead ? "Ferrite bead" : GetTypeEntry(choice).displayName;
		};
		if (sidebar) {
			ImGui::TextUnformatted("Filter type");
			ImGui::SetNextItemWidth(-1.f);
		} else {
			QuickEditLayout::FieldRow("Filter");
			ImGui::SetNextItemWidth(DPIF(170));
		}
		if (ImGui::BeginCombo("##filter_type", label(type))) {
			for (auto choice : choices) {
				if (ImGui::Selectable(label(choice), choice == type) && choice != type)
					saved = ChangeQuickEditIdentity(comp, comp.name, choice);
				if (choice == type) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
	}
	if (type == kComponentTypeTransistor) saved |= RenderTransistorEditor(comp, editors, sidebar);
	if (type == kComponentTypeCapacitor) saved |= RenderCapacitorEditor(comp, editors.capacitorDielectric, sidebar);
	const bool hasTol = SupportsTolerance(type);
	const bool hasVmax = SupportsMaxVoltageRating(type);
	if (sidebar) {
		if (hasTol) saved |= RenderToleranceEditor(comp, editors.tolerance, true);
		if (hasVmax) saved |= RenderMaxVoltageEditor(editors.maxVoltage, comp.original_name, "", comp.name, true);
	} else if (hasTol || hasVmax) {
		QuickEditLayout::FieldRow("Specs");
		if (hasTol && hasVmax) {
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("Tol");
			ImGui::SameLine(0.f, DPIF(4));
			saved |= RenderToleranceEditor(comp, editors.tolerance, false);
			ImGui::SameLine(0.f, DPIF(6));
			ImGui::TextDisabled("Vmax");
			ImGui::SameLine(0.f, DPIF(4));
			saved |= RenderMaxVoltageEditor(editors.maxVoltage, comp.original_name, "", comp.name, false);
		} else if (hasTol) {
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("Tol");
			ImGui::SameLine(0.f, DPIF(4));
			saved |= RenderToleranceEditor(comp, editors.tolerance, false);
		} else {
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("Vmax");
			ImGui::SameLine(0.f, DPIF(4));
			saved |= RenderMaxVoltageEditor(editors.maxVoltage, comp.original_name, "", comp.name, false);
		}
	}
	return saved;
}

bool BoardView::RenderTransistorEditor(const Component &comp, ComponentPropertyEditors &context, bool sidebar) {
	const std::string &original = comp.original_name;
	using Details = BoardState::TransistorDetails;
	static const Details presets[] = {
	    {"NPN", {}, {}}, {"PNP", {}, {}}, {"NMOS", {}, {}}, {"PMOS", {}, {}},
	    {Details::kPreBiasedBJTNPN, {}, {}}, {Details::kPreBiasedBJTPNP, {}, {}},
	};
	auto saved = m_boardState.GetTransistorDetails(original);
	auto &draft = context.transistorDraft;
	auto &custom = context.editingCustomTransistorSubtype;
	const char *current = saved.SubtypeLabel();
	bool savedCustom = *current != '\0' && !saved.IsPreBiasedBJT() &&
	    std::none_of(std::begin(presets), std::end(presets), [&](const Details &preset) { return preset.subtype == saved.subtype; });
	const auto &prior = context.transistorSaved;
	if (context.transistorOriginal != original || saved.subtype != prior.subtype || saved.r1 != prior.r1 || saved.r2 != prior.r2) {
		context.transistorOriginal = original;
		context.transistorSaved = saved;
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
		PushCheckedUndo("Set transistor details: " + comp.name,
		    [apply, saved]() { return apply(saved); }, [apply, updated]() { return apply(updated); });
		draft = saved = context.transistorSaved = updated;
		return true;
	};

	ImGui::PushID("transistor");
	const Details *chosen = nullptr;
	bool chooseCustom = false;
	bool clear = false;
	if (sidebar) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("Transistor subtype");
		ImGui::SetNextItemWidth(-1.f);
		if (ImGui::BeginCombo("##subtype", custom ? "Custom" : (*current ? current : "Unset"))) {
			for (const auto &preset : presets) {
				const char *label = preset.SubtypeLabel();
				if (ImGui::Selectable(label, !custom && strcmp(current, label) == 0)) chosen = &preset;
			}
			chooseCustom = ImGui::Selectable("Custom", custom);
			clear = ImGui::Selectable("Unset", !custom && !*current);
			ImGui::EndCombo();
		}
	} else {
		QuickEditLayout::FieldRow("Subtype");
		bool first = true;
		for (const auto &preset : presets) {
			const char *label = preset.SubtypeLabel();
			if (!first) QuickEditLayout::SameLineIfFits(label);
			first = false;
			bool active = strcmp(current, label) == 0;
			if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
			if (ImGui::SmallButton(label)) chosen = &preset;
			if (active) ImGui::PopStyleColor();
		}
		QuickEditLayout::SameLineIfFits("Custom");
		chooseCustom = ImGui::SmallButton("Custom");
		QuickEditLayout::SameLineIfFits("Clear");
		clear = ImGui::SmallButton("Clear");
	}
	if (chosen) {
		auto next = draft;
		next.subtype = chosen->subtype;
		if (strcmp(current, chosen->SubtypeLabel()) == 0 || save(next)) {
			if (custom) draft = saved;
			custom = false;
		}
	}
	if (chooseCustom && !custom) {
		draft = saved;
		if (!savedCustom) draft.subtype.clear();
		custom = true;
		context.transistorSaveFailed = false;
	}
	if (clear && (saved.subtype.empty() || save({}))) {
		draft = saved;
		custom = false;
		context.transistorSaveFailed = false;
	}

	bool commit = false;
	auto textInput = [&](const char *label, const char *hint, std::string &field, float width) {
		ImGui::PushID(label);
		if (sidebar) ImGui::TextWrapped("%s", label);
		ImGui::SetNextItemWidth(sidebar ? -1.f : width);
		const bool enter = ImGui::InputTextWithHint(sidebar ? "##field" : label, hint, &field, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::PopID();
		return enter;
	};
	if (custom) commit = textInput(sidebar ? "Custom subtype" : "##custom_subtype", "Custom subtype", draft.subtype, DPIF(150));
	const bool editResistors = draft.IsPreBiasedBJT();
	if (editResistors) {
		if (sidebar) {
			commit |= textInput("R1 (input to base)", "e.g. 4.7k", draft.r1, DPIF(190));
			commit |= textInput("R2 (base to emitter)", "e.g. 10k", draft.r2, DPIF(190));
		} else {
			ImGui::TextDisabled("R1");
			ImGui::SameLine(0.f, DPIF(4));
			commit |= textInput("##r1", "4.7k", draft.r1, DPIF(72));
			ImGui::SameLine(0.f, DPIF(8));
			ImGui::TextDisabled("R2");
			ImGui::SameLine(0.f, DPIF(4));
			commit |= textInput("##r2", "10k", draft.r2, DPIF(72));
		}
	}
	bool applied = false;
	if (custom || editResistors) {
		bool changed = draft.subtype != saved.subtype ||
		    (editResistors && (draft.r1 != saved.r1 || draft.r2 != saved.r2));
		if (!sidebar) ImGui::SameLine();
		ImGui::BeginDisabled(!changed);
		bool clicked = ImGui::SmallButton(sidebar ? (custom ? "Apply custom subtype" : "Apply resistor values") : "Apply##qdetails");
		ImGui::EndDisabled();
		applied = changed && (clicked || commit) && save(draft);
		if (applied && saved.subtype.empty()) custom = false;
	}
	if (context.transistorSaveFailed) ImGui::TextUnformatted("Could not save transistor details.");
	ImGui::PopID();
	return applied;
}

bool BoardView::RenderCapacitorEditor(const Component &comp, ComponentTextEditor &editor, bool sidebar) {
	const std::string &original = comp.original_name;
	const std::string saved = m_boardState.GetCapacitorDielectric(original);
	editor.Sync({original, ""}, saved);
	if (!sidebar) QuickEditLayout::FieldRow("Dielec.");
	const bool submitted = sidebar
	    ? TextFieldWithApply("Capacitor dielectric", "e.g. X5R or C0G", editor.draft, saved, true, editor.error)
	    : QuickEditLayout::CompactTextWithApply("cap_dielectric", "e.g. X5R or C0G", DPIF(135), editor.draft, saved, editor.error);
	if (submitted) {
		auto apply = [this, original](const std::string &dielectric) {
			if (!m_boardState.SetCapacitorDielectric(original, dielectric)) return false;
			m_needsRedraw = true;
			return true;
		};
		editor.error = apply(editor.draft) ? nullptr : "Could not save capacitor dielectric.";
		if (!editor.error) {
			const std::string updated = m_boardState.GetCapacitorDielectric(original);
			if (updated != saved)
				PushCheckedUndo("Set capacitor dielectric: " + comp.name,
				    [apply, saved]() { return apply(saved); }, [apply, updated]() { return apply(updated); });
			editor.draft = updated;
			return true;
		}
	}
	if (editor.error) ImGui::TextWrapped("%s", editor.error);
	return false;
}

static bool ParseMaxVoltage(const std::string &text, double &volts) {
	std::istringstream input(text);
	input.imbue(std::locale::classic());
	volts = 0.0;
	input >> std::ws;
	if (input.eof()) return true;
	if (!(input >> volts) || !std::isfinite(volts) || volts <= 0.0) return false;
	std::string unit, extra;
	if (!(input >> unit)) return input.eof();
	return (unit == "V" || unit == "v") && !(input >> extra) && input.eof();
}

bool BoardView::RenderToleranceEditor(const Component &comp, ComponentTextEditor &editor, bool sidebar) {
	const std::string original = comp.original_name;
	const std::string saved = m_boardState.GetComponentTolerance(original);
	editor.Sync({original, ""}, saved);
	const bool submitted = sidebar
	    ? TextFieldWithApply("Tolerance", "e.g. ±5%", editor.draft, saved, true, editor.error)
	    : QuickEditLayout::CompactTextWithApply("tolerance", "±5%", DPIF(58), editor.draft, saved, editor.error);
	if (submitted) {
		auto apply = [this, original](const std::string &value) {
			if (!m_boardState.SetComponentTolerance(original, value)) return false;
			m_needsRedraw = true;
			return true;
		};
		editor.error = apply(editor.draft) ? nullptr : "Could not save tolerance.";
		if (!editor.error) {
			const std::string updated = m_boardState.GetComponentTolerance(original);
			if (updated != saved)
				PushCheckedUndo("Set tolerance: " + comp.name,
				    [apply, saved]() { return apply(saved); }, [apply, updated]() { return apply(updated); });
			editor.draft = updated;
			return true;
		}
	}
	if (editor.error) ImGui::TextWrapped("%s", editor.error);
	return false;
}

bool BoardView::RenderMaxVoltageEditor(ComponentTextEditor &editor, const std::string &component,
    const std::string &pinNumber, const std::string &displayName, bool sidebar) {
	const bool isPin = !pinNumber.empty();
	const double saved = isPin ? m_boardState.GetPinMaxVoltage(component, pinNumber)
	                          : m_boardState.GetComponentMaxVoltage(component);
	const std::string savedText = saved > 0.0 ? FormatVoltage(saved) : "";
	editor.Sync({component, pinNumber}, savedText);
	const char *label = isPin ? "Pin max voltage (V)" : "Max voltage (V)";
	const bool submitted = sidebar
	    ? TextFieldWithApply(label, "e.g. 50 V", editor.draft, savedText, true, editor.error)
	    : QuickEditLayout::CompactTextWithApply(isPin ? "pin_vmax" : "comp_vmax", "50 V", isPin ? DPIF(110) : DPIF(58),
	        editor.draft, savedText, editor.error);
	if (submitted) {
		double volts;
		if (!ParseMaxVoltage(editor.draft, volts)) {
			editor.error = "Enter a positive voltage in volts or leave it blank to clear.";
		} else {
			auto apply = [this, component, pinNumber, isPin](double value) {
				const bool saved = isPin ? m_boardState.SetPinMaxVoltage(component, pinNumber, value)
				                         : m_boardState.SetComponentMaxVoltage(component, value);
				if (saved) m_needsRedraw = true;
				return saved;
			};
			if (volts == saved || apply(volts)) {
				if (volts != saved)
					PushCheckedUndo(std::string(isPin ? "Set pin max voltage: " : "Set max voltage: ") + displayName,
					    [apply, saved]() { return apply(saved); }, [apply, volts]() { return apply(volts); });
				editor.draft = volts > 0.0 ? FormatVoltage(volts) : "";
				editor.error = nullptr;
				return true;
			} else {
				editor.error = "Could not save max voltage.";
			}
		}
	}
	if (editor.error) ImGui::TextWrapped("%s", editor.error);
	return false;
}

void BoardView::RenderComponentStateControls(const Component &component) {
	using State = BoardState;
	const char *labels[] = {"Use board-wide state", "Populated", "Empty / DNP", "Not present", "Copper bypassed"};
	const int boardChoices[] = {State::kRevisionPopulated, State::kRevisionEmpty, State::COPPER_BYPASSED};
	const int revisionChoices[] = {
	    State::kRevisionDefault, State::kRevisionPopulated, State::kRevisionEmpty,
	    State::COPPER_BYPASSED, State::kRevisionAbsent};
	bool saveFailed = false;
	auto selectState = [&](const char *rowLabel, const char *comboId, const std::string &revision, int current,
	                       const int *first, const int *last) {
		QuickEditLayout::FieldRow(rowLabel);
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (!ImGui::BeginCombo(comboId, labels[current])) return;
		for (auto choice = first; choice != last; ++choice) {
			if (ImGui::Selectable(labels[*choice], current == *choice) && current != *choice)
				saveFailed = !ChangeComponentState(component, revision, *choice);
		}
		ImGui::EndCombo();
	};

	const auto &original = component.original_name;
	selectState("Board", "##board_state", "", m_boardState.GetComponentState(original, ""),
	    std::begin(boardChoices), std::end(boardChoices));
	if (!m_boardState.revisions.empty()) {
		if (m_boardState.activeRevision.empty()) {
			if (std::find(m_boardState.revisions.begin(), m_boardState.revisions.end(), m_contextRevision) == m_boardState.revisions.end())
				m_contextRevision = m_boardState.revisions.front();
			QuickEditLayout::FieldRow("Edit rev");
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##context_rev", m_contextRevision.c_str())) {
				for (const auto &candidate : m_boardState.revisions)
					if (ImGui::Selectable(candidate.c_str(), m_contextRevision == candidate)) m_contextRevision = candidate;
				ImGui::EndCombo();
			}
		}
		const std::string &revision = m_boardState.activeRevision.empty() ? m_contextRevision : m_boardState.activeRevision;
		selectState("Rev state", "##rev_state", revision, m_boardState.GetRevisionComponentState(revision, original),
		    std::begin(revisionChoices), std::end(revisionChoices));
	}
	if (saveFailed) {
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(1);
		ImGui::TextUnformatted("Could not save component status.");
	}
}

void BoardView::RenderComponentContextMenu(ContextMenuState &context, const ImVec2 &pos) {
	char (&contextbufnew)[10240] = context.newAnnotationBuffer;
	const auto &s_ctxComp = context.component;
	// ── COMPONENT EXTRAS ────────────────────────────────────────
	if (s_ctxComp && !s_ctxComp->name.empty()) {
		const bool isTestPad = !s_ctxComp->is_dummy() && (s_ctxComp->component_type == kComponentTypeTestPad ||
		    m_boardState.testPadOutlines.count(s_ctxComp->original_name) ||
		    std::any_of(s_ctxComp->pins.begin(), s_ctxComp->pins.end(),
		        [](const std::shared_ptr<Pin> &pin) { return pin->type == Pin::kPinTypeTestPad; }));
		if (isTestPad && QuickEditLayout::BeginFieldTable("##qe_testpad_tbl", 68.f)) {
			bool round = TestPadPackageOutline(*s_ctxComp) == BoardState::kTestPadOutlineCircle;
			QuickEditLayout::FieldRow("Outline");
			if (round) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
			bool circleClicked = ImGui::SmallButton("Circle##testpadoutline");
			if (round) ImGui::PopStyleColor();
			ImGui::SameLine();
			if (!round) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
			bool squareClicked = ImGui::SmallButton("Square##testpadoutline");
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
			if (s_ctxComp->pins.size() == 2) {
				QuickEditLayout::SameLineIfFits("Split into two test pads");
				if (ImGui::SmallButton("Split into two test pads")) {
					if (SplitTestPad(*s_ctxComp, context.pinEntity)) {
						contextbufnew[0] = 0;
						m_annotationnew_retain = false;
						m_annotationedit_retain = false;
						ImGui::EndTable();
						ImGui::CloseCurrentPopup();
						return;
					} else {
						m_undoRedoError = "Could not split this test pad.";
					}
				}
			}
			ImGui::EndTable();
		}

		// Offer to combine nearby one-pin parts. Their pins keep their own net
		// assignments, so the components do not need to share a net.
		if (s_ctxComp->pins.size() == 1) {
			const auto &terminal = s_ctxComp->pins.front();
			bool startedMergeTable = false;
			for (const auto &neighbor : m_board->Components()) {
				if (neighbor == s_ctxComp || neighbor->pins.size() != 1 || !BoardElementIsVisible(neighbor)) continue;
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
				if (!startedMergeTable) {
					if (!QuickEditLayout::BeginFieldTable("##qe_merge_tbl", 68.f)) break;
					QuickEditLayout::FieldRow("Merge");
					startedMergeTable = true;
				} else {
					QuickEditLayout::SameLineIfFits(("Merge with " + neighbor->name).c_str());
				}
				std::string button = "Merge with " + neighbor->name + "##merge_" + neighbor->original_name;
				if (!ImGui::SmallButton(button.c_str())) continue;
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
			if (startedMergeTable) ImGui::EndTable();
		}

		RenderComponentActionsContextMenu(context, pos);
	}
}
