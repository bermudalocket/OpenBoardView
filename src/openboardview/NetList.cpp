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

void NetList::Draw(Board *board) {
	ImGui::Columns(2, "net_infos");
	static bool sortAscending = true;
	if (ImGui::SmallButton(sortAscending ? "Name ^" : "Name v")) {
		sortAscending = !sortAscending;
	}
	ImGui::NextColumn();
	ImGui::TextUnformatted("Voltage");
	ImGui::SetItemTooltip("Expected / actual");
	ImGui::NextColumn();
	ImGui::Separator();

	static int selected         = -1;

	if (board) {
		auto &nets = board->Nets();
		std::vector<int> order(nets.size());
		for (size_t i = 0; i < nets.size(); ++i) order[i] = static_cast<int>(i);
		std::sort(order.begin(), order.end(), [&nets](int lhs, int rhs) {
			return nets.at(lhs)->name < nets.at(rhs)->name;
		});
		if (!sortAscending) std::reverse(order.begin(), order.end());

		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(order.size()));
		while (clipper.Step()) {
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
				int netIdx           = order.at(i);
				auto &net            = nets.at(netIdx);
				std::string net_name = net->name;

				ImGui::PushID(netIdx);
				bool sel = ImGui::Selectable(net_name.c_str(), selected == netIdx, ImGuiSelectableFlags_SpanAllColumns);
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
					selected = netIdx;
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
