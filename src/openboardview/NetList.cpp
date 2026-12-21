#include "platform.h" // Should be kept first
#include "NetList.h"
#include "BoardState.h"
#include "NetColor.h"
#include "GUI/DPI.h"

#include "imgui/imgui.h"
#include <SDL.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <unordered_set>

namespace {
bool IsDigit(char ch) {
	return ch >= '0' && ch <= '9';
}

bool ContainsCaseInsensitive(const std::string &haystack, const std::string &needle) {
	if (needle.empty()) return true;
	if (needle.size() > haystack.size()) return false;
	for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
		bool match = true;
		for (size_t j = 0; j < needle.size(); ++j) {
			if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
			    std::tolower(static_cast<unsigned char>(needle[j]))) {
				match = false;
				break;
			}
		}
		if (match) return true;
	}
	return false;
}

bool ParseRailVoltage(const std::string &name, double &voltage) {
	size_t pos = 0;
	double value = 0;
	while (pos < name.size() && IsDigit(name[pos])) {
		value = value * 10 + (name[pos] - '0');
		++pos;
	}
	if (pos == 0 || pos + 1 >= name.size() || (name[pos] != 'V' && name[pos] != 'v') ||
	    !IsDigit(name[pos + 1])) return false;

	double place = 0.1;
	for (++pos; pos < name.size() && IsDigit(name[pos]); ++pos) {
		value += (name[pos] - '0') * place;
		place *= 0.1;
	}
	if (pos != name.size() &&
	    (name.size() - pos != 2 || name[pos] != '_' || (name[pos + 1] != 'R' && name[pos + 1] != 'r')))
		return false;
	if (!std::isfinite(value)) return false;
	voltage = value;
	return true;
}

struct InferredVoltage {
	double value;
	const Net *rail;
	const Component *pullup;
};

InferredVoltage InferVoltage(const Net &net, const BoardState &state) {
	double voltage;
	if (ParseRailVoltage(net.name, voltage)) return {voltage, &net, nullptr};
	if (net.is_ground || net.original_name == "UNCONNECTED" || SDL_strcasecmp(net.name.c_str(), "NC") == 0)
		return {};

	InferredVoltage result{};
	for (const auto &pin : net.pins) {
		if (!pin || pin->net != &net) continue;
		const auto part = pin->GetComponent();
		if (!part || part->component_type != kComponentTypeResistor || part->pins.size() != 2) continue;
		const auto &first = part->pins[0];
		const auto &second = part->pins[1];
		const auto &other = pin == first ? second : first;
		if ((pin != first && pin != second) || !other || !other->net || other->net == &net) continue;
		if (!ParseRailVoltage(other->net->name, voltage) || voltage <= 0) continue;
		if (!state.IsComponentPresentInActiveRevision(part->original_name, part->revision) ||
		    state.GetComponentState(part->original_name, state.activeRevision) != BoardState::kRevisionPopulated)
			continue;
		if (result.rail && result.value != voltage) return {};
		if (!result.rail) result = {voltage, other->net, part.get()};
	}
	return result;
}

std::string FormatVoltage(double value, bool inferred = false) {
	char text[64];
	std::snprintf(text, sizeof(text), "%s%gV", inferred ? "~" : "", value);
	return text;
}
} // namespace

NetList::NetList(TNetsSelected cbNetsSelected,
                 TNetToggle cbToggleNet,
                 TNetRename cbRename,
                 TNetVoltageEdit cbEditVoltage,
                 TNetColorEdit cbEditColor,
                 TNetAutoColor cbAutoColor,
                 TNetColorClear cbClearColors) {
	cbNetsSelected_ = cbNetsSelected;
	cbToggleNet_    = cbToggleNet;
	cbRename_       = cbRename;
	cbEditVoltage_  = cbEditVoltage;
	cbEditColor_    = cbEditColor;
	cbAutoColor_    = cbAutoColor;
	cbClearColors_  = cbClearColors;
}

NetList::~NetList() {}

