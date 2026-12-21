#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "LengthInputs.h"
#include "QuickEditLayout.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

void BoardView::OpenBoardContextMenu(const ImVec2 &screenPosition) {
	auto &context = m_contextMenu;
	context = {};
	context.position = ScreenToCoord(screenPosition.x, screenPosition.y);
	m_componentEditorFocus = ComponentEditorFocus::Default;
	m_annotation_clicked_id = config.showAnnotations && AnnotationIsHovered() ? m_annotation_last_hovered : -1;

	if (const auto pin = FindPinAt(context.position)) {
		context.pinEntity = pin.get();
		context.component = pin->GetComponent();
	}
	if (const auto *pin = context.pinEntity) {
		context.net = pin->net;
		context.netName = pin->net ? pin->net->name : "";
		context.pin = pin->name;
		context.pinNumber = pin->number;
		context.pinOriginalNumber = pin->original_number;
		context.pinOwnerOriginal = pin->original_component_name.empty()
		    ? context.component->original_name : pin->original_component_name;
		snprintf(context.pinNetDraft, sizeof(context.pinNetDraft), "%s", context.netName.c_str());
	} else {
		for (const auto &component : m_board->Components()) {
			if (BoardElementIsVisible(component) && ComponentOutlineContains(*component, context.position))
				context.component = component;
		}
	}
	m_showContextMenu = true;
	m_needsRedraw = true;
}

void BoardView::OpenComponentContextMenu(const std::shared_ptr<Component> &component, ComponentEditorFocus focus) {
	m_contextMenu = {};
	m_contextMenu.component = component;
	m_contextMenu.position = component->centerpoint;
	m_componentEditorFocus = focus;
	m_annotation_clicked_id = -1;
	m_showContextMenu = true;
}

