#include "PartList.h"

#include "imgui/imgui.h"
#include "utils.h"
#include <algorithm>
#include <cstring>

PartList::PartList(KeyBindings &keyBindings,
                   TcharStringCallback cbPartSelected,
                   TrenameCallback cbRename,
                   TMeasurementLookup cbGetMeasurement,
                   TrenameCallback cbSetMeasurement)
    : keyBindings(keyBindings) {
	cbPartSelected_    = cbPartSelected;
	cbRename_          = cbRename;
	cbGetMeasurement_  = cbGetMeasurement;
	cbSetMeasurement_  = cbSetMeasurement;
}

PartList::~PartList() {}

void PartList::Draw(const char *title, bool *p_open, Board *board, float top) {
	ImGuiIO &io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(0, top), ImGuiCond_Always);
	ImGui::SetNextWindowSize(ImVec2(300, io.DisplaySize.y - top - 28), ImGuiCond_Always);
	ImGui::Begin(title, p_open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize);

	static int selected          = -1;
	static int renameIdx         = -1;
	static int measureIdx        = -1;
	static char renameBuf[256]   = {};
	static char measureBuf[256]  = {};
	static bool openRenameModal  = false;
	static bool openMeasureModal = false;
	static int typeFilter = -1;
	static int sortMode = 0;
	static std::shared_ptr<Component> renameComponent;
	static std::shared_ptr<Component> measureComponent;

	if (board) {
		auto &parts = board->Components();
		const char *sortOptions[] = {"REFDES", "Value"};
		ImGui::SetNextItemWidth(-1);
		if (ImGui::BeginCombo("##component_type", typeFilter < 0 ? "All types" : GetTypeEntry((EComponentType)typeFilter).displayName)) {
			if (ImGui::Selectable("All types", typeFilter < 0)) typeFilter = -1;
			for (int t = 0; t < kComponentTypeCount; ++t) {
				if (t == kComponentTypeDummy) continue;
				const char *name = GetTypeEntry((EComponentType)t).displayName;
				if (ImGui::Selectable(name, typeFilter == t)) typeFilter = t;
			}
			ImGui::EndCombo();
		}
		ImGui::SetNextItemWidth(-1);
		ImGui::Combo("##component_sort", &sortMode, sortOptions, 2);

		std::vector<std::shared_ptr<Component>> visible;
		for (auto &comp : parts) {
			if (!comp || comp->is_dummy()) continue;
			if (typeFilter >= 0 && comp->component_type != (EComponentType)typeFilter) continue;
			visible.push_back(comp);
		}
		std::sort(visible.begin(), visible.end(), [&](const std::shared_ptr<Component> &a, const std::shared_ptr<Component> &b) {
			if (sortMode == 1) {
				std::string av = cbGetMeasurement_ ? cbGetMeasurement_(a->original_name) : "";
				std::string bv = cbGetMeasurement_ ? cbGetMeasurement_(b->original_name) : "";
				if (av != bv) return av < bv;
			}
			return a->name < b->name;
		});
		ImGui::Separator();

		ImGuiListClipper clipper;
		clipper.Begin((int)visible.size());
		while (clipper.Step()) {
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
				auto &comp            = visible.at(i);
				std::string part_name = comp->name;

				ImGui::PushID(i);
				bool sel = ImGui::Selectable(part_name.c_str(), selected == i, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns);

				if (ImGui::BeginPopupContextItem("part_ctx")) {
					ImGui::TextUnformatted(part_name.c_str());
					if (!comp->original_name.empty() && comp->original_name != comp->name) {
						ImGui::TextDisabled("(original: %s)", comp->original_name.c_str());
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Rename...")) {
						renameIdx = i;
						renameComponent = comp;
						strncpy(renameBuf, part_name.c_str(), sizeof(renameBuf) - 1);
						renameBuf[sizeof(renameBuf) - 1] = '\0';
						openRenameModal                  = true;
					}
					if (!comp->original_name.empty() && comp->original_name != comp->name) {
						if (ImGui::MenuItem("Revert to original")) {
							if (cbRename_) cbRename_(comp->original_name, "");
						}
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Set measurement...")) {
						measureIdx = i;
						measureComponent = comp;
						std::string cur = cbGetMeasurement_ ? cbGetMeasurement_(comp->original_name) : "";
						strncpy(measureBuf, cur.c_str(), sizeof(measureBuf) - 1);
						measureBuf[sizeof(measureBuf) - 1] = '\0';
						openMeasureModal                   = true;
					}
					{
						std::string cur = cbGetMeasurement_ ? cbGetMeasurement_(comp->original_name) : "";
						if (!cur.empty()) {
							if (ImGui::MenuItem("Clear measurement")) {
								if (cbSetMeasurement_) cbSetMeasurement_(comp->original_name, "");
							}
						}
					}
					ImGui::EndPopup();
				}

				if (sel) {
					selected = i;
					if (ImGui::IsMouseDoubleClicked(0)) {
						cbPartSelected_(part_name.c_str());
					}
				}
				std::string meas = cbGetMeasurement_ ? cbGetMeasurement_(comp->original_name) : "";
				if (!meas.empty()) {
					ImGui::SameLine();
					ImGui::TextDisabled("%s", FormatMeasurement(meas).c_str());
				}

				ImGui::PopID();
			}
		}
		clipper.End();

		if (openRenameModal) {
			ImGui::OpenPopup("Rename Component");
			openRenameModal = false;
		}

		if (openMeasureModal) {
			ImGui::OpenPopup("Set Measurement");
			openMeasureModal = false;
		}

		if (ImGui::BeginPopupModal("Rename Component", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			if (renameComponent) {
				auto &comp = renameComponent;
				ImGui::Text("Original REFDES: %s", comp->original_name.c_str());
				ImGui::SetNextItemWidth(300);
				if (ImGui::IsWindowAppearing()) {
					const char *clip = ImGui::GetClipboardText();
					if (clip && clip[0]) {
						strncpy(renameBuf, clip, sizeof(renameBuf) - 1);
						renameBuf[sizeof(renameBuf) - 1] = '\0';
					}
					ImGui::SetKeyboardFocusHere();
				}
				bool rcommit = ImGui::InputText("New name##compinput", renameBuf, sizeof(renameBuf),
				                                ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
				ImGui::Spacing();
				if (ImGui::Button("Apply") || rcommit) {
					if (cbRename_) cbRename_(comp->original_name, renameBuf);
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Revert to Original")) {
					if (cbRename_) cbRename_(comp->original_name, "");
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Cancel")) {
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::EndPopup();
		}

		if (ImGui::BeginPopupModal("Set Measurement", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			if (measureComponent) {
				auto &comp = measureComponent;
				ImGui::Text("Component: %s", comp->name.c_str());
				ImGui::TextDisabled("e.g. 10k, 100nF, 1N4148, 3.3V");
				ImGui::SetNextItemWidth(300);
				bool commit = ImGui::InputText("Value##measinput", measureBuf, sizeof(measureBuf), ImGuiInputTextFlags_EnterReturnsTrue);
				ImGui::Spacing();
				if (ImGui::Button("Apply") || commit) {
					if (cbSetMeasurement_) cbSetMeasurement_(comp->original_name, measureBuf);
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Clear")) {
					if (cbSetMeasurement_) cbSetMeasurement_(comp->original_name, "");
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Cancel")) {
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::EndPopup();
		}
	}

	ImGui::Separator();

	if (ImGui::IsWindowHovered() && keyBindings.isPressed("CloseDialog")) {
		*p_open = false;
	}

	ImGui::End();
}
