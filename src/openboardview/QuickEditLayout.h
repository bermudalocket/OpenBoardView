#ifndef _QUICKEDITLAYOUT_H_
#define _QUICKEDITLAYOUT_H_

#include "GUI/DPI.h"
#include "imgui/imgui.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <string>

namespace QuickEditLayout {

inline bool IsLightPopupBg() {
	const ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
	return (0.299f * c.x + 0.587f * c.y + 0.114f * c.z) > 0.55f;
}

inline ImVec4 NetHeadingColor() {
	return IsLightPopupBg() ? ImVec4(0.08f, 0.50f, 0.22f, 1.0f) : ImVec4(0.48f, 0.95f, 0.64f, 1.0f);
}

inline ImVec4 PinHeadingColor() {
	return IsLightPopupBg() ? ImVec4(0.66f, 0.36f, 0.02f, 1.0f) : ImVec4(1.00f, 0.84f, 0.44f, 1.0f);
}

inline ImVec4 MultiNetHeadingColor() {
	return IsLightPopupBg() ? ImVec4(0.08f, 0.38f, 0.66f, 1.0f) : ImVec4(0.55f, 0.88f, 1.00f, 1.0f);
}

inline void PushDestructiveButtonColors() {
	ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.18f, 0.18f, 0.88f));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.76f, 0.22f, 0.22f, 0.96f));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.50f, 0.13f, 0.13f, 1.00f));
	ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.00f, 1.00f, 1.00f, 1.00f));
}

inline void PopDestructiveButtonColors() {
	ImGui::PopStyleColor(4);
}

inline float ButtonWidth(const char *label, bool smallButton = true) {
	const auto &style = ImGui::GetStyle();
	const float padX = smallButton ? style.FramePadding.x : style.FramePadding.x;
	return ImGui::CalcTextSize(label, nullptr, true).x + 2.f * padX;
}

inline void SameLineIfFits(const char *label, float extraWidth = 0.f) {
	const auto &style = ImGui::GetStyle();
	const float width = ButtonWidth(label, true) + style.ItemSpacing.x + extraWidth;
	if (ImGui::GetItemRectMax().x + width <= ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
		ImGui::SameLine();
}

inline bool BeginFieldTable(const char *id, float labelWidth = 68.f) {
	if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings))
		return false;
	ImGui::TableSetupColumn("##qe_label", ImGuiTableColumnFlags_WidthFixed, DPIF(labelWidth));
	ImGui::TableSetupColumn("##qe_value", ImGuiTableColumnFlags_WidthStretch);
	return true;
}

inline void FieldRow(const char *label) {
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::AlignTextToFramePadding();
	ImGui::TextDisabled("%s", label);
	ImGui::TableSetColumnIndex(1);
}

inline bool CompactTextWithApply(const char *id, const char *hint, float inputWidth,
    std::string &draft, const std::string &saved, const char *&error, const char *applyLabel = "Apply") {
	ImGui::PushID(id);
	ImGui::SetNextItemWidth(inputWidth);
	const bool enter = ImGui::InputTextWithHint("##field", hint, &draft, ImGuiInputTextFlags_EnterReturnsTrue);
	if (ImGui::IsItemEdited()) error = nullptr;
	ImGui::SameLine();
	ImGui::BeginDisabled(draft == saved);
	const bool clicked = ImGui::SmallButton(applyLabel);
	ImGui::EndDisabled();
	ImGui::PopID();
	return (enter || clicked) && draft != saved;
}

} // namespace QuickEditLayout

#endif // _QUICKEDITLAYOUT_H_
