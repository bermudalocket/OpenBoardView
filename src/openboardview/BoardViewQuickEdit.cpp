#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "ComponentTypes.h"
#include "GUI/DPI.h"
#include "imgui/imgui.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>

void BoardView::QuickEditDialog(void) {
	if (m_showQuickEditDialog) {
		ImGui::SetNextWindowSize(ImVec2(DPI(720), 0), ImGuiCond_Appearing);
		ImGui::OpenPopup("Quick Edit##quickedit");
		m_showQuickEditDialog = false;
		m_quickEditAlignPinsFailed = false;
	}
	if (!ImGui::BeginPopupModal("Quick Edit##quickedit", nullptr,
	                            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) return;

	std::shared_ptr<Component> comp;
	if (m_board) {
		for (const auto &candidate : m_board->Components()) {
			if (candidate->original_name == m_quickEditCompOriginal) { comp = candidate; break; }
		}
	}
	if (!comp) {
		ImGui::TextDisabled("Component is no longer available.");
		if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	const std::string original = comp->original_name;
	if (ImGui::IsWindowAppearing()) {
		m_quickEditValueRevision = m_boardState.activeRevision;
		m_quickEditValue = m_boardState.GetAssignedComponentMeasurement(original, m_quickEditValueRevision);
		m_quickEditValueSaveFailed = false;
	}
	ImGui::Text("Component");
	ImGui::SameLine();
	ImGui::TextColored(ImVec4(0.30f, 0.52f, 0.92f, 1.f), "%s", comp->name.c_str());
	ImGui::Separator();

	if (ImGui::BeginTable("##quickeditrename", 2, ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, DPI(150));
		ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0); ImGui::Text("Rename REFDES");
		ImGui::TableSetColumnIndex(1);
		ImGui::SetNextItemWidth(DPI(190));
		bool renameCommit = ImGui::InputText("##quickeditname", m_quickEditNameBuf, sizeof(m_quickEditNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		if (ImGui::Button("Apply##quickeditrename") || renameCommit) {
			std::string oldName = comp->name;
			EComponentType oldType = comp->component_type;
			std::string newName = m_quickEditNameBuf;
			size_t digit = 0;
			while (digit < newName.size() && !(newName[digit] >= '0' && newName[digit] <= '9')) ++digit;
			std::string prefix = newName.substr(0, digit);
			EComponentType newType = prefix.empty() ? oldType : ClassifyByRefdes(prefix);
			DoRenameComponent(original, newName);
			DoSetComponentType(original, newType);
			PushUndo("Rename " + oldName + " -> " + newName,
			    [this, original, oldName, oldType]() { DoRenameComponent(original, oldName); DoSetComponentType(original, oldType); },
			    [this, original, newName, newType]() { DoRenameComponent(original, newName); DoSetComponentType(original, newType); });
			m_needsRedraw = true;
		}
		const char *prefixes[] = {"R", "C", "L", "D", "U", "Q", "J", "F", "TP", "FL"};
		for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
			if (i) ImGui::SameLine();
			std::string id = std::string(prefixes[i]) + "##quickprefix" + std::to_string(i);
			if (!ImGui::SmallButton(id.c_str())) continue;
			size_t digit = 0;
			while (digit < comp->name.size() && !(comp->name[digit] >= '0' && comp->name[digit] <= '9')) ++digit;
			std::string oldName = comp->name;
			EComponentType oldType = comp->component_type;
			std::string newName = std::string(prefixes[i]) + comp->name.substr(digit);
			EComponentType newType = ClassifyByRefdes(prefixes[i]);
			DoRenameComponent(original, newName); DoSetComponentType(original, newType);
			strncpy(m_quickEditNameBuf, newName.c_str(), sizeof(m_quickEditNameBuf) - 1);
			m_quickEditNameBuf[sizeof(m_quickEditNameBuf) - 1] = '\0';
			PushUndo("Rename " + oldName + " -> " + newName,
			    [this, original, oldName, oldType]() { DoRenameComponent(original, oldName); DoSetComponentType(original, oldType); },
			    [this, original, newName, newType]() { DoRenameComponent(original, newName); DoSetComponentType(original, newType); });
			m_needsRedraw = true;
		}
		ImGui::EndTable();
	}

	ImGui::Separator();
	if (RenderComponentValueScope(m_quickEditValueRevision)) {
		m_quickEditValue = m_boardState.GetAssignedComponentMeasurement(original, m_quickEditValueRevision);
		m_quickEditValueSaveFailed = false;
	}
	if (ImGui::BeginTable("##quickeditvalue", 2, ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, DPI(150));
		ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0); ImGui::Text("Value");
		ImGui::TableSetColumnIndex(1);
		const auto &boardValue = m_boardState.GetAssignedComponentMeasurement(original, "");
		std::string hint;
		if (!m_quickEditValueRevision.empty() && !boardValue.empty()) hint = "Board default: " + boardValue;
		ImGui::SetNextItemWidth(DPI(190));
		bool valueCommit = ImGui::InputTextWithHint("##quickeditvalueinput", hint.c_str(), &m_quickEditValue,
		                                           ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		if (ImGui::Button("Set##quickeditvalue") || valueCommit)
			m_quickEditValueSaveFailed = !ChangeComponentValue(*comp, m_quickEditValueRevision, m_quickEditValue);
		if (!m_quickEditValueRevision.empty() && !m_boardState.GetAssignedComponentMeasurement(original, m_quickEditValueRevision).empty()) {
			ImGui::SameLine();
			if (ImGui::Button("Use board default")) {
				m_quickEditValueSaveFailed = !ChangeComponentValue(*comp, m_quickEditValueRevision, "");
				if (!m_quickEditValueSaveFailed) m_quickEditValue.clear();
			}
		}
		const char *values[] = {"0Ω", "1Ω", "10Ω", "100Ω", "1k", "10k", "100k", "1M", "1n", "100n", "1µ", "100nF", "120nF", "470nF", "1uF", "2.2uF"};
		for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
			if (i % 8) ImGui::SameLine();
			std::string id = std::string(values[i]) + "##quickvalue" + std::to_string(i);
			if (ImGui::SmallButton(id.c_str())) {
				m_quickEditValue = values[i];
				m_quickEditValueSaveFailed = !ChangeComponentValue(*comp, m_quickEditValueRevision, m_quickEditValue);
			}
		}
		if (m_quickEditValueSaveFailed) ImGui::TextUnformatted("Could not save the value.");
		ImGui::EndTable();
	}

	ImGui::Separator();
	ImGui::Text("Board-wide state (all revisions)");
	bool empty = m_boardState.componentEmpty.count(original) != 0;
	if (ImGui::Button(empty ? "Mark as POPULATED" : "Mark as EMPTY")) {
		auto apply = [this, original](bool isEmpty) {
			if (isEmpty) m_boardState.SetComponentEmpty(original);
			else m_boardState.RemoveComponentEmpty(original);
			m_needsRedraw = true;
		};
		apply(!empty);
		PushUndo((empty ? "Mark populated: " : "Mark empty: ") + comp->name,
		    [apply, empty]() { apply(empty); }, [apply, empty]() { apply(!empty); });
	}
	ImGui::SameLine();
	if (ImGui::Button("DNP##quickeditdnp") && !empty) {
		m_boardState.SetComponentEmpty(original);
		PushUndo("Mark empty: " + comp->name,
		    [this, original]() { m_boardState.RemoveComponentEmpty(original); m_needsRedraw = true; },
		    [this, original]() { m_boardState.SetComponentEmpty(original); m_needsRedraw = true; });
		m_needsRedraw = true;
	}
	if (!m_boardState.revisions.empty()) {
		if (m_boardState.activeRevision.empty()) {
			if (std::find(m_boardState.revisions.begin(), m_boardState.revisions.end(), m_contextRevision) == m_boardState.revisions.end()) m_contextRevision = m_boardState.revisions.front();
			if (ImGui::BeginCombo("Revision to edit##quickedit", m_contextRevision.c_str())) {
				for (const auto &revision : m_boardState.revisions)
					if (ImGui::Selectable(revision.c_str(), m_contextRevision == revision)) m_contextRevision = revision;
				ImGui::EndCombo();
			}
		}
		const std::string revision = m_boardState.activeRevision.empty() ? m_contextRevision : m_boardState.activeRevision;
		const char *states[] = {"Use board-wide state", "Populated", "EMPTY / DNP", "Not present"};
		int state = revision.empty() ? BoardState::kRevisionDefault : m_boardState.GetRevisionComponentState(revision, original);
		const char *preview = states[state >= 0 && state <= BoardState::kRevisionAbsent ? state : 0];
		if (!revision.empty() && ImGui::BeginCombo("Revision status##quickedit", preview)) {
			for (int next = BoardState::kRevisionDefault; next <= BoardState::kRevisionAbsent; ++next) {
				if (!ImGui::Selectable(states[next], next == state)) continue;
				auto apply = [this, original, revision](int value) {
					if (value == BoardState::kRevisionDefault) m_boardState.RemoveRevisionComponentState(revision, original);
					else m_boardState.SetRevisionComponentState(revision, original, value);
					m_needsRedraw = true;
				};
				apply(next);
				PushUndo("Change " + comp->name + " status for " + revision,
				    [apply, state]() { apply(state); }, [apply, next]() { apply(next); });
			}
			ImGui::EndCombo();
		}
	}

	ImGui::Separator();
	if (ImGui::Button("Move##quickeditmove")) {
		m_componentMoving = comp;
		m_componentMoveActive = true;
		m_componentMoveAccum = {0.f, 0.f};
		m_componentMoveRotation = 0.f;
		m_componentMoveAxis = 0;
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine(); ImGui::Text("Rotate:"); ImGui::SameLine();
	const struct { const char *label; float angle; } rotations[] = {{"↺ CCW", -90.f}, {"↻ CW", 90.f}, {"180°", 180.f}};
	for (size_t i = 0; i < sizeof(rotations) / sizeof(rotations[0]); ++i) {
		if (i) ImGui::SameLine();
		std::string id = std::string(rotations[i].label) + "##quickrot" + std::to_string(i);
		if (!ImGui::SmallButton(id.c_str())) continue;
		const float angle = rotations[i].angle;
		DoRotateComponent(comp, angle);
		PushUndo("Rotate " + comp->name,
		    [this, comp, angle]() { DoRotateComponent(comp, -angle); },
		    [this, comp, angle]() { DoRotateComponent(comp, angle); });
		m_needsRedraw = true;
	}
	ImGui::Separator();
	ImGui::Text("Resize:");
	ImGui::SameLine();
	for (size_t i = 0; i < config.quickResizeButtons.size(); ++i) {
		const QuickResizeButton &preset = config.quickResizeButtons[i];
		if (preset.pinCount && comp->pins.size() != static_cast<size_t>(preset.pinCount)) continue;
		if (i && i % 8) ImGui::SameLine();
		std::string id = preset.label + "##quickresize" + std::to_string(i);
		if (!ImGui::SmallButton(id.c_str())) continue;
		float oldW = comp->omax.x - comp->omin.x;
		float oldH = comp->omax.y - comp->omin.y;
		auto sizeIt = m_boardState.componentSizes.find(original);
		if (sizeIt != m_boardState.componentSizes.end()) { oldW = sizeIt->second.w; oldH = sizeIt->second.h; }
		if (oldW <= 0.f || oldH <= 0.f) continue;
		auto packageIt = m_boardState.componentPackages.find(original);
		std::string oldPackage = packageIt == m_boardState.componentPackages.end() ? "" : packageIt->second;
		std::string newPackage = preset.pinCount == 3 ? "SOT-23-3" : "";
		ResizeComponentTo(comp, preset.width, preset.height);
		m_boardState.SetComponentSize(original, preset.width, preset.height);
		m_boardState.SetComponentPackage(original, newPackage);
		const float newW = preset.width, newH = preset.height;
		PushUndo("Resize " + comp->name,
		    [this, comp, original, oldW, oldH, oldPackage]() {
			    ResizeComponentTo(comp, oldW, oldH);
			    m_boardState.SetComponentSize(original, oldW, oldH);
			    m_boardState.SetComponentPackage(original, oldPackage);
			    m_needsRedraw = true;
		    },
		    [this, comp, original, newW, newH, newPackage]() {
			    ResizeComponentTo(comp, newW, newH);
			    m_boardState.SetComponentSize(original, newW, newH);
			    m_boardState.SetComponentPackage(original, newPackage);
			    m_needsRedraw = true;
		    });
		m_needsRedraw = true;
	}

	if (comp->pins.size() == 2) {
		ImGui::BeginDisabled(!ComponentOutlineIsValid(*comp));
		if (ImGui::Button("Align two pins")) m_quickEditAlignPinsFailed = !AlignTwoTerminalPins(comp);
		ImGui::SetItemTooltip("Center both pins at opposite ends of the footprint.");
		ImGui::EndDisabled();
		if (m_quickEditAlignPinsFailed) ImGui::TextUnformatted("Could not save pin alignment.");
	}

	ImGui::Separator();
	if (ImGui::Button("Close##quickeditclose") || keybindings.isPressed("CloseDialog")) ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}
