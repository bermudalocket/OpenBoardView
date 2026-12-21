#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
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
	const float width = std::max(1.f, std::min(DPIF(600), display.x - 2.f * margin));
	const float maxHeight = std::max(1.f, display.y - 2.f * margin);
	ImGui::SetNextWindowPos(ImVec2(std::min(DPIF(50), display.x - width - margin), margin));
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.f), ImVec2(width, maxHeight));
	if (opening) ImGui::SetNextWindowScroll(ImVec2(0.f, 0.f));

	bool open = true;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	if (ImGui::BeginPopupModal(title, &open,
	    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
		const auto stillOpen = [popupId]() { return ImGui::IsPopupOpen(popupId, ImGuiPopupFlags_AnyPopupLevel); };
		const auto renderAnnotations = [&]() {
			if (hasTarget) ImGui::SeparatorText("Annotations");
			RenderAnnotationContextMenu(context, std::trunc(context.position.x), std::trunc(context.position.y));
		};
		const bool editAnnotation = m_annotation_clicked_id >= 0;
		if (editAnnotation) renderAnnotations();
		if (hasComponent && stillOpen()) {
			ImGui::TextWrapped("%s · %s", component->name.c_str(), GetTypeEntry(component->component_type).displayName);
			if (hasPin) RenderPadConnectionControls(context);
		}
		if (hasComponent && stillOpen()) {
			if (!component->is_dummy()) {
				const bool hasRevision = !m_boardState.activeRevision.empty();
				const bool hidden = m_boardState.IsComponentHidden(component->original_name);
				ImGui::BeginDisabled(!hasRevision);
				if (ImGui::Button(hidden ? "Show on this revision" : "Hide on this revision") &&
				    ChangeComponentVisibility(*component, ComponentVisibilityAction::ToggleCurrent))
					ImGui::CloseCurrentPopup();
				ImGui::EndDisabled();
				if (!hasRevision && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					ImGui::SetTooltip("Choose a revision in the Revision menu.");
				ImGui::SameLine();
				if (ImGui::Button("Delete component") && DeleteComponent(component)) ImGui::CloseCurrentPopup();
				ImGui::BeginDisabled(!hasRevision || !ComponentIsPresentInActiveRevision(component.get()));
				if (ImGui::Button("Hide on all except current") &&
				    ChangeComponentVisibility(*component, ComponentVisibilityAction::HideOnAllExceptCurrent))
					ImGui::CloseCurrentPopup();
				ImGui::EndDisabled();
			}
			if (stillOpen()) RenderQuickEditDetails(*component, m_componentEditorFocus);
			m_componentEditorFocus = ComponentEditorFocus::Default;
		}
		if (hasComponent && stillOpen()) {
			ImGui::SeparatorText("Footprint");
			RenderQuickEditFootprint(component);
			RenderComponentContextMenu(context, context.position);
		}
		if ((hasPin || hasNet || m_selectedNets.size() > 1) && stillOpen()) {
			RenderNetContextMenu(context);
			if ((hasPin || hasNet) && stillOpen()) RenderPinContextMenu(context);
		}
		if (!editAnnotation && stillOpen()) renderAnnotations();
		if (stillOpen()) {
			if (!m_undoRedoError.empty()) ImGui::TextWrapped("%s", m_undoRedoError.c_str());
			ImGui::Separator();
			if (ImGui::Button("Done") || keybindings.isPressed("CloseDialog")) ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	ImGui::PopStyleVar();
}
