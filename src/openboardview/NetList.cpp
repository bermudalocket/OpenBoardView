#include "NetList.h"

#include "imgui/imgui.h"
#include <algorithm>
#include <cstring>
#include <vector>

NetList::NetList(KeyBindings &keyBindings,
                 TcharStringCallback cbNetSelected,
                 TrenameCallback cbRename,
                 TNetVoltageGetStr cbGetVoltage,
                 TNetVoltageEdit cbEditVoltage)
    : keyBindings(keyBindings) {
	cbNetSelected_ = cbNetSelected;
	cbRename_      = cbRename;
	cbGetVoltage_  = cbGetVoltage;
	cbEditVoltage_ = cbEditVoltage;
}

NetList::~NetList() {}

void NetList::Draw(const char *title, bool *p_open, Board *board) {
	int width  = 500;
	int height = 640;

	ImGui::SetNextWindowSize(ImVec2(width, height));
	ImGui::Begin(title, p_open);

	ImGui::Columns(2, "net_infos");
	ImGui::SetColumnWidth(0, 220);
	ImGui::Separator();
	static bool sortAscending = true;
	if (ImGui::SmallButton(sortAscending ? "Name ^" : "Name v")) {
		sortAscending = !sortAscending;
	}
	ImGui::NextColumn();
	ImGui::Text("Voltage (exp / actual)");
	ImGui::NextColumn();
	ImGui::Separator();

	static int selected         = -1;
	static int renameIdx        = -1;
	static char renameBuf[256]  = {};
	static bool openRenameModal = false;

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
				bool sel = ImGui::Selectable(
				    net_name.c_str(), selected == netIdx, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick);

				if (ImGui::BeginPopupContextItem("net_ctx")) {
					ImGui::TextUnformatted(net_name.c_str());
					if (!net->original_name.empty() && net->original_name != net->name) {
						ImGui::TextDisabled("(original: %s)", net->original_name.c_str());
					}
					ImGui::Separator();
					if (ImGui::MenuItem("Rename...")) {
						renameIdx = netIdx;
						strncpy(renameBuf, net_name.c_str(), sizeof(renameBuf) - 1);
						renameBuf[sizeof(renameBuf) - 1] = '\0';
						openRenameModal                  = true;
					}
					if (!net->original_name.empty() && net->original_name != net->name) {
						if (ImGui::MenuItem("Revert to original")) {
							if (cbRename_) cbRename_(net->original_name, "");
						}
					}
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
					if (ImGui::IsMouseDoubleClicked(0)) {
						cbNetSelected_(net_name.c_str());
					}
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

		if (openRenameModal) {
			ImGui::OpenPopup("Rename Net");
			openRenameModal = false;
		}

		if (ImGui::BeginPopupModal("Rename Net", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			if (renameIdx >= 0 && renameIdx < (int)nets.size()) {
				auto &net = nets.at(renameIdx);
				ImGui::Text("Original name: %s", net->original_name.c_str());
				ImGui::SetNextItemWidth(300);
				if (ImGui::IsWindowAppearing()) {
					const char *clip = ImGui::GetClipboardText();
					if (clip && clip[0]) {
						strncpy(renameBuf, clip, sizeof(renameBuf) - 1);
						renameBuf[sizeof(renameBuf) - 1] = '\0';
					}
					ImGui::SetKeyboardFocusHere();
				}
				bool rcommit = ImGui::InputText("New name##netinput", renameBuf, sizeof(renameBuf),
				                                ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
				ImGui::Spacing();
				if (ImGui::Button("Apply") || rcommit) {
					if (cbRename_) cbRename_(net->original_name, renameBuf);
					ImGui::CloseCurrentPopup();
				}
				ImGui::SameLine();
				if (ImGui::Button("Revert to Original")) {
					if (cbRename_) cbRename_(net->original_name, "");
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

	ImGui::Columns(1);
	ImGui::Separator();

	if (ImGui::IsWindowHovered() && keyBindings.isPressed("CloseDialog")) {
		*p_open = false;
	}

	ImGui::End();
}
