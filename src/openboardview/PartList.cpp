#include "PartList.h"
#include "BoardState.h"

#include "imgui/imgui.h"
#include "utils.h"
#include <algorithm>

PartList::PartList(std::function<void(std::shared_ptr<Component>)> cbPartFocused,
                   std::function<void(const Component &)> cbQuickEdit,
                   std::function<void(const Component &)> cbRename,
                   std::function<void(const Component &)> cbEditMeasurement,
                   std::function<void(const Component &)> cbClearMeasurement) {
	cbPartFocused_     = cbPartFocused;
	cbQuickEdit_       = cbQuickEdit;
	cbRename_          = cbRename;
	cbEditMeasurement_ = cbEditMeasurement;
	cbClearMeasurement_ = cbClearMeasurement;
}

PartList::~PartList() {}

void PartList::Draw(Board *board, const BoardState &state) {
	static int selected          = -1;
	static int typeFilter = -1;
	static int sortMode = 0;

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
				const auto &av = state.GetComponentMeasurement(a->original_name);
				const auto &bv = state.GetComponentMeasurement(b->original_name);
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
				bool sel = ImGui::Selectable(part_name.c_str(), selected == i, ImGuiSelectableFlags_SpanAllColumns);

				if (ImGui::BeginPopupContextItem("part_ctx")) {
					ImGui::TextUnformatted(part_name.c_str());
					if (!comp->original_name.empty() && comp->original_name != comp->name) {
						ImGui::TextDisabled("(original: %s)", comp->original_name.c_str());
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Quick Edit...") && cbQuickEdit_) cbQuickEdit_(*comp);
					if (ImGui::MenuItem("Rename...") && cbRename_) cbRename_(*comp);
					if (ImGui::MenuItem("Set value...") && cbEditMeasurement_) cbEditMeasurement_(*comp);
					const auto &assigned = state.GetAssignedComponentMeasurement(comp->original_name, state.activeRevision);
					const char *clearLabel = state.activeRevision.empty() ? "Clear measurement" : "Use board default";
					if (!assigned.empty() && ImGui::MenuItem(clearLabel) && cbClearMeasurement_) cbClearMeasurement_(*comp);
					ImGui::EndPopup();
				}

				if (sel) {
					selected = i;
					if (cbPartFocused_) cbPartFocused_(comp);
				}
				const auto &meas = state.GetComponentMeasurement(comp->original_name);
				const char *subtype = DiodeTypeLabel(comp->component_type);
				if (comp->component_type == kComponentTypeTransistor) {
					auto details = state.transistorDetails.find(comp->original_name);
					if (details != state.transistorDetails.end()) subtype = details->second.SubtypeLabel();
				} else if (comp->component_type == kComponentTypeCapacitor) {
					subtype = state.GetCapacitorDielectric(comp->original_name).c_str();
				}
				std::string details = FormatMeasurement(meas);
				auto appendDetail = [&](const std::string &text) {
					if (!details.empty()) details += " · ";
					details += text;
				};
				if (subtype && *subtype) appendDetail(subtype);
				if (SupportsTolerance(comp->component_type)) {
					const auto &tolerance = state.GetComponentTolerance(comp->original_name);
					if (!tolerance.empty()) appendDetail(tolerance);
				}
				if (SupportsMaxVoltageRating(comp->component_type)) {
					const double volts = state.GetComponentMaxVoltage(comp->original_name);
					if (volts > 0.0) appendDetail(FormatVoltage(volts) + " max");
				}
				if (state.GetComponentState(comp->original_name, state.activeRevision) == BoardState::COPPER_BYPASSED)
					appendDetail("Copper bypassed");
				if (!details.empty()) {
					ImGui::SameLine();
					ImGui::TextDisabled("%s", details.c_str());
				}

				ImGui::PopID();
			}
		}
		clipper.End();

	}
}
