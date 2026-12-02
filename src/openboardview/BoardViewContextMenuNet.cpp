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
			m_renameType     = "net";
			m_renameOriginal = s_ctxNet->original_name;
			strncpy(m_renameBuf, s_ctxNet->name.c_str(), sizeof(m_renameBuf) - 1);
			m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
			m_showRenameDialog = true;
			contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		{
			const char *cb = ImGui::GetClipboardText();
			if (cb && cb[0]) {
				ImGui::SameLine();
				std::string pblbl = std::string("\"") + cb + "\"##cbnet";
				if (ImGui::SmallButton(pblbl.c_str())) {
					std::string original = s_ctxNet->original_name;
					std::string oldName = s_ctxNet->name;
					std::string newName = cb;
					auto absorbed = DoRenameNet(original, newName);
					PushUndo("Rename net " + oldName + " -> " + newName,
					    [this, original, oldName, absorbed]() { UndoRenameNet(original, oldName, absorbed); },
					    [this, original, newName]() { DoRenameNet(original, newName); });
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
	}


}
