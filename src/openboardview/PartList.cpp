#include "PartList.h"
#include "BoardState.h"

#include "imgui/imgui.h"
#include "utils.h"
#include <algorithm>

namespace {
bool IsRefdesDigit(char ch) {
	return ch >= '0' && ch <= '9';
}

bool RefdesLess(const std::string &a, const std::string &b) {
	size_t i = 0;
	size_t j = 0;
	while (i < a.size() && j < b.size()) {
		if (!IsRefdesDigit(a[i]) || !IsRefdesDigit(b[j])) {
			if (a[i] != b[j]) return std::char_traits<char>::lt(a[i], b[j]);
			++i;
			++j;
			continue;
		}

		// Compare significant digits by length first, without converting to an integer.
		while (i < a.size() && a[i] == '0') ++i;
		while (j < b.size() && b[j] == '0') ++j;
		size_t aEnd = i;
		size_t bEnd = j;
		while (aEnd < a.size() && IsRefdesDigit(a[aEnd])) ++aEnd;
		while (bEnd < b.size() && IsRefdesDigit(b[bEnd])) ++bEnd;
		const size_t aDigits = aEnd - i;
		const size_t bDigits = bEnd - j;
		if (aDigits != bDigits) return aDigits < bDigits;
		const int order = a.compare(i, aDigits, b, j, bDigits);
		if (order != 0) return order < 0;
		i = aEnd;
		j = bEnd;
	}
	if (i != a.size() || j != b.size()) return i == a.size();
	return a < b;
}
}

PartList::PartList(std::function<void(std::shared_ptr<Component>)> cbPartFocused,
                   std::function<void(const std::shared_ptr<Component> &)> cbRename,
                   std::function<void(const std::shared_ptr<Component> &)> cbEditMeasurement,
                   std::function<void(const Component &)> cbClearMeasurement,
                   std::function<void(const std::shared_ptr<Component> &)> cbDelete,
                   std::function<void(const Component &, ComponentVisibilityAction)> cbVisibility) {
	cbVisibility_ = cbVisibility;
	cbDelete_ = cbDelete;
	cbPartFocused_     = cbPartFocused;
	cbRename_          = cbRename;
	cbEditMeasurement_ = cbEditMeasurement;
	cbClearMeasurement_ = cbClearMeasurement;
}

PartList::~PartList() {}

void PartList::Draw(Board *board, const BoardState &state, size_t boardVersion) {
	if (board) {
		auto &parts = board->Components();
		auto valueFor = [&](const Component &part) -> const std::string & {
			static const std::string empty;
			return SupportsComponentValue(part.component_type) ? state.GetComponentMeasurement(part.original_name) : empty;
		};
		const char *sortOptions[] = {"REFDES", "Value"};
		ImGui::SetNextItemWidth(-1);
		if (ImGui::BeginCombo("##component_type", typeFilter_ < 0 ? "All types" : GetTypeEntry((EComponentType)typeFilter_).displayName)) {
			if (ImGui::Selectable("All types", typeFilter_ < 0)) { typeFilter_ = -1; rowsDirty_ = true; }
			for (int t = 0; t < kComponentTypeCount; ++t) {
				if (t == kComponentTypeDummy) continue;
				const char *name = GetTypeEntry((EComponentType)t).displayName;
				if (ImGui::Selectable(name, typeFilter_ == t)) { typeFilter_ = t; rowsDirty_ = true; }
			}
			ImGui::EndCombo();
		}
		if (ImGui::Checkbox("Missing values only", &missingValuesOnly_)) rowsDirty_ = true;
		ImGui::SetNextItemWidth(-1);
		if (ImGui::Combo("##component_sort", &sortMode_, sortOptions, 2)) rowsDirty_ = true;

		const bool valuesChanged = measurementVersion_ != state.measurementVersion || revision_ != state.activeRevision;
		if (rowsDirty_ || boardVersion_ != boardVersion || ((missingValuesOnly_ || sortMode_ == 1) && valuesChanged)) {
			visible_.clear();
			for (auto &comp : parts) {
				if (!comp || comp->is_dummy()) continue;
				if (typeFilter_ >= 0 && comp->component_type != (EComponentType)typeFilter_) continue;
				if (missingValuesOnly_) {
					if (!SupportsComponentValue(comp->component_type)) continue;
					const auto &value = state.GetComponentMeasurement(comp->original_name);
					if (value.find_first_not_of(" \t\n\r\f\v") != std::string::npos) continue;
				}
				visible_.push_back(comp);
			}
			std::sort(visible_.begin(), visible_.end(), [&](const std::shared_ptr<Component> &a, const std::shared_ptr<Component> &b) {
				if (sortMode_ == 1) {
					const auto &av = valueFor(*a);
					const auto &bv = valueFor(*b);
					if (av != bv) return av < bv;
				}
			return RefdesLess(a->name, b->name);
			});
			boardVersion_ = boardVersion;
			measurementVersion_ = state.measurementVersion;
			revision_ = state.activeRevision;
			rowsDirty_ = false;
		}
		ImGui::Separator();

		ImGuiListClipper clipper;
		clipper.Begin((int)visible_.size());
		while (clipper.Step()) {
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
				auto &comp            = visible_.at(i);
				std::string part_name = comp->name;

				ImGui::PushID(comp->original_name.c_str());
				bool sel = ImGui::Selectable(part_name.c_str(), comp->visualmode == Component::CVMSelected, ImGuiSelectableFlags_SpanAllColumns);

				if (ImGui::BeginPopupContextItem("part_ctx")) {
					ImGui::TextUnformatted(part_name.c_str());
					if (!comp->original_name.empty() && comp->original_name != comp->name) {
						ImGui::TextDisabled("(original: %s)", comp->original_name.c_str());
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Rename...") && cbRename_) cbRename_(comp);
					if (SupportsComponentValue(comp->component_type)) {
						if (ImGui::MenuItem("Set value...") && cbEditMeasurement_) cbEditMeasurement_(comp);
						const auto &assigned = state.GetAssignedComponentMeasurement(comp->original_name, state.activeRevision);
						const char *clearLabel = state.activeRevision.empty() ? "Clear measurement" : "Use board default";
						if (!assigned.empty() && ImGui::MenuItem(clearLabel) && cbClearMeasurement_) cbClearMeasurement_(*comp);
					}
					if (cbVisibility_ && !state.activeRevision.empty() && !comp->is_dummy()) {
						const bool hidden = state.IsComponentHidden(comp->original_name);
						if (ImGui::MenuItem(hidden ? "Show on this revision" : "Hide on this revision"))
							cbVisibility_(*comp, ComponentVisibilityAction::ToggleCurrent);
						const bool present = state.IsComponentPresentInActiveRevision(comp->original_name, comp->revision);
						if (ImGui::MenuItem("Hide on all except current", nullptr, false, present))
							cbVisibility_(*comp, ComponentVisibilityAction::HideOnAllExceptCurrent);
					}
					if (cbDelete_ && ImGui::MenuItem("Delete component")) cbDelete_(comp);
					ImGui::EndPopup();
				}

				if (sel) {
					if (cbPartFocused_) cbPartFocused_(comp);
				}
				const auto &meas = valueFor(*comp);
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
