#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "annotations.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>


void BoardView::ContextMenu(void) {
	bool dummy                       = true;
	auto &context = m_contextMenu;
	char (&contextbuf)[10240] = context.annotationBuffer;
	std::string &pin = context.pin;
	std::string &pin_num = context.pinNumber;
	std::string &pin_original_num = context.pinOriginalNumber;
	std::string &pin_owner_original = context.pinOwnerOriginal;
	std::string &partn = context.componentName;
	std::string &net = context.netName;
	bool &has_pin_ctx = context.hasPinContext;
	Net *&s_ctxNet = context.net;
	Component *&s_ctxComp = context.component;
	Pin *&s_ctxPin = context.pinEntity;
	double tx, ty;

	ImVec2 pos = ScreenToCoord(m_showContextMenuPos.x, m_showContextMenuPos.y);

	/*
	 * So we don't have dozens of near-same-spot annotation points, we truncate
	 * back to integer levels, which still gives us 1-thou precision
	 */
	tx = trunc(pos.x);
	ty = trunc(pos.y);

	/*
	 * Originally the dialog was to follow the cursor but it proved to be an overkill
	 * to try adjust things to keep it within the bounds of the window so as to not
	 * lose the buttons.
	 *
	 * Now it's kept at a fixed point.
	 */
	ImGui::SetNextWindowPos(ImVec2(DPIF(50), DPIF(50)));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	if (ImGui::BeginPopupModal("Annotations", &dummy, ImGuiWindowFlags_AlwaysAutoResize)) {

		if (m_showContextMenu) {
			contextbuf[0]      = 0;
			m_showContextMenu  = false;
			context.pinMaxVoltage = {};
			for (auto &ann : m_annotations.annotations) ann.hovered = false;
		}

		/*
		 * For the new annotation possibility, we need to detect our various
		 * attributes that we can bind to, such as pin, net, part
		 */
		{
			/*
			 * we're going to go through all the possible items we can annotate at this position and offer them
			 */

			float min_dist = m_pinDiameter * 1.0f;

			/*
			 * find the closest pin, starting at no more than
			 * 1 radius away
			 */
			min_dist *= min_dist; // all distance squared
			Pin *selection = nullptr;
			for (auto &pin : m_board->Pins()) {
				if (BoardElementIsVisible(pin->GetComponent())) {
					float dx   = pin->position.x - pos.x;
					float dy   = pin->position.y - pos.y;
					float dist = dx * dx + dy * dy;
					if (dist < min_dist) {
						selection = pin.get();
						min_dist  = dist;
					}
				}
			}

			/*
			 * If there was a pin selected, we can extract net/part off it
			 */

			if (selection != nullptr) {
				s_ctxNet         = selection->net;
				s_ctxComp        = selection->GetComponent().get();
				s_ctxPin         = selection;
				pin              = selection->name;
				pin_num          = selection->number;
				pin_original_num = selection->original_number;
				pin_owner_original = selection->original_component_name.empty() ? selection->GetComponent()->original_name : selection->original_component_name;
				partn            = selection->GetComponent()->name;
				net              = selection->net ? selection->net->name : "";
				has_pin_ctx      = true;
			} else {
				has_pin_ctx  = false;
				s_ctxNet     = nullptr;
				s_ctxPin     = nullptr;
				s_ctxComp    = nullptr;
				partn.clear();
				net.clear();
				pin.clear();

				/*
				 * ELSE if we didn't get a pin selected, we can still
				 * check for a part.
				 *
				 * There is a problem where we can be on two parts
				 * but haven't decided what to do in such a situation
				 */

				for (auto &part : m_board->Components()) {
					if (!BoardElementIsVisible(part)) continue;
					if (ComponentOutlineContains(*part, pos)) {
						s_ctxComp = part.get();
						partn     = part->name;

						ImGui::SameLine();
					}

				} // for each part
			}

			RenderComponentContextMenu(context, pos);
			RenderNetContextMenu(context);
			RenderPinContextMenu(context);
			RenderAnnotationContextMenu(context, tx, ty);
			// the position.
		}

		ImGui::SameLine();
		if (ImGui::Button("Cancel##2") || keybindings.isPressed("CloseDialog")) {
			m_annotationnew_retain  = false;
			m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	ImGui::PopStyleVar();

	/** if the dialog was closed by using the (X) icon **/
	if (!dummy) {
		m_annotationnew_retain  = false;
		m_annotationedit_retain = false;
	}
}