void BoardView::ContextMenu() {
	auto &context = m_contextMenu;
	const auto &component = context.component;
	const bool hasComponent = component && !component->name.empty();
	const bool hasPin = context.pinEntity && !context.pinOriginalNumber.empty();
	const bool hasNet = context.net && !context.netName.empty();
	const bool hasTarget = hasComponent || hasPin || hasNet;
	const char *title = hasTarget ? "Quick Edit###board_context" : "Annotations###board_context";
	const ImGuiID popupId = ImGui::GetID(title);
	const bool opening = m_showContextMenu;
	if (opening) {
		m_showContextMenu = false;
		m_annotationnew_retain = false;
		m_annotationedit_retain = false;
		for (auto &annotation : m_annotations.annotations) annotation.hovered = false;
		if (hasComponent) ResetComponentEditor(*component);
		ImGui::OpenPopup(popupId);
	}
	if (!ImGui::IsPopupOpen(popupId, ImGuiPopupFlags_None)) return;

	const ImVec2 display = ImGui::GetIO().DisplaySize;
	const float margin = DPIF(8);
	const bool useTwoColumn = hasComponent && display.x >= DPIF(760);
	const float targetWidth = useTwoColumn ? DPIF(940) : (hasComponent ? DPIF(580) : DPIF(520));
	const float width = std::max(1.f, std::min(targetWidth, display.x - 2.f * margin));
	const float maxHeight = std::max(1.f, display.y - 2.f * margin);
	if (opening) {
		const float startX = std::max(margin, std::min(DPIF(48), display.x - width - margin));
		const float startY = std::max(margin, std::min(DPIF(32), display.y - DPIF(200)));
		ImGui::SetNextWindowPos(ImVec2(startX, startY), ImGuiCond_Always);
		ImGui::SetNextWindowScroll(ImVec2(0.f, 0.f));
	}
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.f), ImVec2(width, maxHeight));

	bool open = true;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	if (ImGui::BeginPopupModal(title, &open,
	    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
		const auto stillOpen = [popupId]() { return ImGui::IsPopupOpen(popupId, ImGuiPopupFlags_AnyPopupLevel); };
		const auto renderAnnotations = [&]() {
			if (hasTarget && m_annotation_clicked_id >= 0) ImGui::SeparatorText("Annotations");
			RenderAnnotationContextMenu(context, std::trunc(context.position.x), std::trunc(context.position.y));
		};
		const bool editAnnotation = m_annotation_clicked_id >= 0;
		if (editAnnotation) renderAnnotations();

		if (hasComponent && stillOpen()) {
			const auto &style = ImGui::GetStyle();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%s · %s", component->name.c_str(), GetTypeEntry(component->component_type).displayName);
			ImGui::SameLine();
			ImGui::TextDisabled("%c(%.2f, %.2f mm)",
			    m_current_side ? 'B' : 'T',
			    std::trunc(context.position.x) * LengthInputs::MmPerMil,
			    std::trunc(context.position.y) * LengthInputs::MmPerMil);

			const bool canDelete = !component->is_dummy();
			float rightWidth = QuickEditLayout::ButtonWidth("Duplicate") + style.ItemSpacing.x +
			                   QuickEditLayout::ButtonWidth("Duplicate with pins");
			if (canDelete) rightWidth += style.ItemSpacing.x * 2.f + QuickEditLayout::ButtonWidth("Delete");
			const float targetX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - rightWidth;
			if (targetX > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + style.ItemSpacing.x) {
				ImGui::SameLine(targetX);
			} else {
				ImGui::SameLine();
			}

			if (ImGui::SmallButton("Duplicate")) {
				std::shared_ptr<Component> newComp;
				for (auto &c : m_board->Components()) {
					if (c.get() == component.get()) { newComp = DuplicateComponent(c.get()); break; }
				}
				if (newComp) SelectDuplicatedComponent(newComp);
				m_needsRedraw = true;
				context.newAnnotationBuffer[0] = 0;
				m_annotationnew_retain = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SetItemTooltip("Duplicate footprint with unconnected pads");
			ImGui::SameLine();
			if (ImGui::SmallButton("Duplicate with pins")) {
				std::shared_ptr<Component> srcComp;
				for (auto &c : m_board->Components()) {
					if (c.get() == component.get()) { srcComp = c; break; }
				}
				if (srcComp) StartDuplicateComponentWithPins(srcComp);
				m_needsRedraw = true;
				context.newAnnotationBuffer[0] = 0;
				m_annotationnew_retain = false;
				m_annotationedit_retain = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SetItemTooltip("Duplicate preserving pin names/functions and smartly preserving or renaming nets");
			if (canDelete) {
				ImGui::SameLine(0.f, style.ItemSpacing.x * 2.f);
				QuickEditLayout::PushDestructiveButtonColors();
				if (ImGui::SmallButton("Delete")) {
					if (DeleteComponent(component)) ImGui::CloseCurrentPopup();
				}
				QuickEditLayout::PopDestructiveButtonColors();
				ImGui::SetItemTooltip("Delete component");
			}
		}

		if (hasComponent && stillOpen()) {
			const auto renderLeftColumn = [&]() {
				ImGui::SeparatorText("Identity & Value");
				if (stillOpen()) RenderQuickEditDetails(*component, m_componentEditorFocus);
				m_componentEditorFocus = ComponentEditorFocus::Default;

				if (stillOpen()) {
					ImGui::SeparatorText("State & Revisions");
					if (QuickEditLayout::BeginFieldTable("##qe_state_tbl", 64.f)) {
						RenderComponentStateControls(*component);
						if (!component->is_dummy()) {
							const bool hasRevision = !m_boardState.activeRevision.empty();
							const bool hidden = m_boardState.IsComponentHidden(component->original_name);
							QuickEditLayout::FieldRow("Visibility");
							ImGui::BeginDisabled(!hasRevision);
							if (ImGui::SmallButton(hidden ? "Show on rev" : "Hide on rev") &&
							    ChangeComponentVisibility(*component, ComponentVisibilityAction::ToggleCurrent))
								ImGui::CloseCurrentPopup();
							ImGui::EndDisabled();
							if (!hasRevision && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
								ImGui::SetTooltip("Choose a revision in the Revision menu.");

							QuickEditLayout::SameLineIfFits("Hide on others");
							ImGui::BeginDisabled(!hasRevision || !ComponentIsPresentInActiveRevision(component.get()));
							if (ImGui::SmallButton("Hide on others") &&
							    ChangeComponentVisibility(*component, ComponentVisibilityAction::HideOnAllExceptCurrent))
								ImGui::CloseCurrentPopup();
							ImGui::EndDisabled();
							ImGui::SetItemTooltip("Hide on all revisions except current");
						}
						ImGui::EndTable();
					}
				}
			};

			const auto renderRightColumn = [&]() {
				ImGui::SeparatorText("Footprint");
				RenderQuickEditFootprint(component);
				if (stillOpen()) RenderComponentContextMenu(context, context.position);
				if (stillOpen() && (hasPin || hasNet || m_selectedNets.size() > 1 || component->pins.size() >= 2)) {
					RenderNetContextMenu(context);
				}
				if (stillOpen() && (hasPin || hasNet)) {
					RenderPinContextMenu(context);
				}
			};

			if (useTwoColumn) {
				ImGui::Separator();
				ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(DPIF(10), DPIF(2)));
				if (ImGui::BeginTable("##quick_edit_columns", 2,
				    ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings)) {
					ImGui::TableSetupColumn("##qe_left", ImGuiTableColumnFlags_WidthStretch, 0.51f);
					ImGui::TableSetupColumn("##qe_right", ImGuiTableColumnFlags_WidthStretch, 0.49f);
					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0);
					renderLeftColumn();
					ImGui::TableSetColumnIndex(1);
					if (stillOpen()) renderRightColumn();
					ImGui::EndTable();
				}
				ImGui::PopStyleVar();
			} else {
				renderLeftColumn();
				if (stillOpen()) renderRightColumn();
			}
		} else if ((hasPin || hasNet || m_selectedNets.size() > 1) && stillOpen()) {
			RenderNetContextMenu(context);
			if ((hasPin || hasNet) && stillOpen()) RenderPinContextMenu(context);
		}

		if (stillOpen()) {
			if (!m_undoRedoError.empty()) {
				ImGui::Spacing();
				ImGui::TextWrapped("%s", m_undoRedoError.c_str());
			}
			ImGui::Separator();
			const bool showFooterAnnotations = !editAnnotation && !m_annotationnew_retain && m_annotation_clicked_id < 0;
			if (!editAnnotation) renderAnnotations();
			if (showFooterAnnotations) {
				const float doneW = QuickEditLayout::ButtonWidth("Done", false);
				const float targetX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - doneW;
				if (targetX > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetStyle().ItemSpacing.x)
					ImGui::SameLine(targetX);
				else
					ImGui::SameLine();
			}
			if (ImGui::Button("Done") || keybindings.isPressed("CloseDialog")) ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	ImGui::PopStyleVar();
}
