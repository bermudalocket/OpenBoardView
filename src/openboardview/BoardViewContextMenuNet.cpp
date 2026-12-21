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
	// ── NET ─────────────────────────────────────────────────────
	if (s_ctxNet && !net.empty()) {
		ImGui::Separator();
		ImGui::TextColored(ImVec4(0.6f, 1.0f, 0.7f, 1.0f), "Net: %s", net.c_str());

		std::string lbl = "Rename Net";
		if (ImGui::Button(lbl.c_str())) {
			OpenNetRename(*s_ctxNet, s_ctxNet->name);
			contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		{
			const char *cb = ImGui::GetClipboardText();
			if (cb && cb[0]) {
				ImGui::SameLine();
				std::string pblbl = std::string("\"") + cb + "\"##cbnet";
				if (ImGui::SmallButton(pblbl.c_str())) {
					OpenNetRename(*s_ctxNet, cb);
					m_needsRedraw = true; contextbufnew[0] = 0;
					m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
			}
		}
		{
			auto it = m_boardState.netVoltages.find(s_ctxNet->original_name);
			bool has_voltage = (it != m_boardState.netVoltages.end()) &&
			                   (it->second.has_expected || it->second.has_actual);
			std::string vlbl = has_voltage ? "Edit voltage" : "Set voltage";
			if (ImGui::Button(vlbl.c_str())) {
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
			ImGui::SameLine();
			if (has_color) {
				ImVec4 swatch = ImGui::ColorConvertU32ToFloat4(RingColorForNetColor(cit->second));
				if (ImGui::ColorButton("##ctx_net_swatch", swatch, ImGuiColorEditFlags_NoAlpha, ImVec2(DPIF(20), DPIF(20)))) {
					OpenNetColorDialog({s_ctxNet->original_name}, s_ctxNet->name);
					contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
				ImGui::SetItemTooltip("Edit custom color for %s", s_ctxNet->name.c_str());
				ImGui::SameLine();
			}
			if (ImGui::Button(has_color ? "Edit color" : "Set color")) {
				OpenNetColorDialog({s_ctxNet->original_name}, s_ctxNet->name);
				contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			if (has_color) {
				ImGui::SameLine();
				if (ImGui::Button("Clear color")) {
					ClearNetColorsWithUndo({s_ctxNet->original_name});
					contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
			}
		}
	}
	if (m_selectedNets.size() > 1) {
		ImGui::Separator();
		ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f), "Selected nets (%zu)", m_selectedNets.size());
		if (ImGui::Button("Set color for selected")) {
			OpenNetColorDialog(m_selectedNets);
			contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Auto-color gradient")) {
			OpenAutoColorNetsDialog(m_selectedNets, context.component);
			contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		bool anySelCol = false;
		for (const auto &orig : m_selectedNets) {
			if (m_boardState.netColors.count(orig)) { anySelCol = true; break; }
		}
		if (anySelCol) {
			ImGui::SameLine();
			if (ImGui::Button("Clear selected colors")) {
				ClearNetColorsWithUndo(m_selectedNets);
				contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
		}
	}


}
