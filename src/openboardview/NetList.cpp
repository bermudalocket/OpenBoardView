#include "NetList.h"

#include "imgui/imgui.h"
#include <algorithm>
#include <cstring>
#include <vector>

NetList::NetList(std::function<void(const Net &)> cbNetSelected,
                 TNetRename cbRename,
                 TNetVoltageGetStr cbGetVoltage,
                 TNetVoltageEdit cbEditVoltage) {
	cbNetSelected_ = cbNetSelected;
	cbRename_      = cbRename;
	cbGetVoltage_  = cbGetVoltage;
	cbEditVoltage_ = cbEditVoltage;
}

NetList::~NetList() {}

void NetList::Draw(Board *board, size_t boardVersion) {
	ImGui::Columns(2, "net_infos");
	if (ImGui::SmallButton(ascending_ ? "Name ^" : "Name v")) {
		ascending_ = !ascending_;
		std::reverse(order_.begin(), order_.end());
	}
	ImGui::NextColumn();
	ImGui::TextUnformatted("Voltage");
	ImGui::SetItemTooltip("Expected / actual");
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
						std::string vstr = cbGetVoltage_ ? cbGetVoltage_(net->original_name) : "";
						std::string vlbl = vstr.empty() ? "Set voltage..." : ("Edit voltage [" + vstr + "]...");
						if (ImGui::MenuItem(vlbl.c_str())) {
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

				{
					std::string vstr = cbGetVoltage_ ? cbGetVoltage_(net->original_name) : "";
					ImGui::TextUnformatted(vstr.c_str());
				}
				ImGui::NextColumn();

				ImGui::PopID();
			}
		}
		clipper.End();

	}

	ImGui::Columns(1);
}
