#include "widgets.h"

#include <algorithm>
#include <string>

#include "DPI.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

void RightAlignedText(const char *t, int w) {
	ImVec2 s = ImGui::CalcTextSize(t);
	s.x      = w - s.x;
	ImGui::Dummy(s);
	ImGui::SameLine();
	ImGui::Text("%s", t);
}

bool MenuItemWithCheckbox(const std::string &label, const std::string &shortcut, bool &selected, bool enabled) {
	ImGuiStyle &style = ImGui::GetStyle();

	// MenuItem is never "selected", value is toggled at the end and Checkbox is used instead to display a checkmark
	bool ret = ImGui::MenuItem(label.c_str(), shortcut.c_str(), false, enabled);
	bool hovered = ImGui::IsItemHovered();


	ImGui::SameLine();

	// Checkbox will be colored when MenuItem is hovered
	if (hovered) {
		ImGui::PushStyleColor(ImGuiCol_FrameBg, style.Colors[ImGuiCol_FrameBgHovered]);
	}

	// No padding for checkbox to fit in MenuItem height
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));

	std::string id = "##C" + label;
	ImGui::Checkbox(id.c_str(), &selected);

	if (hovered) {
		ImGui::PopStyleColor();
	}

	ImGui::PopStyleVar();

	if (ret) {
		selected = !selected;
	}

	return ret;
}

static bool MatchesSuggestion(const std::string &name, const std::string &query) {
	if (query.empty() || name == query) return false;
	if (ImStrnicmp(name.c_str(), query.c_str(), query.size()) == 0) return true;
	// Also accept initials, e.g. "TI" for "Texas Instruments".
	size_t initial = 0;
	for (size_t i = 0; i < name.size(); ++i) {
		if (name[i] == ' ' || (i > 0 && name[i - 1] != ' ')) continue;
		if (initial == query.size() || ImStrnicmp(&name[i], &query[initial], 1) != 0) return false;
		++initial;
	}
	return initial == query.size();
}

bool TextFieldWithApply(const char *label, const char *hint, std::string &draft,
                        const std::string &saved, bool stacked, const char *&error,
                        const std::vector<std::string> *suggestions) {
	ImGui::PushID(label);
	float width = DPIF(190);
	if (stacked) {
		ImGui::TextWrapped("%s", label);
		const ImGuiStyle &style = ImGui::GetStyle();
		const float applyWidth = ImGui::CalcTextSize("Apply").x + 2.f * style.FramePadding.x;
		width = std::max(1.f, ImGui::GetContentRegionAvail().x - applyWidth - style.ItemSpacing.x);
	}
	ImGui::SetNextItemWidth(width);
	const char *inputLabel = stacked ? "##field" : label;
	const std::string *completion = nullptr;
	if (suggestions && !draft.empty() && ImGui::GetActiveID() == ImGui::GetID(inputLabel)) {
		for (const auto &name : *suggestions) {
			if (MatchesSuggestion(name, draft)) { completion = &name; break; }
		}
	}
	auto complete = [](ImGuiInputTextCallbackData *data) -> int {
		const auto *name = *static_cast<const std::string **>(data->UserData);
		data->DeleteChars(0, data->BufTextLen);
		data->InsertChars(0, name->c_str());
		return 0;
	};
	ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue;
	if (completion) flags |= ImGuiInputTextFlags_CallbackCompletion;
	const bool enter = ImGui::InputTextWithHint(inputLabel, hint, &draft, flags, complete, &completion);
	const bool active = ImGui::IsItemActive();
	const bool editing = active || ImGui::IsItemDeactivated();
	if (ImGui::IsItemEdited()) error = nullptr;
	ImGui::SameLine();
	ImGui::BeginDisabled(draft == saved);
	const bool apply = ImGui::SmallButton("Apply");
	ImGui::EndDisabled();
	if (suggestions && editing && !enter && !apply && !draft.empty()) {
		int shown = 0;
		for (const auto &name : *suggestions) {
			if (!MatchesSuggestion(name, draft)) continue;
			// Route Tab as soon as typing produces the first match.
			if (shown == 0 && active) ImGui::SetShortcutRouting(ImGuiKey_Tab, 0, ImGui::GetID(inputLabel));
			ImGui::PushID(shown);
			const bool picked = ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_SelectOnClick);
			ImGui::SetItemTooltip("%s", name.c_str());
			ImGui::PopID();
			if (picked) {
				draft = name;
				error = nullptr;
				break;
			}
			if (++shown == 6) break;
		}
	}
	ImGui::PopID();
	return (enter || apply) && draft != saved;
}
