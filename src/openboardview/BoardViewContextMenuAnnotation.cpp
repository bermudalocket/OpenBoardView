#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "annotations.h"
#include "ComponentTypes.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "LengthInputs.h"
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

void BoardView::RenderAnnotationContextMenu(ContextMenuState &context, double tx, double ty) {
	char (&contextbuf)[10240] = context.annotationBuffer;
	char (&contextbufnew)[10240] = context.newAnnotationBuffer;
	std::string &pin = context.pin;
	const std::string partn = context.component ? context.component->name : "";
	std::string &net = context.netName;
	// ── ANNOTATION ──────────────────────────────────────────────
	{
		if (m_annotation_clicked_id >= 0) {
			if (m_annotationedit_retain || (m_annotation_clicked_id >= 0)) {
				Annotation ann = m_annotations.annotations[m_annotation_clicked_id];
				if (!m_annotationedit_retain) {
					snprintf(contextbuf, sizeof(contextbuf), "%s", ann.note.c_str());
					m_annotationedit_retain = true;
					m_annotationnew_retain  = false;
				}
				ImGui::Text("%c(%.2f, %.2f mm) %s, %s%c%s%c",
				            m_current_side ? 'B' : 'T', tx * LengthInputs::MmPerMil, ty * LengthInputs::MmPerMil,
				            ann.net.c_str(), ann.part.c_str(),
				            ann.part.size() && ann.pin.size() ? '[' : ' ',
				            ann.pin.c_str(),
				            ann.part.size() && ann.pin.size() ? ']' : ' ');
				ImGui::InputTextMultiline("##annotationedit", contextbuf, sizeof(contextbuf),
				    ImVec2(-1.f, ImGui::GetTextLineHeight() * 4), 0, NULL, contextbuf);
				const bool canValidate = ImGui::IsItemActive() || !ImGui::IsAnyItemActive();
				ImGui::TextUnformatted("Align:");
				const char *alignments[] = {"L##aln", "C##aln", "R##aln"};
				for (int align = 0; align < 3; ++align) {
					ImGui::SameLine();
					if (ImGui::SmallButton(alignments[align])) {
						m_annotations.annotations[m_annotation_clicked_id].align = align;
						m_annotations.UpdateAlign(ann.id, align);
						m_needsRedraw = true;
						ImGui::CloseCurrentPopup();
						return;
					}
				}
				if (ImGui::Button("Update##1") || (canValidate && keybindings.isPressed("Validate"))) {
					m_annotationedit_retain = false;
					m_annotations.Update(m_annotations.annotations[m_annotation_clicked_id].id, contextbuf);
					m_annotations.GenerateList();
					m_needsRedraw = true;
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Cancel##1")) {
					ImGui::CloseCurrentPopup();
					m_annotationnew_retain = false;
				}
			}
		}
		if ((m_annotation_clicked_id < 0) && (m_annotationnew_retain == false)) {
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("Annotations ·");
			ImGui::SameLine();
			if (partn.empty() && net.empty()) {
				ImGui::TextDisabled("%c(%.2f, %.2f mm)",
				    m_current_side ? 'B' : 'T', tx * LengthInputs::MmPerMil, ty * LengthInputs::MmPerMil);
			} else {
				ImGui::Text("%s %s%c%s%c",
				    net.c_str(), partn.c_str(),
				    partn.empty() || pin.empty() ? ' ' : '[',
				    pin.c_str(),
				    partn.empty() || pin.empty() ? ' ' : ']');
			}
			ImGui::SameLine();
		}
		if (!m_annotationnew_retain && m_annotation_clicked_id < 0) {
			if (ImGui::SmallButton("New annotation##1")) {
				contextbufnew[0]        = 0;
				m_annotationnew_retain  = true;
				m_annotation_clicked_id = -1;
				m_annotationedit_retain = false;
				ImGui::SetKeyboardFocusHere();
			}
		}
		if (m_annotationnew_retain) {
			ImGui::InputTextMultiline("##annotationnew", contextbufnew, sizeof(contextbufnew),
			    ImVec2(-1.f, ImGui::GetTextLineHeight() * 4), 0, NULL, contextbufnew);
			const bool canValidate = ImGui::IsItemActive() || !ImGui::IsAnyItemActive();
			if (ImGui::Button("Apply##1") || (canValidate && keybindings.isPressed("Validate"))) {
				m_annotationnew_retain = false;
				// Default label position: 80 screen-pixels up-right in board space
				double lx = tx + 80.0 / m_scale;
				double ly = ty + 80.0 / m_scale;
				m_annotations.Add(m_current_side, tx, ty, lx, ly, 1, net.c_str(), partn.c_str(), pin.c_str(), contextbufnew);
				m_annotations.GenerateList();
				m_needsRedraw = true;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel##newann")) {
				m_annotationnew_retain = false;
			}
			ImGui::SameLine();
		}
		if ((m_annotation_clicked_id >= 0) && (ImGui::Button("Remove"))) {
			m_annotations.Remove(m_annotations.annotations[m_annotation_clicked_id].id);
			m_annotations.GenerateList();
			m_needsRedraw = true;
			ImGui::CloseCurrentPopup();
		}
	}

}
