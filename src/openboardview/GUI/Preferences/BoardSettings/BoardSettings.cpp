#include "platform.h" // Should be kept first
#include "../../../LengthInputs.h"
#include "BoardSettings.h"

#include "imgui/imgui.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include "GUI/DPI.h"
#include "confparse.h"

#include <cmath>

namespace Preferences {

static const char kTestPadSizeKey[] = "SinglePinTestPadOutlineSize";

BoardSettings::BoardSettings(const KeyBindings &keybindings, ::BackgroundImage &backgroundImage, ::PDFFile &pdfFile) : keybindings(keybindings), backgroundImagePreferences(backgroundImage), pdfFilePreferences(pdfFile) {
}

void BoardSettings::loadFromConfig(const filesystem::path &filepath) {
	configPath = filepath;
	testPadSize = 0.f;
	std::error_code error;
	if (!configPath.empty() && filesystem::exists(configPath, error)) {
		Confparse config{};
		if (config.Load(configPath) == 0) {
			const float size = static_cast<float>(config.ParseDouble(kTestPadSizeKey, 0.0));
			if (std::isfinite(size) && size > 0.f) testPadSize = size;
		}
	}
	testPadSizeDraft = testPadSize;
	testPadSizeSaveFailed = false;
}

void BoardSettings::menuItem() {
	if (ImGui::MenuItem("Board Settings") && !shown) {
		testPadSizeDraft = testPadSize;
		testPadSizeSaveFailed = false;
		shown = true;
	}
}

bool BoardSettings::render() {
	bool geometryChanged = false;
	if (shown) {
		ImGui::Begin("Board Settings", &shown, ImGuiWindowFlags_AlwaysAutoResize);

		if (!configPath.empty()) {
			ImGui::SetNextItemWidth(DPI(115));
			if (LengthInputs::InputMm("Default one-pin test pad outline size (mm)", testPadSizeDraft))
				testPadSizeSaveFailed = false;
			ImGui::SetItemTooltip("Circle diameter or square side length. Enter 0 to use the footprint size.");
			if (testPadSizeSaveFailed) ImGui::TextUnformatted("Could not save the test pad size.");
		}

		ImGui::Separator();
		pdfFilePreferences.render(true);

		ImGui::Separator();
		backgroundImagePreferences.render(true);

		ImGui::Separator();
		ImGui::Text("%s", "Note: board settings are stored in the .conf file associated with the boardview file.");

		if (!shown) { // modal just closed after title bar close button clicked, Save/Cancel modify shown so this must stay above
			pdfFilePreferences.cancel();
			backgroundImagePreferences.cancel();
		}

		ImGui::BeginDisabled(!std::isfinite(testPadSizeDraft) || testPadSizeDraft < 0.f);
		const bool save = ImGui::Button("Save");
		ImGui::EndDisabled();
		if (save) {
			testPadSizeSaveFailed = false;
			if (!configPath.empty() && testPadSizeDraft != testPadSize) {
				try {
					Confparse config{};
					testPadSizeSaveFailed = config.Load(configPath) != 0 || !config.WriteFloat(kTestPadSizeKey, testPadSizeDraft);
				} catch (const filesystem::filesystem_error &) {
					testPadSizeSaveFailed = true;
				}
				if (!testPadSizeSaveFailed) {
					testPadSize = testPadSizeDraft;
					geometryChanged = true;
				}
			}
			if (!testPadSizeSaveFailed) {
				shown = false;
				pdfFilePreferences.save();
				backgroundImagePreferences.save();
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel") || (ImGui::IsWindowHovered() && this->keybindings.isPressed("CloseDialog"))) {
			shown = false;
			pdfFilePreferences.cancel();
			backgroundImagePreferences.cancel();
		}
		ImGui::SameLine();
		if (ImGui::Button("Clear")) {
			pdfFilePreferences.clear();
			backgroundImagePreferences.clear();
			testPadSizeDraft = 0.f;
			testPadSizeSaveFailed = false;
		}

		ImGui::End();
	} else {
		pdfFilePreferences.render(false);
		backgroundImagePreferences.render(false);
	}
	return geometryChanged;
}

} // namespace Preferences

