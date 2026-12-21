#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "annotations.h"
#include "ComponentTypes.h"
#include "NetColor.h"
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

void BoardView::RenderNetContextMenu(ContextMenuState &context) {
	char (&contextbufnew)[10240] = context.newAnnotationBuffer;
	std::string &net = context.netName;
	Net *&s_ctxNet = context.net;
	const bool hasNet = s_ctxNet && !net.empty();
	const bool hasMultiNet = m_selectedNets.size() > 1;
	const bool canAutoColorComp = context.component && context.component->pins.size() >= 2;
	if (!hasNet && !hasMultiNet && !canAutoColorComp) return;

	// ── NET ─────────────────────────────────────────────────────
	if (hasNet) {
		ImGui::Spacing();
		auto cit = m_boardState.netColors.find(s_ctxNet->original_name);
		const bool has_color = cit != m_boardState.netColors.end() && cit->second != 0u;
		ImGui::PushStyleColor(ImGuiCol_Text, QuickEditLayout::NetHeadingColor());
		ImGui::SeparatorText(("Net · " + net).c_str());
		ImGui::PopStyleColor();
		if (has_color) {
			ImGui::SameLine();
			ImVec4 swatch = ImGui::ColorConvertU32ToFloat4(RingColorForNetColor(cit->second));
			if (ImGui::ColorButton("##ctx_net_swatch", swatch, ImGuiColorEditFlags_NoAlpha, ImVec2(DPIF(16), DPIF(16)))) {
				OpenNetColorDialog({s_ctxNet->original_name}, s_ctxNet->name);
				contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SetItemTooltip("Edit custom color for %s", s_ctxNet->name.c_str());
		}
	} else {
		ImGui::Spacing();
		ImGui::SeparatorText(hasMultiNet ? "Selected Nets" : "Component Nets");
	}

	if (!QuickEditLayout::BeginFieldTable("##qe_net_tbl", 68.f)) return;

	if (hasNet) {
		QuickEditLayout::FieldRow("Actions");
		if (ImGui::SmallButton("Rename Net")) {
			OpenNetRename(*s_ctxNet, s_ctxNet->name);
			contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		{
			const char *cb = ImGui::GetClipboardText();
			if (cb && cb[0]) {
				std::string pblbl = std::string("\"") + cb + "\"##cbnet";
				QuickEditLayout::SameLineIfFits(pblbl.c_str());
				if (ImGui::SmallButton(pblbl.c_str())) {
					OpenNetRename(*s_ctxNet, cb);
					m_needsRedraw = true; contextbufnew[0] = 0;
					m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
				ImGui::SetItemTooltip("Rename net from clipboard");
			}
		}
		{
			auto it = m_boardState.netVoltages.find(s_ctxNet->original_name);
			bool has_voltage = (it != m_boardState.netVoltages.end()) &&
			                   (it->second.has_expected || it->second.has_actual);
			const char *vlbl = has_voltage ? "Edit voltage" : "Set voltage";
			QuickEditLayout::SameLineIfFits(vlbl);
			if (ImGui::SmallButton(vlbl)) {
				m_voltageDialogNetOriginal = s_ctxNet->original_name;
				m_voltageDialogNetDisplay  = s_ctxNet->name;
				if (it != m_boardState.netVoltages.end()) {
					if (it->second.has_expected)
						snprintf(m_voltageExpectedBuf, sizeof(m_voltageExpectedBuf), "%g", it->second.expected);
					else m_voltageExpectedBuf[0] = '\0';
					if (it->second.has_actual)
						snprintf(m_voltageActualBuf, sizeof(m_voltageActualBuf), "%g", it->second.actual);
					else m_voltageActualBuf[0] = '\0';
				} else {
					m_voltageExpectedBuf[0] = '\0';
					m_voltageActualBuf[0]   = '\0';
				}
				m_showVoltageDialog = true; contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}
		{
			auto cit = m_boardState.netColors.find(s_ctxNet->original_name);
			const bool has_color = cit != m_boardState.netColors.end() && cit->second != 0u;
			const char *clbl = has_color ? "Edit color" : "Set color";
			QuickEditLayout::SameLineIfFits(clbl);
			if (ImGui::SmallButton(clbl)) {
				OpenNetColorDialog({s_ctxNet->original_name}, s_ctxNet->name);
				contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			if (has_color) {
				QuickEditLayout::SameLineIfFits("Clear color");
				if (ImGui::SmallButton("Clear color")) {
					ClearNetColorsWithUndo({s_ctxNet->original_name});
					contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
			}
		}
		if (canAutoColorComp) {
			QuickEditLayout::SameLineIfFits("Auto-color nets\xe2\x80\xa6");
			if (ImGui::SmallButton("Auto-color nets\xe2\x80\xa6")) {
				OpenAutoColorNetsDialog({}, context.component);
				contextbufnew[0] = 0;
				m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SetItemTooltip("Assign a color gradient across this component's nets");
		}
	} else if (canAutoColorComp) {
		QuickEditLayout::FieldRow("Colors");
		if (ImGui::SmallButton("Auto-color nets\xe2\x80\xa6")) {
			OpenAutoColorNetsDialog({}, context.component);
			contextbufnew[0] = 0;
			m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SetItemTooltip("Assign a color gradient across this component's nets");
	}

	if (hasMultiNet) {
		QuickEditLayout::FieldRow("Selected");
		ImGui::TextColored(QuickEditLayout::MultiNetHeadingColor(), "(%zu)", m_selectedNets.size());
		ImGui::SameLine();
		if (ImGui::SmallButton("Set color##multinet")) {
			OpenNetColorDialog(m_selectedNets);
			contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		QuickEditLayout::SameLineIfFits("Auto-color gradient");
		if (ImGui::SmallButton("Auto-color gradient")) {
			OpenAutoColorNetsDialog(m_selectedNets, context.component);
			contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		bool anySelCol = false;
		for (const auto &orig : m_selectedNets) {
			if (m_boardState.netColors.count(orig)) { anySelCol = true; break; }
		}
		if (anySelCol) {
			QuickEditLayout::SameLineIfFits("Clear colors##multinet");
			if (ImGui::SmallButton("Clear colors##multinet")) {
				ClearNetColorsWithUndo(m_selectedNets);
				contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}
	}

	ImGui::EndTable();
}
