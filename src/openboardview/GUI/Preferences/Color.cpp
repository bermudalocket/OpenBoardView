#include "Color.h"

#include "imgui/imgui.h"

#include "GUI/DPI.h"
#include "GUI/widgets.h"

namespace Preferences {


Color::Color(KeyBindings &keyBindings, Confparse &obvconfig, ColorScheme &colorScheme)
	: keyBindings(keyBindings), obvconfig(obvconfig), colorScheme(colorScheme) {
}

bool Color::ColorPreferencesItem(
    const char *label, int label_width, const char *butlabel, const char *conflabel, int var_width, uint32_t *c,
    float *size, const char *size_conflabel, float *thickness, const char *thickness_conflabel) {
	bool changed = false;
	std::string picker_id = "##cp_" + std::string(conflabel);
	char buf[20];
	snprintf(buf, sizeof(buf), "%08X", ColorScheme::byte4swap(*c));
	RightAlignedText(label, label_width);
	ImGui::SameLine();

	// Clickable swatch — opens inline color picker popup
	{
		ImVec4 col = ImGui::ColorConvertU32ToFloat4(*c);
		float col4[4] = {col.x, col.y, col.z, col.w};
		if (ImGui::ColorEdit4(picker_id.c_str(), col4,
		        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel |
		        ImGuiColorEditFlags_AlphaPreview | ImGuiColorEditFlags_AlphaBar)) {
			*c = ImGui::ColorConvertFloat4ToU32(ImVec4(col4[0], col4[1], col4[2], col4[3]));
			snprintf(buf, sizeof(buf), "%08X", ColorScheme::byte4swap(*c));
			char cfgbuf[24];
			snprintf(cfgbuf, sizeof(cfgbuf), "0x%08x", ColorScheme::byte4swap(*c));
			obvconfig.WriteStr(conflabel, cfgbuf);
			changed = true;
		}
	}

	ImGui::SameLine();
	ImGui::PushItemWidth(var_width);
	if (ImGui::InputText(
	        butlabel, buf, sizeof(buf), ImGuiInputTextFlags_CharsNoBlank | ImGuiInputTextFlags_CharsHexadecimal, nullptr, buf)) {
		*c = ColorScheme::byte4swap(strtoll(buf, NULL, 16));
		snprintf(buf, sizeof(buf), "0x%08x", ColorScheme::byte4swap(*c));
		obvconfig.WriteStr(conflabel, buf);
		changed = true;
	}
	ImGui::PopItemWidth();
	if (size != nullptr && size_conflabel != nullptr) {
		ImGui::SameLine();
		std::string size_id = "##size_" + std::string(size_conflabel);
		ImGui::PushItemWidth(DPI(70));
		if (ImGui::DragFloat(size_id.c_str(), size, 0.05f, 0.1f, 5.0f, "%.1fx")) {
			obvconfig.WriteFloat(size_conflabel, *size);
			changed = true;
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Text size multiplier (1.0 = default)");
		ImGui::PopItemWidth();
	}
	if (thickness != nullptr && thickness_conflabel != nullptr) {
		ImGui::SameLine();
		std::string thick_id = "##thick_" + std::string(thickness_conflabel);
		ImGui::PushItemWidth(DPI(70));
		if (ImGui::DragFloat(thick_id.c_str(), thickness, 0.5f, 0.5f, 20.0f, "%.1fpx")) {
			obvconfig.WriteFloat(thickness_conflabel, *thickness);
			changed = true;
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Outline thickness in pixels");
		ImGui::PopItemWidth();
	}
	return changed;
}

void Color::menuItem() {
	if (ImGui::MenuItem("Colour Preferences")) {
		shown = true;
	}
}

bool Color::render() {
	bool m_needsRedraw = false;
	bool p_open = true;

	//	ImGui::PushStyleColor(ImGuiCol_PopupBg, 0xffe0e0e0);
	ImGuiIO& io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), 0, ImVec2(0.5f, 0.5f));;
	if (ImGui::BeginPopupModal("Colour Preferences", &p_open, ImGuiWindowFlags_AlwaysAutoResize)) {
		shown = false;

		ImGui::Dummy(ImVec2(1, DPI(5)));
		RightAlignedText("Base theme", DPI(200));
		ImGui::SameLine();
		{
			int tc        = 0;
			const char *v = obvconfig.ParseStr("colorTheme", "default");
			if (strcmp(v, "dark") == 0) {
				tc = 1;
			}
			if (ImGui::RadioButton("Light", &tc, 0)) {
				obvconfig.WriteStr("colorTheme", "light");
				colorScheme.ThemeSetStyle("light");
				colorScheme.writeToConfig(obvconfig);
				m_needsRedraw = true;
			}
			ImGui::SameLine();
			if (ImGui::RadioButton("Dark", &tc, 1)) {
				obvconfig.WriteStr("colorTheme", "dark");
				colorScheme.ThemeSetStyle("dark");
				colorScheme.writeToConfig(obvconfig);
				m_needsRedraw = true;
			}
		}
		ImGui::Dummy(ImVec2(1, DPI(5)));

		auto item = [&](const char *label, int label_width, const char *butlabel, const char *conflabel,
		                int var_width, uint32_t *c, float *size = nullptr, const char *size_conflabel = nullptr,
		                float *thickness = nullptr, const char *thickness_conflabel = nullptr) {
			if (ColorPreferencesItem(label, label_width, butlabel, conflabel, var_width, c,
			                         size, size_conflabel, thickness, thickness_conflabel)) {
				m_needsRedraw = true;
			}
		};

		item("Background", DPI(200), "##Background", "backgroundColor", DPI(150), &colorScheme.backgroundColor);
		item("Board fill", DPI(200), "##Boardfill", "boardFillColor", DPI(150), &colorScheme.boardFillColor);
		item(
		    "Board outline", DPI(200), "##BoardOutline", "boardOutlineColor", DPI(150), &colorScheme.boardOutlineColor,
		    nullptr, nullptr, &colorScheme.boardOutlineThickness, "boardOutlineThickness");

		ImGui::Dummy(ImVec2(1, DPI(10)));
		ImGui::Text("Parts");
		ImGui::Separator();
		item("Outline", DPI(200), "##PartOutline", "partOutlineColor", DPI(150), &colorScheme.partOutlineColor,
		    nullptr, nullptr, &colorScheme.partOutlineThickness, "partOutlineThickness");
		item("Hull", DPI(200), "##PartHull", "partHullColor", DPI(150), &colorScheme.partHullColor);
		item("Fill", DPI(200), "##PartFill", "partFillColor", DPI(150), &colorScheme.partFillColor);
		item("Text", DPI(200), "##PartText", "partTextColor", DPI(150), &colorScheme.partTextColor, &colorScheme.partTextSize, "partTextSize");
		item(
		    "Selected", DPI(200), "##PartSelected", "partHighlightedColor", DPI(150), &colorScheme.partHighlightedColor);
		item("Fill (selected)",
		                     DPI(200),
		                     "##PartFillSelected",
		                     "partHighlightedFillColor",
		                     DPI(150),
		                     &colorScheme.partHighlightedFillColor);
		item("Text (selected)", DPI(200), "##PartHighlightedText", "partHighlightedTextColor", DPI(150), &colorScheme.partHighlightedTextColor, &colorScheme.partHighlightedTextSize, "partHighlightedTextSize");
		item("Text background (selected)",
		                     DPI(200),
		                     "##PartHighlightedTextBackground",
		                     "partHighlightedTextBackgroundColor",
		                     DPI(150),
		                     &colorScheme.partHighlightedTextBackgroundColor);
		item("Resistor outline",    DPI(200), "##ResistorOutline",   "partResistorColor",       DPI(150), &colorScheme.partResistorColor,
		    nullptr, nullptr, &colorScheme.partResistorThickness, "partResistorThickness");
		item("Resistor fill",       DPI(200), "##ResistorFill",     "partResistorFillColor",   DPI(150), &colorScheme.partResistorFillColor);
		item("Capacitor outline",   DPI(200), "##CapacitorOutline", "partCapacitorColor",      DPI(150), &colorScheme.partCapacitorColor,
		    nullptr, nullptr, &colorScheme.partCapacitorThickness, "partCapacitorThickness");
		item("Capacitor fill",      DPI(200), "##CapacitorFill",    "partCapacitorFillColor",  DPI(150), &colorScheme.partCapacitorFillColor);
		item("Inductor outline",    DPI(200), "##InductorOutline",  "partInductorColor",       DPI(150), &colorScheme.partInductorColor);
		item("Inductor fill",       DPI(200), "##InductorFill",     "partInductorFillColor",   DPI(150), &colorScheme.partInductorFillColor);
		item("RF inductor outline", DPI(200), "##RFInductorOutline", "partRFInductorColor", DPI(150), &colorScheme.partRFInductorColor);
		item("RF inductor fill",    DPI(200), "##RFInductorFill",    "partRFInductorFillColor", DPI(150), &colorScheme.partRFInductorFillColor);
		item("Ferrite bead outline", DPI(200), "##FerriteBeadOutline", "partFerriteBeadColor", DPI(150), &colorScheme.partFerriteBeadColor);
		item("Ferrite bead fill",    DPI(200), "##FerriteBeadFill", "partFerriteBeadFillColor", DPI(150), &colorScheme.partFerriteBeadFillColor);
		item("IC outline",          DPI(200), "##ICOutline",        "partICColor",             DPI(150), &colorScheme.partICColor);
		item("IC fill",             DPI(200), "##ICFill",           "partICFillColor",         DPI(150), &colorScheme.partICFillColor);
		item("Connector outline",   DPI(200), "##ConnectorOutline", "partConnectorColor",      DPI(150), &colorScheme.partConnectorColor);
		item("Connector fill",      DPI(200), "##ConnectorFill",    "partConnectorFillColor",  DPI(150), &colorScheme.partConnectorFillColor);
		item("EMI/RF filter outline",DPI(200), "##EMIFilterOutline", "partEMIFilterColor",      DPI(150), &colorScheme.partEMIFilterColor);
		item("EMI/RF filter fill",  DPI(200), "##EMIFilterFill",    "partEMIFilterFillColor",  DPI(150), &colorScheme.partEMIFilterFillColor);
		item("Fuse outline",        DPI(200), "##FuseOutline",      "partFuseColor",           DPI(150), &colorScheme.partFuseColor);
		item("Fuse fill",           DPI(200), "##FuseFill",         "partFuseFillColor",       DPI(150), &colorScheme.partFuseFillColor);
		item("Crystal outline",     DPI(200), "##CrystalOutline",   "partCrystalColor",        DPI(150), &colorScheme.partCrystalColor);
		item("Crystal fill",        DPI(200), "##CrystalFill",      "partCrystalFillColor",    DPI(150), &colorScheme.partCrystalFillColor);
		item("Diode outline",       DPI(200), "##DiodeOutline",     "partDiodeColor",          DPI(150), &colorScheme.partDiodeColor);
		item("Diode fill",          DPI(200), "##DiodeFill",        "partDiodeFillColor",      DPI(150), &colorScheme.partDiodeFillColor);
		item("Transistor outline",  DPI(200), "##TransistorOutline","partTransistorColor",     DPI(150), &colorScheme.partTransistorColor);
		item("Transistor fill",     DPI(200), "##TransistorFill",   "partTransistorFillColor", DPI(150), &colorScheme.partTransistorFillColor);
		item("Empty outline",       DPI(200), "##EmptyOutline",     "partEmptyColor",          DPI(150), &colorScheme.partEmptyColor,
		    nullptr, nullptr, &colorScheme.partEmptyThickness, "partEmptyThickness");
		item("Empty fill",          DPI(200), "##EmptyFill",        "partEmptyFillColor",      DPI(150), &colorScheme.partEmptyFillColor);

		ImGui::Dummy(ImVec2(1, DPI(10)));
		ImGui::Text("Pins");
		ImGui::Separator();
		item("Default", DPI(200), "##PinDefault", "pinDefaultColor", DPI(150), &colorScheme.pinDefaultColor);
		item(
		    "Default text", DPI(200), "##PinDefaultText", "pinDefaultTextColor", DPI(150), &colorScheme.pinDefaultTextColor, &colorScheme.pinDefaultTextSize, "pinDefaultTextSize");
		item(
		    "Text background", DPI(200), "##PinTextBackground", "pinTextBackgroundColor", DPI(150), &colorScheme.pinTextBackgroundColor);
		item("Ground", DPI(200), "##PinGround", "pinGroundColor", DPI(150), &colorScheme.pinGroundColor);
		item("Ground fill", DPI(200), "##PinGroundFill", "pinGroundFillColor", DPI(150), &colorScheme.pinGroundFillColor);
		item("Power", DPI(200), "##PinPower", "pinPowerColor", DPI(150), &colorScheme.pinPowerColor);
		item("Power fill", DPI(200), "##PinPowerFill", "pinPowerFillColor", DPI(150), &colorScheme.pinPowerFillColor);
		item("Resistor",       DPI(200), "##PinResistor",       "pinResistorColor",       DPI(150), &colorScheme.pinResistorColor);
		item("Resistor fill",  DPI(200), "##PinResistorFill",   "pinResistorFillColor",   DPI(150), &colorScheme.pinResistorFillColor);
		item("Capacitor",      DPI(200), "##PinCapacitor",      "pinCapacitorColor",      DPI(150), &colorScheme.pinCapacitorColor);
		item("Capacitor fill", DPI(200), "##PinCapacitorFill",  "pinCapacitorFillColor",  DPI(150), &colorScheme.pinCapacitorFillColor);
		item("Inductor",       DPI(200), "##PinInductor",       "pinInductorColor",       DPI(150), &colorScheme.pinInductorColor);
		item("Inductor fill",  DPI(200), "##PinInductorFill",   "pinInductorFillColor",   DPI(150), &colorScheme.pinInductorFillColor);
		item("RF inductor",    DPI(200), "##PinRFInductor",    "pinRFInductorColor",    DPI(150), &colorScheme.pinRFInductorColor);
		item("RF inductor fill", DPI(200), "##PinRFInductorFill", "pinRFInductorFillColor", DPI(150), &colorScheme.pinRFInductorFillColor);
		item("Ferrite bead", DPI(200), "##PinFerriteBead", "pinFerriteBeadColor", DPI(150), &colorScheme.pinFerriteBeadColor);
		item("Ferrite bead fill", DPI(200), "##PinFerriteBeadFill", "pinFerriteBeadFillColor", DPI(150), &colorScheme.pinFerriteBeadFillColor);
		item("IC",             DPI(200), "##PinIC",             "pinICColor",             DPI(150), &colorScheme.pinICColor);
		item("IC fill",        DPI(200), "##PinICFill",         "pinICFillColor",         DPI(150), &colorScheme.pinICFillColor);
		item("Connector",      DPI(200), "##PinConnector",      "pinConnectorColor",      DPI(150), &colorScheme.pinConnectorColor);
		item("Connector fill", DPI(200), "##PinConnectorFill",  "pinConnectorFillColor",  DPI(150), &colorScheme.pinConnectorFillColor);
		item("Fuse",           DPI(200), "##PinFuse",           "pinFuseColor",           DPI(150), &colorScheme.pinFuseColor);
		item("Fuse fill",      DPI(200), "##PinFuseFill",       "pinFuseFillColor",       DPI(150), &colorScheme.pinFuseFillColor);
		item("Crystal",        DPI(200), "##PinCrystal",        "pinCrystalColor",        DPI(150), &colorScheme.pinCrystalColor);
		item("Crystal fill",   DPI(200), "##PinCrystalFill",    "pinCrystalFillColor",    DPI(150), &colorScheme.pinCrystalFillColor);
		item("Diode",          DPI(200), "##PinDiode",          "pinDiodeColor",          DPI(150), &colorScheme.pinDiodeColor);
		item("Diode fill",     DPI(200), "##PinDiodeFill",      "pinDiodeFillColor",      DPI(150), &colorScheme.pinDiodeFillColor);
		item("Transistor",     DPI(200), "##PinTransistor",     "pinTransistorColor",     DPI(150), &colorScheme.pinTransistorColor);
		item("Transistor fill",DPI(200), "##PinTransistorFill", "pinTransistorFillColor", DPI(150), &colorScheme.pinTransistorFillColor);
		item("NC", DPI(200), "##PinNC", "pinNotConnectedColor", DPI(150), &colorScheme.pinNotConnectedColor);
		item("Test pad", DPI(200), "##PinTP", "pinTestPadColor", DPI(150), &colorScheme.pinTestPadColor);
		item("Test pad fill", DPI(200), "##PinTPF", "pinTestPadFillColor", DPI(150), &colorScheme.pinTestPadFillColor);
		item("A1/1 Pad", DPI(200), "##PinA1", "pinA1PadColor", DPI(150), &colorScheme.pinA1PadColor);

		item("Selected", DPI(200), "##PinSelectedColor", "pinSelectedColor", DPI(150), &colorScheme.pinSelectedColor);
		item(
		    "Selected fill", DPI(200), "##PinSelectedFillColor", "pinSelectedFillColor", DPI(150), &colorScheme.pinSelectedFillColor);
		item(
		    "Selected text", DPI(200), "##PinSelectedTextColor", "pinSelectedTextColor", DPI(150), &colorScheme.pinSelectedTextColor, &colorScheme.pinSelectedTextSize, "pinSelectedTextSize");

		item("Same Net", DPI(200), "##PinSameNetColor", "pinSameNetColor", DPI(150), &colorScheme.pinSameNetColor);
		item(
		    "SameNet fill", DPI(200), "##PinSameNetFillColor", "pinSameNetFillColor", DPI(150), &colorScheme.pinSameNetFillColor);
		item(
		    "SameNet text", DPI(200), "##PinSameNetTextColor", "pinSameNetTextColor", DPI(150), &colorScheme.pinSameNetTextColor, &colorScheme.pinSameNetTextSize, "pinSameNetTextSize");

		item("Halo", DPI(200), "##PinHalo", "pinHaloColor", DPI(150), &colorScheme.pinHaloColor);
		item("Net web strands", DPI(200), "##NetWebStrands", "pinNetWebColor", DPI(150), &colorScheme.pinNetWebColor);
		item(
		    "Net web (otherside)", DPI(200), "##NetWebOSStrands", "pinNetWebOSColor", DPI(150), &colorScheme.pinNetWebOSColor);

		ImGui::Dummy(ImVec2(1, DPI(10)));
		ImGui::Text("Annotations");
		ImGui::Separator();
		item("Box", DPI(200), "##AnnBox", "annotationBoxColor", DPI(150), &colorScheme.annotationBoxColor);
		item("Stalk", DPI(200), "##AnnStalk", "annotationStalkColor", DPI(150), &colorScheme.annotationStalkColor);
		item(
		    "Popup text", DPI(200), "##AnnPopupText", "annotationPopupTextColor", DPI(150), &colorScheme.annotationPopupTextColor, &colorScheme.annotationPopupTextSize, "annotationPopupTextSize");
		item("Popup background",
		                     DPI(200),
		                     "##AnnPopupBackground",
		                     "annotationPopupBackgroundColor",
		                     DPI(150),
		                     &colorScheme.annotationPopupBackgroundColor);

		ImGui::Dummy(ImVec2(1, DPI(10)));
		ImGui::Text("Masks");
		ImGui::Separator();
		item("Pins", DPI(200), "##MaskPins", "selectedMaskPins", DPI(150), &colorScheme.selectedMaskPins);
		item("Parts", DPI(200), "##MaskParts", "selectedMaskParts", DPI(150), &colorScheme.selectedMaskParts);
		item("Outline", DPI(200), "##MaskOutline", "selectedMaskOutline", DPI(150), &colorScheme.selectedMaskOutline);
		item("Boost (Pins)", DPI(200), "##BoostPins", "orMaskPins", DPI(150), &colorScheme.orMaskPins);
		item("Boost (Parts)", DPI(200), "##BoostParts", "orMaskParts", DPI(150), &colorScheme.orMaskParts);
		item("Boost (Outline)", DPI(200), "##BoostOutline", "orMaskOutline", DPI(150), &colorScheme.orMaskOutline);

		ImGui::Separator();

		if (ImGui::Button("Done") || keyBindings.isPressed("CloseDialog")) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	if (shown) {
		ImGui::OpenPopup("Colour Preferences");
	}
	//	ImGui::PopStyleColor();
	//
	return m_needsRedraw;
}

} // namespace Preferences
