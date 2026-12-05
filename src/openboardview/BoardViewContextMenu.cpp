#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

void BoardView::OpenBoardContextMenu(const ImVec2 &screenPosition) {
	auto &context = m_contextMenu;
	context = {};
	context.position = ScreenToCoord(screenPosition.x, screenPosition.y);
	m_componentEditorFocus = ComponentEditorFocus::Default;
	m_annotation_clicked_id = config.showAnnotations && AnnotationIsHovered() ? m_annotation_last_hovered : -1;

	float nearest = static_cast<float>(m_pinDiameter) * m_pinDiameter;
	for (const auto &pin : m_board->Pins()) {
		const auto component = pin->GetComponent();
		if (!component || !BoardElementIsVisible(component)) continue;
		const float dx = pin->position.x - context.position.x;
		const float dy = pin->position.y - context.position.y;
		const float distance = dx * dx + dy * dy;
		if (distance >= nearest) continue;
		context.pinEntity = pin.get();
		context.component = component;
		nearest = distance;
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
	if (m_showContextMenu) {
		m_showContextMenu = false;
		m_annotationnew_retain = false;
		m_annotationedit_retain = false;
		for (auto &annotation : m_annotations.annotations) annotation.hovered = false;
		if (hasComponent) ResetComponentEditor(*component);
		ImGui::OpenPopup("Annotations");
	}
	if (!ImGui::IsPopupOpen("Annotations")) return;

	const ImVec2 display = ImGui::GetIO().DisplaySize;
	const float margin = DPIF(8);
	const float width = std::max(1.f, std::min(DPIF(600), display.x - 2.f * margin));
	const float maxHeight = std::max(1.f, display.y - 2.f * margin);
	ImGui::SetNextWindowPos(ImVec2(std::min(DPIF(50), display.x - width - margin), margin));
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.f), ImVec2(width, maxHeight));

	bool open = true;
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	if (ImGui::BeginPopupModal("Annotations", &open,
	    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
		const bool hasPin = context.pinEntity && !context.pinOriginalNumber.empty();
		const bool hasNet = context.net && !context.netName.empty();
		const double x = std::trunc(context.position.x);
		const double y = std::trunc(context.position.y);
		if (hasComponent)
			ImGui::TextWrapped("%s · %s", component->name.c_str(), GetTypeEntry(component->component_type).displayName);
		if (hasComponent || hasPin || hasNet) {
			const auto initialTab = ImGui::IsWindowAppearing() ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
			const bool editAnnotation = m_annotation_clicked_id >= 0;
			if (ImGui::BeginTabBar("##context_tabs")) {
				if (hasComponent && ImGui::BeginTabItem("Details", nullptr, editAnnotation ? 0 : initialTab)) {
					RenderQuickEditDetails(*component, m_componentEditorFocus);
					m_componentEditorFocus = ComponentEditorFocus::Default;
					ImGui::EndTabItem();
				}
				if (hasComponent && ImGui::BeginTabItem("Footprint")) {
					RenderQuickEditFootprint(component);
					RenderComponentContextMenu(context, context.position);
					ImGui::EndTabItem();
				}
				if ((hasPin || hasNet) && ImGui::BeginTabItem("Pin / Net", nullptr,
				    !hasComponent && !editAnnotation ? initialTab : 0)) {
					RenderNetContextMenu(context);
					RenderPinContextMenu(context);
					ImGui::EndTabItem();
				}
				if (ImGui::BeginTabItem("Annotations", nullptr, editAnnotation ? initialTab : 0)) {
					RenderAnnotationContextMenu(context, x, y);
					ImGui::EndTabItem();
				}
				ImGui::EndTabBar();
			}
		} else {
			RenderAnnotationContextMenu(context, x, y);
		}

		if (!m_undoRedoError.empty()) ImGui::TextWrapped("%s", m_undoRedoError.c_str());
		ImGui::Separator();
		if (ImGui::Button("Done") || keybindings.isPressed("CloseDialog")) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
	ImGui::PopStyleVar();
}