void NetList::Draw(Board *board, const BoardState &state, const std::vector<std::string> &selectedNets, size_t boardVersion) {
	std::unordered_set<std::string> selectedSet(selectedNets.begin(), selectedNets.end());

	// Filter input
	const bool hasFilter = filterBuf_[0] != '\0';
	ImGui::SetNextItemWidth(hasFilter ? -DPIF(26.f) : -1.f);
	ImGui::InputTextWithHint("##net_filter", "Filter nets...", filterBuf_, sizeof(filterBuf_));
	if (hasFilter) {
		ImGui::SameLine();
		if (ImGui::SmallButton("X##clr_net_filter")) filterBuf_[0] = '\0';
		ImGui::SetItemTooltip("Clear filter");
	}

	// Rebuild sorted / filtered rows when board or filter changes
	bool filterDirty = false;
	if (board) {
		if (rowsDirty_ || boardVersion_ != boardVersion) {
			order_ = board->Nets();
			std::sort(order_.begin(), order_.end(), [this](const std::shared_ptr<Net> &lhs, const std::shared_ptr<Net> &rhs) {
				return ascending_ ? lhs->name < rhs->name : rhs->name < lhs->name;
			});
			boardVersion_ = boardVersion;
			rowsDirty_ = false;
			filterDirty = true;
			anchorIndex_ = -1;
		}
		if (filterDirty || lastFilter_ != filterBuf_) {
			lastFilter_ = filterBuf_;
			filtered_.clear();
			filtered_.reserve(order_.size());
			for (const auto &net : order_) {
				if (!net) continue;
				if (lastFilter_.empty() ||
				    ContainsCaseInsensitive(net->name, lastFilter_) ||
				    ContainsCaseInsensitive(net->original_name, lastFilter_)) {
					filtered_.push_back(net);
				}
			}
			anchorIndex_ = -1;
		}
	} else {
		order_.clear();
		filtered_.clear();
	}

	// Compact multiselect & color action bar
	{
		bool anySelectedColored = false;
		for (const auto &orig : selectedNets) {
			if (state.netColors.count(orig)) { anySelectedColored = true; break; }
		}

		ImGui::BeginDisabled(filtered_.empty());
		if (ImGui::SmallButton("All##net_sel_all")) {
			std::vector<std::string> all;
			all.reserve(filtered_.size());
			for (const auto &net : filtered_) all.push_back(net->original_name);
			if (cbNetsSelected_) cbNetsSelected_(all, false);
		}
		ImGui::SetItemTooltip("Select all %zu listed nets (Ctrl+click / Shift+click for multiselect)", filtered_.size());
		ImGui::EndDisabled();

		ImGui::SameLine();
		ImGui::BeginDisabled(selectedNets.empty());
		if (ImGui::SmallButton("None##net_sel_none")) {
			if (cbNetsSelected_) cbNetsSelected_({}, false);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Color...##net_col_btn")) {
			if (cbEditColor_) cbEditColor_(selectedNets);
		}
		ImGui::SetItemTooltip("Assign a custom color to the selected net(s)");
		ImGui::EndDisabled();

		ImGui::SameLine();
		const bool useSelectedForGradient = selectedNets.size() >= 2;
		const bool canGradient = useSelectedForGradient || filtered_.size() >= 2;
		ImGui::BeginDisabled(!canGradient);
		if (ImGui::SmallButton("Gradient...##net_grad_btn")) {
			if (cbAutoColor_) {
				if (useSelectedForGradient) {
					cbAutoColor_(selectedNets);
				} else {
					std::vector<std::string> all;
					all.reserve(filtered_.size());
					for (const auto &net : filtered_) all.push_back(net->original_name);
					cbAutoColor_(all);
				}
			}
		}
		if (useSelectedForGradient)
			ImGui::SetItemTooltip("Auto-color the %zu selected nets with a gradient", selectedNets.size());
		else
			ImGui::SetItemTooltip("Auto-color all %zu listed nets with a gradient", filtered_.size());
		ImGui::EndDisabled();

		if (anySelectedColored) {
			ImGui::SameLine();
			if (ImGui::SmallButton("Clear##net_col_clr")) {
				if (cbClearColors_) cbClearColors_(selectedNets);
			}
			ImGui::SetItemTooltip("Clear custom colors from selected net(s)");
		}

		if (!selectedNets.empty()) {
			ImGui::TextDisabled("%zu selected  (Ctrl/Shift+click to multiselect)", selectedNets.size());
		}
	}

	ImGui::Columns(2, "net_infos");
	if (ImGui::SmallButton(ascending_ ? "Name ^" : "Name v")) {
		ascending_ = !ascending_;
		std::reverse(order_.begin(), order_.end());
		std::reverse(filtered_.begin(), filtered_.end());
		anchorIndex_ = -1;
	}
	ImGui::NextColumn();
	ImGui::TextUnformatted("Voltage");
	ImGui::SetItemTooltip("Expected / actual. ~ indicates an inferred voltage.");
	ImGui::NextColumn();
	ImGui::Separator();

	if (board) {
		const ImGuiIO &io = ImGui::GetIO();
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(filtered_.size()));
		while (clipper.Step()) {
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
				const auto &net = filtered_.at(i);
				const auto &net_name = net->name;
				const auto saved = state.netVoltages.find(net->original_name);
				const NetVoltageEntry values = saved != state.netVoltages.end() ? saved->second : NetVoltageEntry{};
				const std::string actual = values.has_actual ? FormatVoltage(values.actual) : "?";
				const auto colorIt = state.netColors.find(net->original_name);
				const bool hasColor = colorIt != state.netColors.end() && colorIt->second != 0u;
				const bool isSelected = selectedSet.count(net->original_name) > 0;

				ImGui::PushID(net->original_name.c_str());

				// Optional color swatch prefix drawn right inside the row
				const float swatchSize = ImGui::GetTextLineHeight() * 0.78f;
				const float rowStartX = ImGui::GetCursorScreenPos().x;
				const float rowStartY = ImGui::GetCursorScreenPos().y;
				const std::string rowLabel = hasColor ? ("    " + net_name) : net_name;

				bool sel = ImGui::Selectable(rowLabel.c_str(), isSelected, ImGuiSelectableFlags_SpanAllColumns);
				if (hasColor) {
					ImDrawList *dl = ImGui::GetWindowDrawList();
					const float padY = (ImGui::GetTextLineHeight() - swatchSize) * 0.5f;
					const ImVec2 p0(rowStartX + 1.f, rowStartY + padY);
					const ImVec2 p1(p0.x + swatchSize, p0.y + swatchSize);
					dl->AddRectFilled(p0, p1, RingColorForNetColor(colorIt->second), 2.f);
					dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 160), 2.f);
				}

				if (ImGui::CalcTextSize(rowLabel.c_str()).x > ImGui::GetColumnWidth() - ImGui::GetStyle().ItemSpacing.x)
					ImGui::SetItemTooltip("%s", net_name.c_str());

				if (ImGui::BeginPopupContextItem("net_ctx")) {
					const bool multiContext = isSelected && selectedNets.size() > 1;
					if (multiContext) {
						ImGui::Text("%zu nets selected", selectedNets.size());
						ImGui::Separator();
						if (ImGui::MenuItem("Set color for selected...") && cbEditColor_) cbEditColor_(selectedNets);
						if (ImGui::MenuItem("Auto-color gradient...") && cbAutoColor_) cbAutoColor_(selectedNets);
						bool anyCol = false;
						for (const auto &orig : selectedNets) {
							if (state.netColors.count(orig)) { anyCol = true; break; }
						}
						if (anyCol && ImGui::MenuItem("Clear colors on selected") && cbClearColors_)
							cbClearColors_(selectedNets);
						ImGui::Separator();
					}

					ImGui::TextUnformatted(net_name.c_str());
					if (!net->original_name.empty() && net->original_name != net->name) {
						ImGui::TextDisabled("(original: %s)", net->original_name.c_str());
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Rename...") && cbRename_) cbRename_(*net);
					{
						std::string label = "Set voltage...";
						if (values.has_expected || values.has_actual)
							label = "Edit voltage [" + (values.has_expected ? FormatVoltage(values.expected) : "?") +
							        " / " + actual + "]...";
						if (ImGui::MenuItem(label.c_str())) {
							if (cbEditVoltage_) cbEditVoltage_(net->original_name, net->name);
						}
					}
					if (ImGui::MenuItem(hasColor ? "Edit color..." : "Set color...") && cbEditColor_) {
						cbEditColor_({net->original_name});
					}
					if (hasColor && ImGui::MenuItem("Clear color") && cbClearColors_) {
						cbClearColors_({net->original_name});
					}
					ImGui::EndPopup();
				}

				if (sel) {
					if (io.KeyShift && anchorIndex_ >= 0 && anchorIndex_ < static_cast<int>(filtered_.size())) {
						std::vector<std::string> next;
						if (io.KeyCtrl) next = selectedNets;
						const int step = anchorIndex_ <= i ? 1 : -1;
						for (int idx = anchorIndex_; ; idx += step) {
							next.push_back(filtered_[idx]->original_name);
							if (idx == i) break;
						}
						if (cbNetsSelected_) cbNetsSelected_(next, false);
					} else if (io.KeyCtrl) {
						anchorIndex_ = i;
						if (cbToggleNet_) cbToggleNet_(net->original_name);
					} else {
						anchorIndex_ = i;
						if (cbNetsSelected_) cbNetsSelected_({net->original_name}, true);
					}
				}
				ImGui::NextColumn();

				const auto inferred = values.has_expected ? InferredVoltage{} : InferVoltage(*net, state);
				std::string voltage;
				if (values.has_expected || values.has_actual || inferred.rail) {
					voltage = values.has_expected ? FormatVoltage(values.expected) :
					          inferred.rail ? FormatVoltage(inferred.value, true) : "?";
					voltage += " / ";
					voltage += actual;
				}
				ImGui::TextUnformatted(voltage.c_str());
				if (inferred.pullup)
					ImGui::SetItemTooltip("Possible pull-up through %s to %s", inferred.pullup->name.c_str(),
					                      inferred.rail->name.c_str());
				else if (inferred.rail)
					ImGui::SetItemTooltip("Inferred from rail name %s", inferred.rail->name.c_str());
				ImGui::NextColumn();

				ImGui::PopID();
			}
		}
		clipper.End();
	}

	ImGui::Columns(1);
}
