#include "BoardView.h"

#include <algorithm>
#include <string>
#include <vector>

#include "Program.h"

#include "imgui/imgui.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"

namespace Preferences {

Program::Program(KeyBindings &keybindings, Confparse &obvconfig, Config &config, BoardView &boardView)
	: keybindings(keybindings), obvconfig(obvconfig), config(config), boardView(boardView) {
}

void Program::menuItem() {
	if (ImGui::MenuItem("Program Preferences")) {
		// Make a copy to be able to restore if cancelled
		configCopy = config;
		shown = true;
	}
}

void Program::render() {
	bool p_open = true;
	auto &io = ImGui::GetIO();
	ImGuiStyle &style = ImGui::GetStyle();

	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), 0, ImVec2(0.5f, 0.5f));
	if (ImGui::BeginPopupModal("Program Preferences", &p_open, ImGuiWindowFlags_AlwaysAutoResize)) {
		shown = false;
		wasOpen = true;

		int t;

		t = config.windowX;
		RightAlignedText("Window width", DPI(250));
		ImGui::SameLine();
		if (ImGui::InputInt("##windowX", &t)) {
			if (t > 400) config.windowX = t;
		}

		t = config.windowY;
		RightAlignedText("Window height", DPI(250));
		ImGui::SameLine();
		if (ImGui::InputInt("##windowY", &t)) {
			if (t > 320) config.windowY = t;
		}

		std::vector<char> newFont(config.fontName.c_str(), config.fontName.c_str() + config.fontName.size() + 1); // Copy string data + '\0' char
		if (newFont.size() < 256)                                          // reserve space for new font name
			newFont.resize(256, '\0');                                     // Max font name length is 255 characters
		RightAlignedText("Font name", DPI(250));
		ImGui::SameLine();
		if (ImGui::InputText("##fontName", newFont.data(), newFont.size())) {
			config.fontName = newFont.data();
			boardView.reloadFonts = true;
		}

		t = config.fontSize;
		RightAlignedText("Font size", DPI(250));
		ImGui::SameLine();
		if (ImGui::InputInt("##fontSize", &t)) {
			if (t < 8) {
				t = 8;
			} else if (t > Fonts::MAX_FONT_SIZE) { // 50 is a value that hopefully should not break with too many fonts and 1024x1024 texture limits
				t = Fonts::MAX_FONT_SIZE;
			}
			config.fontSize = t;
		}

		t = config.dpi;
		RightAlignedText("Screen DPI", DPI(250));
		ImGui::SameLine();
		if (ImGui::InputInt("##dpi", &t)) {
			if ((t > 25) && (t < 600)) {
				config.dpi = t;
				setDPI(t);
			}
		}

#ifdef _WIN32
		ImGui::Separator();

		RightAlignedText("PDF software executable", DPI(250));
		ImGui::SameLine();

		std::vector<char> newpdfSoftwarePath(config.pdfSoftwarePath.c_str(), config.pdfSoftwarePath.c_str() + config.pdfSoftwarePath.size() + 1); // Copy string data + '\0' char
		if (newpdfSoftwarePath.size() < 32768) // reserve space for new path
			newpdfSoftwarePath.resize(32768, '\0'); // Max path length is 32768 characters
		if (ImGui::InputText("##pdfSoftwarePath", newpdfSoftwarePath.data(), newpdfSoftwarePath.size())) {
			config.pdfSoftwarePath = newpdfSoftwarePath.data();
		}
		ImGui::SameLine();
		if (ImGui::Button("Browse##pdfSoftwarePath")) {
			auto path = show_file_picker();
			if (!path.empty()) {
				config.pdfSoftwarePath = path.string();
			}
		}
#endif

		ImGui::Separator();


		t = config.zoomFactor * 10;
		RightAlignedText("Zoom step", DPI(250));
		ImGui::SameLine();
		if (ImGui::InputInt("##zoomStep", &t)) {
			config.zoomFactor = t / 10.0f;
		}

		RightAlignedText("Zoom modifier", DPI(250));
		ImGui::SameLine();
		ImGui::InputInt("##zoomModifier", &config.zoomModifier);

		RightAlignedText("Show info panel", DPI(250));
		ImGui::SameLine();
		ImGui::Checkbox("##showInfoPanel", &config.showInfoPanel);

		RightAlignedText("Info panel zoom", DPI(250));
		ImGui::SameLine();
		if (ImGui::InputFloat("##partZoomScaleOutFactor", &config.partZoomScaleOutFactor)) {
			if (config.partZoomScaleOutFactor < 1.1) config.partZoomScaleOutFactor = 1.1;
		}

		RightAlignedText("Center/zoom search results", DPI(250));
		ImGui::SameLine();
		ImGui::Checkbox("##centerZoomSearchResults", &config.centerZoomSearchResults);

		RightAlignedText("Panning step", DPI(250));
		ImGui::SameLine();
		ImGui::InputInt("##panningStep", &config.panFactor);

		RightAlignedText("Pan modifier", DPI(250));
		ImGui::SameLine();
		ImGui::InputInt("##panModifier", &config.panModifier);

		RightAlignedText("Flip mode", DPI(250));
		ImGui::SameLine();
		ImGui::RadioButton("Viewport", &config.flipMode, 0);
		ImGui::SameLine();
		ImGui::RadioButton("Mouse", &config.flipMode, 1);

		RightAlignedText("Show FPS", DPI(250));
		ImGui::SameLine();
		ImGui::Checkbox("##showFPS", &config.showFPS);

		ImGui::SameLine();
		RightAlignedText("Slow CPU", DPI(150));
		ImGui::SameLine();
		if (ImGui::Checkbox("##slowCPU", &config.slowCPU)) {
			style.AntiAliasedLines = !config.slowCPU;
			style.AntiAliasedFill  = !config.slowCPU;
		}

		ImGui::Separator();

		boardAppearance.render();

		ImGui::Separator();
		if (ImGui::CollapsingHeader("Quick value buttons", ImGuiTreeNodeFlags_DefaultOpen)) {
			ImGui::TextDisabled("Smart unit appends Ω, F, or H for resistor, capacitor, or inductor components.");
			if (ImGui::BeginChild("##quickValueButtons", ImVec2(DPI(700), DPI(190)), true)) {
				ImGui::TextDisabled(""); ImGui::SameLine(DPI(58)); ImGui::TextDisabled("Label"); ImGui::SameLine(DPI(170)); ImGui::TextDisabled("Value"); ImGui::SameLine(DPI(282)); ImGui::TextDisabled("Action");
				for (size_t i = 0; i < config.quickValueButtons.size(); ++i) {
					QuickValueButton &button = config.quickValueButtons[i];
					ImGui::PushID(static_cast<int>(i));
					if (ImGui::SmallButton("^##up") && i > 0) {
						std::swap(config.quickValueButtons[i], config.quickValueButtons[i - 1]);
						ImGui::PopID();
						break;
					}
					ImGui::SameLine();
					if (ImGui::SmallButton("v##down") && i + 1 < config.quickValueButtons.size()) {
						std::swap(config.quickValueButtons[i], config.quickValueButtons[i + 1]);
						ImGui::PopID();
						break;
					}
					ImGui::SameLine();
					ImGui::SetNextItemWidth(DPI(105));
					ImGui::InputText("##label", &button.label);
					ImGui::SameLine();
					ImGui::SetNextItemWidth(DPI(105));
					ImGui::InputText("##value", &button.value);
					ImGui::SameLine();
					const char *modeNames[] = {"Resistor", "Capacitor", "Smart unit"};
					ImGui::SetNextItemWidth(DPI(115));
					if (ImGui::BeginCombo("##mode", modeNames[button.mode >= 0 && button.mode <= 2 ? button.mode : 2])) {
						for (int mode = 0; mode < 3; ++mode) {
							bool selected = button.mode == mode;
							if (ImGui::Selectable(modeNames[mode], selected)) button.mode = mode;
							if (selected) ImGui::SetItemDefaultFocus();
						}
						ImGui::EndCombo();
					}
					ImGui::SameLine();
					if (ImGui::SmallButton("X##remove")) {
						config.quickValueButtons.erase(config.quickValueButtons.begin() + i);
						ImGui::PopID();
						break;
					}
					ImGui::PopID();
				}
			}
			ImGui::EndChild();
			if (config.quickValueButtons.size() < 128) {
				if (ImGui::Button("Add value button")) config.quickValueButtons.push_back(QuickValueButton{"New", "1", 2});
			} else ImGui::TextDisabled("Maximum of 128 value buttons.");
		}

		if (ImGui::CollapsingHeader("Quick resize buttons", ImGuiTreeNodeFlags_DefaultOpen)) {
			ImGui::TextDisabled("Dimensions use the board's coordinate units. Pin count 0 applies to any component.");
			if (ImGui::BeginChild("##quickResizeButtons", ImVec2(DPI(700), DPI(190)), true)) {
				ImGui::TextDisabled(""); ImGui::SameLine(DPI(58)); ImGui::TextDisabled("Label"); ImGui::SameLine(DPI(170)); ImGui::TextDisabled("Width"); ImGui::SameLine(DPI(254)); ImGui::TextDisabled("Height"); ImGui::SameLine(DPI(338)); ImGui::TextDisabled("Pins");
				for (size_t i = 0; i < config.quickResizeButtons.size(); ++i) {
					QuickResizeButton &button = config.quickResizeButtons[i];
					ImGui::PushID(static_cast<int>(i));
					if (ImGui::SmallButton("^##up") && i > 0) {
						std::swap(config.quickResizeButtons[i], config.quickResizeButtons[i - 1]);
						ImGui::PopID();
						break;
					}
					ImGui::SameLine();
					if (ImGui::SmallButton("v##down") && i + 1 < config.quickResizeButtons.size()) {
						std::swap(config.quickResizeButtons[i], config.quickResizeButtons[i + 1]);
						ImGui::PopID();
						break;
					}
					ImGui::SameLine();
					ImGui::SetNextItemWidth(DPI(105));
					ImGui::InputText("##label", &button.label);
					ImGui::SameLine();
					ImGui::SetNextItemWidth(DPI(90));
					ImGui::InputFloat("##width", &button.width, 0.01f, 0.1f, "%.2f");
					if (!(button.width > 0.f)) button.width = 1.f;
					ImGui::SameLine();
					ImGui::SetNextItemWidth(DPI(90));
					ImGui::InputFloat("##height", &button.height, 0.01f, 0.1f, "%.2f");
					if (!(button.height > 0.f)) button.height = 1.f;
					ImGui::SameLine();
					ImGui::SetNextItemWidth(DPI(70));
					ImGui::InputInt("##pins", &button.pinCount);
					if (button.pinCount < 0) button.pinCount = 0;
					ImGui::SameLine();
					if (ImGui::SmallButton("X##remove")) {
						config.quickResizeButtons.erase(config.quickResizeButtons.begin() + i);
						ImGui::PopID();
						break;
					}
					ImGui::PopID();
				}
			}
			ImGui::EndChild();
			if (config.quickResizeButtons.size() < 128) {
				if (ImGui::Button("Add resize button")) config.quickResizeButtons.push_back(QuickResizeButton{"New", 50.f, 50.f, 0});
			} else ImGui::TextDisabled("Maximum of 128 resize buttons.");
		}

		ImGui::Separator();
		{
			char keybuf[1024];
			int i;
			ImGui::Text("FZ Key");
			ImGui::SameLine();
			for (i = 0; i < 44; i++) {
				sprintf(keybuf + (i * 12),
				        "0x%08lx%s",
				        (long unsigned int)config.FZKey[i],
				        (i != 43) ? ((i + 1) % 4 ? "  " : "\r\n")
				                  : ""); // yes, a nested inline-if-else. add \r\n after every 4 values, except if the last
			}
			if (ImGui::InputTextMultiline(
			        "##fzkey", keybuf, sizeof(keybuf), ImVec2(DPI(450), ImGui::GetTextLineHeight() * 12.5), 0, NULL, keybuf)) {

				// Strip the line breaks out.
				char *c = keybuf;
				while (*c) {
					if ((*c == '\r') || (*c == '\n')) *c = ' ';
					c++;
				}
				config.SetFZKey(keybuf);
			}
		}

		ImGui::Separator();
		{
			char caekeybuf[1024];
			int i;
			ImGui::Text("CAE Key");
			ImGui::SameLine();
			for (i = 0; i < 44; i++) {
				sprintf(caekeybuf + (i * 12),
				        "0x%08lx%s",
				        (long unsigned int)config.CAEKey[i],
				        (i != 43) ? ((i + 1) % 4 ? "  " : "\r\n")
				                  : ""); // yes, a nested inline-if-else. add \r\n after every 4 values, except if the last
			}
			if (ImGui::InputTextMultiline(
			        "##caekey", caekeybuf, sizeof(caekeybuf), ImVec2(DPI(450), ImGui::GetTextLineHeight() * 12.5), 0, NULL, caekeybuf)) {

				// Strip the line breaks out.
				char *c = caekeybuf;
				while (*c) {
					if ((*c == '\r') || (*c == '\n')) *c = ' ';
					c++;
				}
				config.SetCAEKey(caekeybuf);
			}
		}

		ImGui::Separator();
		ImGui::Text("XZZ PCB Key");
		ImGui::SameLine();

		std::vector<char> newXZZPCBKey(config.XZZPCBKeyStr.c_str(), config.XZZPCBKeyStr.c_str() + config.XZZPCBKeyStr.size() + 1); // Copy string data + '\0' char
		if (newXZZPCBKey.size() < 19) // reserve space for new key
			newXZZPCBKey.resize(19, '\0'); // Max string length is 18 (2 chars fo 0x prefix, 16 hex chars) + 1 nul char
		if (ImGui::InputText("##XZZPCBKey", newXZZPCBKey.data(), newXZZPCBKey.size())) {
			config.SetXZZPCBKey(newXZZPCBKey.data());
		}

		ImGui::Separator();

		if (ImGui::Button("Save")) {
			config.writeToConfig(obvconfig);
			ImGui::CloseCurrentPopup();
			wasOpen = false;
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel") || this->keybindings.isPressed("CloseDialog")) {
			config = configCopy;
			setDPI(config.dpi);
			boardView.reloadFonts = true;
			ImGui::CloseCurrentPopup();
			wasOpen = false;
		}
		ImGui::SameLine();
		if (ImGui::Button("Reset")) {
			config = Config{};
		}

		ImGui::EndPopup();
	}

	if (!p_open) { // ImGui tells us the popup is closed
		if (wasOpen) {
			// We need to run this only once when the popup is closed with the popup title bar close button
			// If it was closed with our Save or Cancel button, we already did what we had to do and was_open is already false
			config = configCopy;
			setDPI(config.dpi);
			boardView.reloadFonts = true;
			wasOpen = false;
		}
	}

	if (shown) {
		ImGui::OpenPopup("Program Preferences");
	}
}

} // namespace Preferences
