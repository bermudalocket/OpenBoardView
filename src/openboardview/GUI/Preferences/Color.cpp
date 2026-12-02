#include "Color.h"

#include "imgui/imgui.h"

#include "GUI/DPI.h"
#include "GUI/widgets.h"

namespace Preferences {


Color::Color(KeyBindings &keyBindings, Confparse &obvconfig, ColorScheme &colorScheme)
	: keyBindings(keyBindings), obvconfig(obvconfig), colorScheme(colorScheme) {
}

void Color::ColorPreferencesItem(
    const char *label, int label_width, const char *butlabel, const char *conflabel, int var_width, uint32_t *c,
    float *size, const char *size_conflabel, float *thickness, const char *thickness_conflabel) {
	std::string picker_id = "##cp_" + std::string(label);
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
		}
	}

	ImGui::SameLine();
	ImGui::PushItemWidth(var_width);
	if (ImGui::InputText(
	        butlabel, buf, sizeof(buf), ImGuiInputTextFlags_CharsNoBlank | ImGuiInputTextFlags_CharsHexadecimal, nullptr, buf)) {
		*c = ColorScheme::byte4swap(strtoll(buf, NULL, 16));
		snprintf(buf, sizeof(buf), "0x%08x", ColorScheme::byte4swap(*c));
		obvconfig.WriteStr(conflabel, buf);
	}
	ImGui::PopItemWidth();
	if (size != nullptr && size_conflabel != nullptr) {
		ImGui::SameLine();
		std::string size_id = "##size_" + std::string(label);
		ImGui::PushItemWidth(DPI(70));
		if (ImGui::DragFloat(size_id.c_str(), size, 0.05f, 0.1f, 5.0f, "%.1fx")) {
			obvconfig.WriteFloat(size_conflabel, *size);
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Text size multiplier (1.0 = default)");
		ImGui::PopItemWidth();
	}
	if (thickness != nullptr && thickness_conflabel != nullptr) {
		ImGui::SameLine();
		std::string thick_id = "##thick_" + std::string(label);
		ImGui::PushItemWidth(DPI(70));
		if (ImGui::DragFloat(thick_id.c_str(), thickness, 0.5f, 0.5f, 20.0f, "%.1fpx")) {
			obvconfig.WriteFloat(thickness_conflabel, *thickness);
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Outline thickness in pixels");
		ImGui::PopItemWidth();
	}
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

		ColorPreferencesItem("Background", DPI(200), "##Background", "backgroundColor", DPI(150), &colorScheme.backgroundColor);
		ColorPreferencesItem("Board fill", DPI(200), "##Boardfill", "boardFillColor", DPI(150), &colorScheme.boardFillColor);
		ColorPreferencesItem(
		    "Board outline", DPI(200), "##BoardOutline", "boardOutlineColor", DPI(150), &colorScheme.boardOutlineColor,
		    nullptr, nullptr, &colorScheme.boardOutlineThickness, "boardOutlineThickness");

		ImGui::Dummy(ImVec2(1, DPI(10)));
		ImGui::Text("Parts");
		ImGui::Separator();
		ColorPreferencesItem("Outline", DPI(200), "##PartOutline", "partOutlineColor", DPI(150), &colorScheme.partOutlineColor,
		    nullptr, nullptr, &colorScheme.partOutlineThickness, "partOutlineThickness");
		ColorPreferencesItem("Hull", DPI(200), "##PartHull", "partHullColor", DPI(150), &colorScheme.partHullColor);
		ColorPreferencesItem("Fill", DPI(200), "##PartFill", "partFillColor", DPI(150), &colorScheme.partFillColor);
		ColorPreferencesItem("Text", DPI(200), "##PartText", "partTextColor", DPI(150), &colorScheme.partTextColor, &colorScheme.partTextSize, "partTextSize");
		ColorPreferencesItem(
		    "Selected", DPI(200), "##PartSelected", "partHighlightedColor", DPI(150), &colorScheme.partHighlightedColor);
		ColorPreferencesItem("Fill (selected)",
		                     DPI(200),
		                     "##PartFillSelected",
		                     "partHighlightedFillColor",
		                     DPI(150),
		                     &colorScheme.partHighlightedFillColor);
		ColorPreferencesItem("Text (selected)", DPI(200), "##PartHighlightedText", "partHighlightedTextColor", DPI(150), &colorScheme.partHighlightedTextColor, &colorScheme.partHighlightedTextSize, "partHighlightedTextSize");
		ColorPreferencesItem("Text background (selected)",
		                     DPI(200),
		                     "##PartHighlightedTextBackground",
		                     "partHighlightedTextBackgroundColor",
		                     DPI(150),
		                     &colorScheme.partHighlightedTextBackgroundColor);
		ColorPreferencesItem("Resistor outline",    DPI(200), "##ResistorOutline",   "partResistorColor",       DPI(150), &colorScheme.partResistorColor,
		    nullptr, nullptr, &colorScheme.partResistorThickness, "partResistorThickness");
		ColorPreferencesItem("Resistor fill",       DPI(200), "##ResistorFill",     "partResistorFillColor",   DPI(150), &colorScheme.partResistorFillColor);
		ColorPreferencesItem("Capacitor outline",   DPI(200), "##CapacitorOutline", "partCapacitorColor",      DPI(150), &colorScheme.partCapacitorColor,
		    nullptr, nullptr, &colorScheme.partCapacitorThickness, "partCapacitorThickness");
		ColorPreferencesItem("Capacitor fill",      DPI(200), "##CapacitorFill",    "partCapacitorFillColor",  DPI(150), &colorScheme.partCapacitorFillColor);
		ColorPreferencesItem("Inductor outline",    DPI(200), "##InductorOutline",  "partInductorColor",       DPI(150), &colorScheme.partInductorColor);
		ColorPreferencesItem("Inductor fill",       DPI(200), "##InductorFill",     "partInductorFillColor",   DPI(150), &colorScheme.partInductorFillColor);
		ColorPreferencesItem("RF inductor outline", DPI(200), "##RFInductorOutline", "partRFInductorColor", DPI(150), &colorScheme.partRFInductorColor);
		ColorPreferencesItem("RF inductor fill",    DPI(200), "##RFInductorFill",    "partRFInductorFillColor", DPI(150), &colorScheme.partRFInductorFillColor);
		ColorPreferencesItem("Ferrite bead outline", DPI(200), "##FerriteBeadOutline", "partFerriteBeadColor", DPI(150), &colorScheme.partFerriteBeadColor);
		ColorPreferencesItem("Ferrite bead fill",    DPI(200), "##FerriteBeadFill", "partFerriteBeadFillColor", DPI(150), &colorScheme.partFerriteBeadFillColor);
		ColorPreferencesItem("IC outline",          DPI(200), "##ICOutline",        "partICColor",             DPI(150), &colorScheme.partICColor);
		ColorPreferencesItem("IC fill",             DPI(200), "##ICFill",           "partICFillColor",         DPI(150), &colorScheme.partICFillColor);
		ColorPreferencesItem("Connector outline",   DPI(200), "##ConnectorOutline", "partConnectorColor",      DPI(150), &colorScheme.partConnectorColor);
		ColorPreferencesItem("Connector fill",      DPI(200), "##ConnectorFill",    "partConnectorFillColor",  DPI(150), &colorScheme.partConnectorFillColor);
		ColorPreferencesItem("EMI/RF filter outline",DPI(200), "##EMIFilterOutline", "partEMIFilterColor",      DPI(150), &colorScheme.partEMIFilterColor);
		ColorPreferencesItem("EMI/RF filter fill",  DPI(200), "##EMIFilterFill",    "partEMIFilterFillColor",  DPI(150), &colorScheme.partEMIFilterFillColor);
		ColorPreferencesItem("Fuse outline",        DPI(200), "##FuseOutline",      "partFuseColor",           DPI(150), &colorScheme.partFuseColor);
		ColorPreferencesItem("Fuse fill",           DPI(200), "##FuseFill",         "partFuseFillColor",       DPI(150), &colorScheme.partFuseFillColor);
		ColorPreferencesItem("Crystal outline",     DPI(200), "##CrystalOutline",   "partCrystalColor",        DPI(150), &colorScheme.partCrystalColor);
		ColorPreferencesItem("Crystal fill",        DPI(200), "##CrystalFill",      "partCrystalFillColor",    DPI(150), &colorScheme.partCrystalFillColor);
		ColorPreferencesItem("Diode outline",       DPI(200), "##DiodeOutline",     "partDiodeColor",          DPI(150), &colorScheme.partDiodeColor);
		ColorPreferencesItem("Diode fill",          DPI(200), "##DiodeFill",        "partDiodeFillColor",      DPI(150), &colorScheme.partDiodeFillColor);
		ColorPreferencesItem("Transistor outline",  DPI(200), "##TransistorOutline","partTransistorColor",     DPI(150), &colorScheme.partTransistorColor);
		ColorPreferencesItem("Transistor fill",     DPI(200), "##TransistorFill",   "partTransistorFillColor", DPI(150), &colorScheme.partTransistorFillColor);
		ColorPreferencesItem("Empty outline",       DPI(200), "##EmptyOutline",     "partEmptyColor",          DPI(150), &colorScheme.partEmptyColor,
		    nullptr, nullptr, &colorScheme.partEmptyThickness, "partEmptyThickness");
		ColorPreferencesItem("Empty fill",          DPI(200), "##EmptyFill",        "partEmptyFillColor",      DPI(150), &colorScheme.partEmptyFillColor);

		ImGui::Dummy(ImVec2(1, DPI(10)));
		ImGui::Text("Pins");
		ImGui::Separator();
		ColorPreferencesItem("Default", DPI(200), "##PinDefault", "pinDefaultColor", DPI(150), &colorScheme.pinDefaultColor);
		ColorPreferencesItem(
		    "Default text", DPI(200), "##PinDefaultText", "pinDefaultTextColor", DPI(150), &colorScheme.pinDefaultTextColor, &colorScheme.pinDefaultTextSize, "pinDefaultTextSize");
		ColorPreferencesItem(
		    "Text background", DPI(200), "##PinTextBackground", "pinTextBackgroundColor", DPI(150), &colorScheme.pinTextBackgroundColor);
		ColorPreferencesItem("Ground", DPI(200), "##PinGround", "pinGroundColor", DPI(150), &colorScheme.pinGroundColor);
		ColorPreferencesItem("Ground fill", DPI(200), "##PinGroundFill", "pinGroundFillColor", DPI(150), &colorScheme.pinGroundFillColor);
		ColorPreferencesItem("Power", DPI(200), "##PinPower", "pinPowerColor", DPI(150), &colorScheme.pinPowerColor);
		ColorPreferencesItem("Power fill", DPI(200), "##PinPowerFill", "pinPowerFillColor", DPI(150), &colorScheme.pinPowerFillColor);
		ColorPreferencesItem("Resistor",       DPI(200), "##PinResistor",       "pinResistorColor",       DPI(150), &colorScheme.pinResistorColor);
		ColorPreferencesItem("Resistor fill",  DPI(200), "##PinResistorFill",   "pinResistorFillColor",   DPI(150), &colorScheme.pinResistorFillColor);
		ColorPreferencesItem("Capacitor",      DPI(200), "##PinCapacitor",      "pinCapacitorColor",      DPI(150), &colorScheme.pinCapacitorColor);
		ColorPreferencesItem("Capacitor fill", DPI(200), "##PinCapacitorFill",  "pinCapacitorFillColor",  DPI(150), &colorScheme.pinCapacitorFillColor);
		ColorPreferencesItem("Inductor",       DPI(200), "##PinInductor",       "pinInductorColor",       DPI(150), &colorScheme.pinInductorColor);
		ColorPreferencesItem("Inductor fill",  DPI(200), "##PinInductorFill",   "pinInductorFillColor",   DPI(150), &colorScheme.pinInductorFillColor);
		ColorPreferencesItem("RF inductor",    DPI(200), "##PinRFInductor",    "pinRFInductorColor",    DPI(150), &colorScheme.pinRFInductorColor);
		ColorPreferencesItem("RF inductor fill", DPI(200), "##PinRFInductorFill", "pinRFInductorFillColor", DPI(150), &colorScheme.pinRFInductorFillColor);
		ColorPreferencesItem("Ferrite bead", DPI(200), "##PinFerriteBead", "pinFerriteBeadColor", DPI(150), &colorScheme.pinFerriteBeadColor);
		ColorPreferencesItem("Ferrite bead fill", DPI(200), "##PinFerriteBeadFill", "pinFerriteBeadFillColor", DPI(150), &colorScheme.pinFerriteBeadFillColor);
		ColorPreferencesItem("IC",             DPI(200), "##PinIC",             "pinICColor",             DPI(150), &colorScheme.pinICColor);
		ColorPreferencesItem("IC fill",        DPI(200), "##PinICFill",         "pinICFillColor",         DPI(150), &colorScheme.pinICFillColor);
		ColorPreferencesItem("Connector",      DPI(200), "##PinConnector",      "pinConnectorColor",      DPI(150), &colorScheme.pinConnectorColor);
		ColorPreferencesItem("Connector fill", DPI(200), "##PinConnectorFill",  "pinConnectorFillColor",  DPI(150), &colorScheme.pinConnectorFillColor);
		ColorPreferencesItem("Fuse",           DPI(200), "##PinFuse",           "pinFuseColor",           DPI(150), &colorScheme.pinFuseColor);
		ColorPreferencesItem("Fuse fill",      DPI(200), "##PinFuseFill",       "pinFuseFillColor",       DPI(150), &colorScheme.pinFuseFillColor);
		ColorPreferencesItem("Crystal",        DPI(200), "##PinCrystal",        "pinCrystalColor",        DPI(150), &colorScheme.pinCrystalColor);
		ColorPreferencesItem("Crystal fill",   DPI(200), "##PinCrystalFill",    "pinCrystalFillColor",    DPI(150), &colorScheme.pinCrystalFillColor);
		ColorPreferencesItem("Diode",          DPI(200), "##PinDiode",          "pinDiodeColor",          DPI(150), &colorScheme.pinDiodeColor);
		ColorPreferencesItem("Diode fill",     DPI(200), "##PinDiodeFill",      "pinDiodeFillColor",      DPI(150), &colorScheme.pinDiodeFillColor);
		ColorPreferencesItem("Transistor",     DPI(200), "##PinTransistor",     "pinTransistorColor",     DPI(150), &colorScheme.pinTransistorColor);
		ColorPreferencesItem("Transistor fill",DPI(200), "##PinTransistorFill", "pinTransistorFillColor", DPI(150), &colorScheme.pinTransistorFillColor);
		ColorPreferencesItem("NC", DPI(200), "##PinNC", "pinNotConnectedColor", DPI(150), &colorScheme.pinNotConnectedColor);
		ColorPreferencesItem("Test pad", DPI(200), "##PinTP", "pinTestPadColor", DPI(150), &colorScheme.pinTestPadColor);
		ColorPreferencesItem("Test pad fill", DPI(200), "##PinTPF", "pinTestPadFillColor", DPI(150), &colorScheme.pinTestPadFillColor);
		ColorPreferencesItem("A1/1 Pad", DPI(200), "##PinA1", "pinA1PadColor", DPI(150), &colorScheme.pinA1PadColor);

		ColorPreferencesItem("Selected", DPI(200), "##PinSelectedColor", "pinSelectedColor", DPI(150), &colorScheme.pinSelectedColor);
		ColorPreferencesItem(
		    "Selected fill", DPI(200), "##PinSelectedFillColor", "pinSelectedFillColor", DPI(150), &colorScheme.pinSelectedFillColor);
		ColorPreferencesItem(
		    "Selected text", DPI(200), "##PinSelectedTextColor", "pinSelectedTextColor", DPI(150), &colorScheme.pinSelectedTextColor, &colorScheme.pinSelectedTextSize, "pinSelectedTextSize");

		ColorPreferencesItem("Same Net", DPI(200), "##PinSameNetColor", "pinSameNetColor", DPI(150), &colorScheme.pinSameNetColor);
		ColorPreferencesItem(
		    "SameNet fill", DPI(200), "##PinSameNetFillColor", "pinSameNetFillColor", DPI(150), &colorScheme.pinSameNetFillColor);
		ColorPreferencesItem(
		    "SameNet text", DPI(200), "##PinSameNetTextColor", "pinSameNetTextColor", DPI(150), &colorScheme.pinSameNetTextColor, &colorScheme.pinSameNetTextSize, "pinSameNetTextSize");

		ColorPreferencesItem("Halo", DPI(200), "##PinHalo", "pinHaloColor", DPI(150), &colorScheme.pinHaloColor);
		ColorPreferencesItem("Net web strands", DPI(200), "##NetWebStrands", "pinNetWebColor", DPI(150), &colorScheme.pinNetWebColor);
		ColorPreferencesItem(
		    "Net web (otherside)", DPI(200), "##NetWebOSStrands", "pinNetWebOSColor", DPI(150), &colorScheme.pinNetWebOSColor);

		ImGui::Dummy(ImVec2(1, DPI(10)));
		ImGui::Text("Annotations");
		ImGui::Separator();
		ColorPreferencesItem("Box", DPI(200), "##AnnBox", "annotationBoxColor", DPI(150), &colorScheme.annotationBoxColor);
		ColorPreferencesItem("Stalk", DPI(200), "##AnnStalk", "annotationStalkColor", DPI(150), &colorScheme.annotationStalkColor);
		ColorPreferencesItem(
		    "Popup text", DPI(200), "##AnnPopupText", "annotationPopupTextColor", DPI(150), &colorScheme.annotationPopupTextColor, &colorScheme.annotationPopupTextSize, "annotationPopupTextSize");
		ColorPreferencesItem("Popup background",
		                     DPI(200),
		                     "##AnnPopupBackground",
		                     "annotationPopupBackgroundColor",
		                     DPI(150),
		                     &colorScheme.annotationPopupBackgroundColor);

		ImGui::Dummy(ImVec2(1, DPI(10)));
		ImGui::Text("Masks");
		ImGui::Separator();
		ColorPreferencesItem("Pins", DPI(200), "##MaskPins", "selectedMaskPins", DPI(150), &colorScheme.selectedMaskPins);
		ColorPreferencesItem("Parts", DPI(200), "##MaskParts", "selectedMaskParts", DPI(150), &colorScheme.selectedMaskParts);
		ColorPreferencesItem("Outline", DPI(200), "##MaskOutline", "selectedMaskOutline", DPI(150), &colorScheme.selectedMaskOutline);
		ColorPreferencesItem("Boost (Pins)", DPI(200), "##BoostPins", "orMaskPins", DPI(150), &colorScheme.orMaskPins);
		ColorPreferencesItem("Boost (Parts)", DPI(200), "##BoostParts", "orMaskParts", DPI(150), &colorScheme.orMaskParts);
		ColorPreferencesItem("Boost (Outline)", DPI(200), "##BoostOutline", "orMaskOutline", DPI(150), &colorScheme.orMaskOutline);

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
