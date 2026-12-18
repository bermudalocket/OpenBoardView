#include "platform.h" // Should be kept first
#include "NetList.h"
#include "BoardState.h"

#include "imgui/imgui.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
bool IsDigit(char ch) {
	return ch >= '0' && ch <= '9';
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
}

NetList::NetList(std::function<void(const Net &)> cbNetSelected,
                 TNetRename cbRename,
                 TNetVoltageEdit cbEditVoltage) {
	cbNetSelected_ = cbNetSelected;
	cbRename_      = cbRename;
	cbEditVoltage_ = cbEditVoltage;
}

NetList::~NetList() {}

void NetList::Draw(Board *board, const BoardState &state, size_t boardVersion) {
	ImGui::Columns(2, "net_infos");
	if (ImGui::SmallButton(ascending_ ? "Name ^" : "Name v")) {
		ascending_ = !ascending_;
		std::reverse(order_.begin(), order_.end());
	}
	ImGui::NextColumn();
	ImGui::TextUnformatted("Voltage");
	ImGui::SetItemTooltip("Expected / actual. ~ indicates an inferred voltage.");
	ImGui::NextColumn();
	ImGui::Separator();

	if (board) {
		if (rowsDirty_ || boardVersion_ != boardVersion) {
			order_ = board->Nets();
			std::sort(order_.begin(), order_.end(), [this](const std::shared_ptr<Net> &lhs, const std::shared_ptr<Net> &rhs) {
				return ascending_ ? lhs->name < rhs->name : rhs->name < lhs->name;
			});
			boardVersion_ = boardVersion;
			rowsDirty_ = false;
		}

		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(order_.size()));
		while (clipper.Step()) {
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
				const auto &net = order_.at(i);
				const auto &net_name = net->name;
				const auto saved = state.netVoltages.find(net->original_name);
				const NetVoltageEntry values = saved != state.netVoltages.end() ? saved->second : NetVoltageEntry{};
				const std::string actual = values.has_actual ? FormatVoltage(values.actual) : "?";
				ImGui::PushID(net->original_name.c_str());
				bool sel = ImGui::Selectable(net_name.c_str(), selected_ == net->original_name, ImGuiSelectableFlags_SpanAllColumns);
				if (ImGui::CalcTextSize(net_name.c_str()).x > ImGui::GetColumnWidth() - ImGui::GetStyle().ItemSpacing.x)
					ImGui::SetItemTooltip("%s", net_name.c_str());

				if (ImGui::BeginPopupContextItem("net_ctx")) {
					ImGui::TextUnformatted(net_name.c_str());
					if (!net->original_name.empty() && net->original_name != net->name) {
						ImGui::TextDisabled("(original: %s)", net->original_name.c_str());
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Rename...") && cbRename_) cbRename_(*net);
					ImGui::Separator();
					{
						std::string label = "Set voltage...";
						if (values.has_expected || values.has_actual)
							label = "Edit voltage [" + (values.has_expected ? FormatVoltage(values.expected) : "?") +
							        " / " + actual + "]...";
						if (ImGui::MenuItem(label.c_str())) {
							if (cbEditVoltage_) cbEditVoltage_(net->original_name, net->name);
						}
					}
					ImGui::EndPopup();
				}

				if (sel) {
					selected_ = net->original_name;
					cbNetSelected_(*net);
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
