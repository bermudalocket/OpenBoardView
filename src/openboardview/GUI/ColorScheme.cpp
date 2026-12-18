#include "ColorScheme.h"

#include <cstdint>

#include "imgui/imgui.h"

bool ColorScheme::GetPartColors(EComponentType type, uint32_t &outline, uint32_t &fill, float &thickness) const {
	thickness = partOutlineThickness;
	if (IsFilterType(type)) {
		outline = partEMIFilterColor;
		fill = partEMIFilterFillColor;
		return true;
	}
	if (IsDiodeType(type)) {
		outline = partDiodeColor;
		fill = partDiodeFillColor;
		return true;
	}
	switch (type) {
		case kComponentTypeResistor:   outline = partResistorColor;   fill = partResistorFillColor;   thickness = partResistorThickness;  return true;
		case kComponentTypeCapacitor:  outline = partCapacitorColor;  fill = partCapacitorFillColor;  thickness = partCapacitorThickness; return true;
		case kComponentTypeInductor:   outline = partInductorColor;   fill = partInductorFillColor;   return true;
		case kComponentTypeRFInductor: outline = partRFInductorColor; fill = partRFInductorFillColor; return true;
		case kComponentTypeFerriteBead: outline = partFerriteBeadColor; fill = partFerriteBeadFillColor; return true;
		case kComponentTypeIC:         outline = partICColor;         fill = partICFillColor;         return true;
		case kComponentTypeConnector:  outline = partConnectorColor;  fill = partConnectorFillColor;  return true;
		case kComponentTypeFuse:       outline = partFuseColor;       fill = partFuseFillColor;       return true;
		case kComponentTypeCrystal:    outline = partCrystalColor;    fill = partCrystalFillColor;    return true;
		case kComponentTypeTransistor: outline = partTransistorColor; fill = partTransistorFillColor; return true;
		default: return false;
	}
}

bool ColorScheme::GetPinColors(EComponentType type, uint32_t cmask, uint32_t omask, uint32_t &color, uint32_t &fill) const {
	uint32_t c, f;
	if (IsDiodeType(type)) {
		c = pinDiodeColor;
		f = pinDiodeFillColor;
	} else {
		switch (type) {
			case kComponentTypeResistor:   c = pinResistorColor;   f = pinResistorFillColor;   break;
			case kComponentTypeCapacitor:  c = pinCapacitorColor;  f = pinCapacitorFillColor;  break;
			case kComponentTypeInductor:   c = pinInductorColor;   f = pinInductorFillColor;   break;
			case kComponentTypeRFInductor: c = pinRFInductorColor; f = pinRFInductorFillColor; break;
			case kComponentTypeFerriteBead: c = pinFerriteBeadColor; f = pinFerriteBeadFillColor; break;
			case kComponentTypeIC:         c = pinICColor;         f = pinICFillColor;         break;
			case kComponentTypeConnector:  c = pinConnectorColor;  f = pinConnectorFillColor;  break;
			case kComponentTypeFuse:       c = pinFuseColor;       f = pinFuseFillColor;       break;
			case kComponentTypeCrystal:    c = pinCrystalColor;    f = pinCrystalFillColor;    break;
			case kComponentTypeTransistor: c = pinTransistorColor; f = pinTransistorFillColor; break;
			default: return false;
		}
	}
	color = (c & cmask) | omask;
	fill  = f;
	return true;
}

uint32_t ColorScheme::byte4swap(uint32_t x) {
	/*
	 * used to convert RGBA -> ABGR etc
	 */
	return (((x & 0x000000ff) << 24) | ((x & 0x0000ff00) << 8) | ((x & 0x00ff0000) >> 8) | ((x & 0xff000000) >> 24));
}

void ColorScheme::ThemeSetStyle(const char *name) {
	ImGuiStyle &style = ImGui::GetStyle();

	// non color-related settings
	style.WindowBorderSize = 0.0f;

	if (strcmp(name, "dark") == 0) {
		style.Colors[ImGuiCol_Text]          = ImVec4(0.90f, 0.90f, 0.90f, 1.00f);
		style.Colors[ImGuiCol_TextDisabled]  = ImVec4(0.60f, 0.60f, 0.60f, 1.00f);
		style.Colors[ImGuiCol_WindowBg]      = ImVec4(0.00f, 0.00f, 0.00f, 0.70f);
		style.Colors[ImGuiCol_ChildBg]       = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
		style.Colors[ImGuiCol_PopupBg]       = ImVec4(0.05f, 0.05f, 0.10f, 0.90f);
		style.Colors[ImGuiCol_Border]        = ImVec4(0.70f, 0.70f, 0.70f, 0.65f);
		style.Colors[ImGuiCol_BorderShadow]  = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
		style.Colors[ImGuiCol_FrameBg] =
		    ImVec4(0.30f, 0.30f, 0.30f, 1.0f); // Background of checkbox, radio button, plot, slider, text input
		style.Colors[ImGuiCol_FrameBgHovered]       = ImVec4(0.90f, 0.80f, 0.80f, 0.40f);
		style.Colors[ImGuiCol_FrameBgActive]        = ImVec4(0.90f, 0.65f, 0.65f, 0.45f);
		style.Colors[ImGuiCol_TitleBg]              = ImVec4(0.27f, 0.27f, 0.54f, 0.83f);
		style.Colors[ImGuiCol_TitleBgCollapsed]     = ImVec4(0.40f, 0.40f, 0.80f, 0.20f);
		style.Colors[ImGuiCol_TitleBgActive]        = ImVec4(0.32f, 0.32f, 0.63f, 0.87f);
		style.Colors[ImGuiCol_MenuBarBg]            = ImVec4(0.40f, 0.40f, 0.55f, 0.80f);
		style.Colors[ImGuiCol_ScrollbarBg]          = ImVec4(0.20f, 0.25f, 0.30f, 0.60f);
		style.Colors[ImGuiCol_ScrollbarGrab]        = ImVec4(0.40f, 0.40f, 0.80f, 0.30f);
		style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.40f, 0.40f, 0.80f, 0.40f);
		style.Colors[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.80f, 0.50f, 0.50f, 0.40f);
		style.Colors[ImGuiCol_CheckMark]            = ImVec4(0.90f, 0.90f, 0.90f, 0.50f);
		style.Colors[ImGuiCol_SliderGrab]           = ImVec4(1.00f, 1.00f, 1.00f, 0.30f);
		style.Colors[ImGuiCol_SliderGrabActive]     = ImVec4(0.80f, 0.50f, 0.50f, 1.00f);
		style.Colors[ImGuiCol_Button]               = ImVec4(0.67f, 0.40f, 0.40f, 0.60f);
		style.Colors[ImGuiCol_ButtonHovered]        = ImVec4(0.67f, 0.40f, 0.40f, 1.00f);
		style.Colors[ImGuiCol_ButtonActive]         = ImVec4(0.80f, 0.50f, 0.50f, 1.00f);
		style.Colors[ImGuiCol_Header]               = ImVec4(0.40f, 0.40f, 0.90f, 0.45f);
		style.Colors[ImGuiCol_HeaderHovered]        = ImVec4(0.45f, 0.45f, 0.90f, 0.80f);
		style.Colors[ImGuiCol_HeaderActive]         = ImVec4(0.53f, 0.53f, 0.87f, 0.80f);
		style.Colors[ImGuiCol_Separator]            = ImVec4(0.50f, 0.50f, 0.50f, 1.00f);
		style.Colors[ImGuiCol_SeparatorHovered]     = ImVec4(0.70f, 0.60f, 0.60f, 1.00f);
		style.Colors[ImGuiCol_SeparatorActive]      = ImVec4(0.90f, 0.70f, 0.70f, 1.00f);
		style.Colors[ImGuiCol_ResizeGrip]           = ImVec4(1.00f, 1.00f, 1.00f, 0.30f);
		style.Colors[ImGuiCol_ResizeGripHovered]    = ImVec4(1.00f, 1.00f, 1.00f, 0.60f);
		style.Colors[ImGuiCol_ResizeGripActive]     = ImVec4(1.00f, 1.00f, 1.00f, 0.90f);
		style.Colors[ImGuiCol_PlotLines]            = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);
		style.Colors[ImGuiCol_PlotLinesHovered]     = ImVec4(0.90f, 0.70f, 0.00f, 1.00f);
		style.Colors[ImGuiCol_PlotHistogram]        = ImVec4(0.90f, 0.70f, 0.00f, 1.00f);
		style.Colors[ImGuiCol_PlotHistogramHovered] = ImVec4(1.00f, 0.60f, 0.00f, 1.00f);
		style.Colors[ImGuiCol_TextSelectedBg]       = ImVec4(0.00f, 0.00f, 1.00f, 0.35f);
		style.Colors[ImGuiCol_ModalWindowDimBg]     = ImVec4(0.20f, 0.20f, 0.20f, 0.35f);
		style.Colors[ImGuiCol_TableRowBg]           = ImVec4(0.05f, 0.05f, 0.10f, 0.90f);
		style.Colors[ImGuiCol_TableRowBgAlt]        = ImVec4(0.10f, 0.10f, 0.20f, 0.90f);
		style.Colors[ImGuiCol_InputTextCursor]      = ImVec4(0.90f, 0.90f, 0.90f, 1.00f);

		this->backgroundColor          = byte4swap(0x000000ff);
		this->boardFillColor           = byte4swap(0x2a2a2aff);
		this->boardOutlineColor        = byte4swap(0xcc2222ff);
		this->partHullColor            = byte4swap(0x80808080);
		this->partOutlineColor         = byte4swap(0x999999ff);
		this->partFillColor            = byte4swap(0x111111ff);
		this->partTextColor            = byte4swap(0x80808080);
		this->partHighlightedColor     = byte4swap(0xffffffff);
		this->partHighlightedFillColor = byte4swap(0x333333ff);
		this->partHighlightedTextColor            = byte4swap(0x000000ff);
		this->partHighlightedTextBackgroundColor  = byte4swap(0xcccc22ff);
		this->pinDefaultColor          = byte4swap(0x4040ffff);
		this->pinDefaultTextColor      = byte4swap(0xccccccff);
		this->pinTextBackgroundColor   = byte4swap(0xffffff80);
		this->pinGroundColor           = byte4swap(0x0300C3ff);
		this->pinGroundFillColor       = byte4swap(0x0300C344);
		this->pinPowerColor            = byte4swap(0xff4400ff);
		this->pinPowerFillColor        = byte4swap(0xff440044);
		this->pinResistorColor         = byte4swap(0xff9922ff);
		this->pinResistorFillColor     = byte4swap(0xff992244);
		this->pinCapacitorColor        = byte4swap(0x4488ffff);
		this->pinCapacitorFillColor    = byte4swap(0x4488ff44);
		this->pinInductorColor         = byte4swap(0x44ccbbff);
		this->pinInductorFillColor     = byte4swap(0x44ccbb44);
		this->pinRFInductorColor       = byte4swap(0x4169E1ff);
		this->pinRFInductorFillColor   = byte4swap(0x4169E144);
		this->pinFerriteBeadColor      = byte4swap(0xD2691Eff);
		this->pinFerriteBeadFillColor  = byte4swap(0xD2691E44);
		this->pinICColor               = byte4swap(0xbb66ffff);
		this->pinICFillColor           = byte4swap(0xbb66ff44);
		this->pinConnectorColor        = byte4swap(0x44ee44ff);
		this->pinConnectorFillColor    = byte4swap(0x44ee4444);
		this->pinFuseColor             = byte4swap(0xff4422ff);
		this->pinFuseFillColor         = byte4swap(0xff442244);
		this->pinCrystalColor          = byte4swap(0x22ddffff);
		this->pinCrystalFillColor      = byte4swap(0x22ddff44);
		this->pinDiodeColor            = byte4swap(0xffdd00ff);
		this->pinDiodeFillColor        = byte4swap(0xffdd0044);
		this->pinTransistorColor       = byte4swap(0xdd55ddff);
		this->pinTransistorFillColor   = byte4swap(0xdd55dd44);
		this->pinNotConnectedColor     = byte4swap(0xaaaaaaff);
		this->pinTestPadColor          = byte4swap(0xff6600ff);
		this->pinTestPadFillColor      = byte4swap(0xff660055);
		this->pinA1PadColor            = byte4swap(0xdd0000ff);

		this->pinSelectedColor     = byte4swap(0x00ff00ff);
		this->pinSelectedFillColor = byte4swap(0x8888ffff);
		this->pinSelectedTextColor = byte4swap(0xffffffff);

		this->pinSameNetColor     = byte4swap(0x0000ffff);
		this->pinSameNetFillColor = byte4swap(0x9999ffff);
		this->pinSameNetTextColor = byte4swap(0x111111ff);

		this->pinHaloColor     = byte4swap(0xffffff88);
		this->pinNetWebColor   = byte4swap(0xff888888);
		this->pinNetWebOSColor = byte4swap(0x8888ff88);

		this->pinVoltageMismatchColor     = byte4swap(0xff4400ff);
		this->pinVoltageMismatchFillColor = byte4swap(0xff2200cc);

		this->annotationPartAliasColor       = byte4swap(0xffff00ff);
		this->annotationBoxColor             = byte4swap(0xcccc88ff);
		this->annotationStalkColor           = byte4swap(0xaaaaaaff);
		this->annotationPopupBackgroundColor = byte4swap(0x888888ff);
		this->annotationPopupTextColor       = byte4swap(0xffffffff);

		this->selectedMaskPins    = byte4swap(0xffffffff);
		this->selectedMaskParts   = byte4swap(0xffffffff);
		this->selectedMaskOutline = byte4swap(0xffffffff);

		this->orMaskPins    = byte4swap(0x0);
		this->orMaskParts   = byte4swap(0x0);
		this->orMaskOutline = byte4swap(0x0);

		this->partResistorColor       = byte4swap(0xFF9922ff);
		this->partResistorFillColor   = byte4swap(0x111111ff);
		this->partCapacitorColor      = byte4swap(0x4488ffff);
		this->partCapacitorFillColor  = byte4swap(0x111111ff);
		this->partInductorColor       = byte4swap(0x44ccbbff);
		this->partInductorFillColor   = byte4swap(0x111111ff);
		this->partRFInductorColor     = byte4swap(0x4169E1ff);
		this->partRFInductorFillColor = byte4swap(0x111111ff);
		this->partFerriteBeadColor     = byte4swap(0xD2691Eff);
		this->partFerriteBeadFillColor = byte4swap(0x111111ff);
		this->partICColor             = byte4swap(0xbb66ffff);
		this->partICFillColor         = byte4swap(0x111111ff);
		this->partConnectorColor      = byte4swap(0x44ee44ff);
		this->partConnectorFillColor  = byte4swap(0x111111ff);
		this->partEMIFilterColor      = byte4swap(0x44ffccff);
		this->partEMIFilterFillColor  = byte4swap(0x111111ff);
		this->partFuseColor           = byte4swap(0xff4422ff);
		this->partFuseFillColor       = byte4swap(0x111111ff);
		this->partCrystalColor        = byte4swap(0x22ddffff);
		this->partCrystalFillColor    = byte4swap(0x111111ff);
		this->partDiodeColor          = byte4swap(0xffdd00ff);
		this->partDiodeFillColor      = byte4swap(0x111111ff);
		this->partTransistorColor     = byte4swap(0xdd55ddff);
		this->partTransistorFillColor = byte4swap(0x111111ff);
		this->partEmptyColor          = byte4swap(0x555555ff);
		this->partEmptyFillColor      = byte4swap(0x00000022);

	} else {
		// light theme default
		style.Colors[ImGuiCol_Text]                 = ImVec4(0.00f, 0.00f, 0.00f, 1.00f);
		style.Colors[ImGuiCol_TextDisabled]         = ImVec4(0.60f, 0.60f, 0.60f, 1.00f);
		style.Colors[ImGuiCol_PopupBg]              = ImVec4(0.94f, 0.94f, 0.94f, 1.00f);
		style.Colors[ImGuiCol_WindowBg]             = ImVec4(0.94f, 0.94f, 0.94f, 1.00f);
		style.Colors[ImGuiCol_ChildBg]              = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
		style.Colors[ImGuiCol_Border]               = ImVec4(0.00f, 0.00f, 0.00f, 0.39f);
		style.Colors[ImGuiCol_BorderShadow]         = ImVec4(1.00f, 1.00f, 1.00f, 0.10f);
		style.Colors[ImGuiCol_FrameBg]              = ImVec4(1.00f, 1.00f, 1.00f, 1.00f);
		style.Colors[ImGuiCol_FrameBgHovered]       = ImVec4(0.26f, 0.59f, 0.98f, 0.40f);
		style.Colors[ImGuiCol_FrameBgActive]        = ImVec4(0.26f, 0.59f, 0.98f, 0.67f);
		style.Colors[ImGuiCol_TitleBg]              = ImVec4(0.96f, 0.96f, 0.96f, 1.00f);
		style.Colors[ImGuiCol_TitleBgCollapsed]     = ImVec4(1.00f, 1.00f, 1.00f, 0.51f);
		style.Colors[ImGuiCol_TitleBgActive]        = ImVec4(0.82f, 0.82f, 0.82f, 1.00f);
		style.Colors[ImGuiCol_MenuBarBg]            = ImVec4(0.82f, 0.82f, 0.82f, 1.00f);
		style.Colors[ImGuiCol_ScrollbarBg]          = ImVec4(0.98f, 0.98f, 0.98f, 0.53f);
		style.Colors[ImGuiCol_ScrollbarGrab]        = ImVec4(0.69f, 0.69f, 0.69f, 0.80f);
		style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.49f, 0.49f, 0.49f, 0.80f);
		style.Colors[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.49f, 0.49f, 0.49f, 1.00f);
		style.Colors[ImGuiCol_CheckMark]            = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
		style.Colors[ImGuiCol_SliderGrab]           = ImVec4(0.26f, 0.59f, 0.98f, 0.78f);
		style.Colors[ImGuiCol_SliderGrabActive]     = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
		style.Colors[ImGuiCol_Button]               = ImVec4(0.26f, 0.59f, 0.98f, 0.40f);
		style.Colors[ImGuiCol_ButtonHovered]        = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
		style.Colors[ImGuiCol_ButtonActive]         = ImVec4(0.06f, 0.53f, 0.98f, 1.00f);
		style.Colors[ImGuiCol_Header]               = ImVec4(0.26f, 0.59f, 0.98f, 0.31f);
		style.Colors[ImGuiCol_HeaderHovered]        = ImVec4(0.26f, 0.59f, 0.98f, 0.80f);
		style.Colors[ImGuiCol_HeaderActive]         = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
		style.Colors[ImGuiCol_Separator]            = ImVec4(0.39f, 0.39f, 0.39f, 1.00f);
		style.Colors[ImGuiCol_SeparatorHovered]     = ImVec4(0.26f, 0.59f, 0.98f, 0.78f);
		style.Colors[ImGuiCol_SeparatorActive]      = ImVec4(0.26f, 0.59f, 0.98f, 1.00f);
		style.Colors[ImGuiCol_ResizeGrip]           = ImVec4(1.00f, 1.00f, 1.00f, 0.00f);
		style.Colors[ImGuiCol_ResizeGripHovered]    = ImVec4(0.26f, 0.59f, 0.98f, 0.67f);
		style.Colors[ImGuiCol_ResizeGripActive]     = ImVec4(0.26f, 0.59f, 0.98f, 0.95f);
		style.Colors[ImGuiCol_PlotLines]            = ImVec4(0.39f, 0.39f, 0.39f, 1.00f);
		style.Colors[ImGuiCol_PlotLinesHovered]     = ImVec4(1.00f, 0.43f, 0.35f, 1.00f);
		style.Colors[ImGuiCol_PlotHistogram]        = ImVec4(0.90f, 0.70f, 0.00f, 1.00f);
		style.Colors[ImGuiCol_PlotHistogramHovered] = ImVec4(1.00f, 0.60f, 0.00f, 1.00f);
		style.Colors[ImGuiCol_TextSelectedBg]       = ImVec4(0.26f, 0.59f, 0.98f, 0.35f);
		style.Colors[ImGuiCol_ModalWindowDimBg]     = ImVec4(0.20f, 0.20f, 0.20f, 0.35f);
		style.Colors[ImGuiCol_TableRowBg]           = ImVec4(0.94f, 0.94f, 0.94f, 1.00f);
		style.Colors[ImGuiCol_TableRowBgAlt]        = ImVec4(0.82f, 0.82f, 0.82f, 1.00f);
		style.Colors[ImGuiCol_InputTextCursor]      = ImVec4(0.00f, 0.00f, 0.00f, 1.00f);

		this->backgroundColor          = byte4swap(0xffffffff);
		this->boardFillColor           = byte4swap(0xddddddff);
		this->partHullColor            = byte4swap(0x80808080);
		this->partOutlineColor         = byte4swap(0x444444ff);
		this->partFillColor            = byte4swap(0xffffff77);
		this->partTextColor            = byte4swap(0x80808080);
		this->partHighlightedColor     = byte4swap(0xff0000ff);
		this->partHighlightedFillColor = byte4swap(0xf0f0f0ff);
		this->partHighlightedTextColor            = byte4swap(0xff3030ff);
		this->partHighlightedTextBackgroundColor  = byte4swap(0xffff00ff);
		this->boardOutlineColor        = byte4swap(0x444444ff);

		this->partResistorColor       = byte4swap(0xCC7700ff);
		this->partResistorFillColor   = byte4swap(0xffffff77);
		this->partCapacitorColor      = byte4swap(0x224499ff);
		this->partCapacitorFillColor  = byte4swap(0xffffff77);
		this->partInductorColor       = byte4swap(0x009988ff);
		this->partInductorFillColor   = byte4swap(0xffffff77);
		this->partRFInductorColor     = byte4swap(0x4169E1ff);
		this->partRFInductorFillColor = byte4swap(0xffffff77);
		this->partFerriteBeadColor     = byte4swap(0xD2691Eff);
		this->partFerriteBeadFillColor = byte4swap(0xffffff77);
		this->partICColor             = byte4swap(0x7700ccff);
		this->partICFillColor         = byte4swap(0xffffff77);
		this->partConnectorColor      = byte4swap(0x007700ff);
		this->partConnectorFillColor  = byte4swap(0xffffff77);
		this->partEMIFilterColor      = byte4swap(0x00cc99ff);
		this->partEMIFilterFillColor  = byte4swap(0xffffff77);
		this->partFuseColor           = byte4swap(0xcc3300ff);
		this->partFuseFillColor       = byte4swap(0xffffff77);
		this->partCrystalColor        = byte4swap(0x0099ccff);
		this->partCrystalFillColor    = byte4swap(0xffffff77);
		this->partDiodeColor          = byte4swap(0xcc8800ff);
		this->partDiodeFillColor      = byte4swap(0xffffff77);
		this->partTransistorColor     = byte4swap(0x8833ccff);
		this->partTransistorFillColor = byte4swap(0xffffff77);
		this->partEmptyColor          = byte4swap(0x888888ff);
		this->partEmptyFillColor      = byte4swap(0x88888833);

		this->pinDefaultColor          = byte4swap(0x22aa33ff);
		this->pinDefaultTextColor      = byte4swap(0x666688ff);
		this->pinTextBackgroundColor   = byte4swap(0xffffff80);
		this->pinGroundColor           = byte4swap(0x2222aaff);
		this->pinGroundFillColor       = byte4swap(0x2222aa44);
		this->pinPowerColor            = byte4swap(0xcc2200ff);
		this->pinPowerFillColor        = byte4swap(0xcc220044);
		this->pinResistorColor         = byte4swap(0xcc6600ff);
		this->pinResistorFillColor     = byte4swap(0xcc660044);
		this->pinCapacitorColor        = byte4swap(0x0055ccff);
		this->pinCapacitorFillColor    = byte4swap(0x0055cc44);
		this->pinInductorColor         = byte4swap(0x009988ff);
		this->pinInductorFillColor     = byte4swap(0x00998844);
		this->pinRFInductorColor       = byte4swap(0x4169E1ff);
		this->pinRFInductorFillColor   = byte4swap(0x4169E144);
		this->pinFerriteBeadColor      = byte4swap(0xD2691Eff);
		this->pinFerriteBeadFillColor  = byte4swap(0xD2691E44);
		this->pinICColor               = byte4swap(0x7700ccff);
		this->pinICFillColor           = byte4swap(0x7700cc44);
		this->pinConnectorColor        = byte4swap(0x007700ff);
		this->pinConnectorFillColor    = byte4swap(0x00770044);
		this->pinFuseColor             = byte4swap(0xcc3300ff);
		this->pinFuseFillColor         = byte4swap(0xcc330044);
		this->pinCrystalColor          = byte4swap(0x0099ccff);
		this->pinCrystalFillColor      = byte4swap(0x0099cc44);
		this->pinDiodeColor            = byte4swap(0xcc8800ff);
		this->pinDiodeFillColor        = byte4swap(0xcc880044);
		this->pinTransistorColor       = byte4swap(0x8833ccff);
		this->pinTransistorFillColor   = byte4swap(0x8833cc44);
		this->pinNotConnectedColor     = byte4swap(0xaaaaaaff);
		this->pinTestPadColor          = byte4swap(0xff6600ff);
		this->pinTestPadFillColor      = byte4swap(0xff660055);
		this->pinA1PadColor            = byte4swap(0xdd0000ff);

		this->pinSelectedColor     = byte4swap(0x00000000);
		this->pinSelectedFillColor = byte4swap(0x8888ffff);
		this->pinSelectedTextColor = byte4swap(0xffffffff);

		this->pinSameNetColor     = byte4swap(0x888888ff);
		this->pinSameNetFillColor = byte4swap(0x9999ffff);
		this->pinSameNetTextColor = byte4swap(0x111111ff);

		this->pinHaloColor     = byte4swap(0x22FF2288);
		this->pinNetWebColor   = byte4swap(0xff0000aa);
		this->pinNetWebOSColor = byte4swap(0x0000ff33);

		this->pinVoltageMismatchColor     = byte4swap(0xff4400ff);
		this->pinVoltageMismatchFillColor = byte4swap(0xff2200cc);

		this->annotationPartAliasColor       = byte4swap(0xffff00ff);
		this->annotationBoxColor             = byte4swap(0xff0000aa);
		this->annotationStalkColor           = byte4swap(0x000000ff);
		this->annotationPopupBackgroundColor = byte4swap(0xeeeeeeff);
		this->annotationPopupTextColor       = byte4swap(0x000000ff);

		this->selectedMaskPins    = byte4swap(0xffffffff);
		this->selectedMaskParts   = byte4swap(0xffffffff);
		this->selectedMaskOutline = byte4swap(0xffffffff);

		this->orMaskPins    = byte4swap(0x0);
		this->orMaskParts   = byte4swap(0x0);
		this->orMaskOutline = byte4swap(0x0);
	}
}

void ColorScheme::readFromConfig(Confparse &obvconfig) {
	const char *v = obvconfig.ParseStr("colorTheme", "light");
	ThemeSetStyle(v);

	/*
	 * Colours in ImGui can be represented as a 4-byte packed uint32_t as ABGR
	 * but most humans are more accustomed to RBGA, so for the sake of readability
	 * we use the human-readable version but swap the ordering around when
	 * it comes to assigning the actual colour to ImGui.
	 */

	/*
	 * XRayBlue theme
	 */

	this->backgroundColor = byte4swap(obvconfig.ParseHex("backgroundColor", byte4swap(this->backgroundColor)));
	this->boardFillColor  = byte4swap(obvconfig.ParseHex("boardFillColor", byte4swap(this->boardFillColor)));

	this->partHullColor        = byte4swap(obvconfig.ParseHex("partHullColor", byte4swap(this->partHullColor)));
	this->partOutlineColor     = byte4swap(obvconfig.ParseHex("partOutlineColor", byte4swap(this->partOutlineColor)));
	this->partFillColor        = byte4swap(obvconfig.ParseHex("partFillColor", byte4swap(this->partFillColor)));
	this->partTextColor = byte4swap(obvconfig.ParseHex("partTextColor", byte4swap(this->partTextColor)));
	this->partHighlightedColor = byte4swap(obvconfig.ParseHex("partHighlightedColor", byte4swap(this->partHighlightedColor)));
	this->partHighlightedFillColor =
	    byte4swap(obvconfig.ParseHex("partHighlightedFillColor", byte4swap(this->partHighlightedFillColor)));
	this->partHighlightedTextColor = byte4swap(obvconfig.ParseHex("partHighlightedTextColor", byte4swap(this->partHighlightedTextColor)));
	this->partHighlightedTextBackgroundColor =
	    byte4swap(obvconfig.ParseHex("partHighlightedTextBackgroundColor", byte4swap(this->partHighlightedTextBackgroundColor)));
	this->boardOutlineColor    = byte4swap(obvconfig.ParseHex("boardOutlineColor", byte4swap(this->boardOutlineColor)));

	this->partResistorColor       = byte4swap(obvconfig.ParseHex("partResistorColor",       byte4swap(this->partResistorColor)));
	this->partResistorFillColor   = byte4swap(obvconfig.ParseHex("partResistorFillColor",   byte4swap(this->partResistorFillColor)));
	this->partCapacitorColor      = byte4swap(obvconfig.ParseHex("partCapacitorColor",      byte4swap(this->partCapacitorColor)));
	this->partCapacitorFillColor  = byte4swap(obvconfig.ParseHex("partCapacitorFillColor",  byte4swap(this->partCapacitorFillColor)));
	this->partInductorColor       = byte4swap(obvconfig.ParseHex("partInductorColor",       byte4swap(this->partInductorColor)));
	this->partInductorFillColor   = byte4swap(obvconfig.ParseHex("partInductorFillColor",   byte4swap(this->partInductorFillColor)));
	this->partRFInductorColor     = byte4swap(obvconfig.ParseHex("partRFInductorColor",     byte4swap(this->partRFInductorColor)));
	this->partRFInductorFillColor = byte4swap(obvconfig.ParseHex("partRFInductorFillColor", byte4swap(this->partRFInductorFillColor)));
	this->partFerriteBeadColor     = byte4swap(obvconfig.ParseHex("partFerriteBeadColor", byte4swap(this->partFerriteBeadColor)));
	this->partFerriteBeadFillColor = byte4swap(obvconfig.ParseHex("partFerriteBeadFillColor", byte4swap(this->partFerriteBeadFillColor)));
	this->partICColor             = byte4swap(obvconfig.ParseHex("partICColor",             byte4swap(this->partICColor)));
	this->partICFillColor         = byte4swap(obvconfig.ParseHex("partICFillColor",         byte4swap(this->partICFillColor)));
	this->partConnectorColor      = byte4swap(obvconfig.ParseHex("partConnectorColor",      byte4swap(this->partConnectorColor)));
	this->partConnectorFillColor  = byte4swap(obvconfig.ParseHex("partConnectorFillColor",  byte4swap(this->partConnectorFillColor)));
	this->partEMIFilterColor      = byte4swap(obvconfig.ParseHex("partEMIFilterColor",      byte4swap(this->partEMIFilterColor)));
	this->partEMIFilterFillColor  = byte4swap(obvconfig.ParseHex("partEMIFilterFillColor",  byte4swap(this->partEMIFilterFillColor)));
	this->partFuseColor           = byte4swap(obvconfig.ParseHex("partFuseColor",           byte4swap(this->partFuseColor)));
	this->partFuseFillColor       = byte4swap(obvconfig.ParseHex("partFuseFillColor",       byte4swap(this->partFuseFillColor)));
	this->partCrystalColor        = byte4swap(obvconfig.ParseHex("partCrystalColor",        byte4swap(this->partCrystalColor)));
	this->partCrystalFillColor    = byte4swap(obvconfig.ParseHex("partCrystalFillColor",    byte4swap(this->partCrystalFillColor)));
	this->partDiodeColor          = byte4swap(obvconfig.ParseHex("partDiodeColor",          byte4swap(this->partDiodeColor)));
	this->partDiodeFillColor      = byte4swap(obvconfig.ParseHex("partDiodeFillColor",      byte4swap(this->partDiodeFillColor)));
	this->partTransistorColor     = byte4swap(obvconfig.ParseHex("partTransistorColor",     byte4swap(this->partTransistorColor)));
	this->partTransistorFillColor = byte4swap(obvconfig.ParseHex("partTransistorFillColor", byte4swap(this->partTransistorFillColor)));
	this->partEmptyColor          = byte4swap(obvconfig.ParseHex("partEmptyColor",          byte4swap(this->partEmptyColor)));
	this->partEmptyFillColor      = byte4swap(obvconfig.ParseHex("partEmptyFillColor",      byte4swap(this->partEmptyFillColor)));
	this->pinDefaultColor      = byte4swap(obvconfig.ParseHex("pinDefaultColor", byte4swap(this->pinDefaultColor)));
	this->pinDefaultTextColor  = byte4swap(obvconfig.ParseHex("pinDefaultTextColor", byte4swap(this->pinDefaultTextColor)));
	this->pinTextBackgroundColor  = byte4swap(obvconfig.ParseHex("pinTextBackgroundColor", byte4swap(this->pinTextBackgroundColor)));
	this->pinGroundColor          = byte4swap(obvconfig.ParseHex("pinGroundColor",          byte4swap(this->pinGroundColor)));
	this->pinGroundFillColor      = byte4swap(obvconfig.ParseHex("pinGroundFillColor",      byte4swap(this->pinGroundFillColor)));
	this->pinPowerColor           = byte4swap(obvconfig.ParseHex("pinPowerColor",           byte4swap(this->pinPowerColor)));
	this->pinPowerFillColor       = byte4swap(obvconfig.ParseHex("pinPowerFillColor",       byte4swap(this->pinPowerFillColor)));
	this->pinResistorColor        = byte4swap(obvconfig.ParseHex("pinResistorColor",        byte4swap(this->pinResistorColor)));
	this->pinResistorFillColor    = byte4swap(obvconfig.ParseHex("pinResistorFillColor",    byte4swap(this->pinResistorFillColor)));
	this->pinCapacitorColor       = byte4swap(obvconfig.ParseHex("pinCapacitorColor",       byte4swap(this->pinCapacitorColor)));
	this->pinCapacitorFillColor   = byte4swap(obvconfig.ParseHex("pinCapacitorFillColor",   byte4swap(this->pinCapacitorFillColor)));
	this->pinInductorColor        = byte4swap(obvconfig.ParseHex("pinInductorColor",        byte4swap(this->pinInductorColor)));
	this->pinInductorFillColor    = byte4swap(obvconfig.ParseHex("pinInductorFillColor",    byte4swap(this->pinInductorFillColor)));
	this->pinRFInductorColor      = byte4swap(obvconfig.ParseHex("pinRFInductorColor",      byte4swap(this->pinRFInductorColor)));
	this->pinRFInductorFillColor  = byte4swap(obvconfig.ParseHex("pinRFInductorFillColor",  byte4swap(this->pinRFInductorFillColor)));
	this->pinFerriteBeadColor     = byte4swap(obvconfig.ParseHex("pinFerriteBeadColor", byte4swap(this->pinFerriteBeadColor)));
	this->pinFerriteBeadFillColor = byte4swap(obvconfig.ParseHex("pinFerriteBeadFillColor", byte4swap(this->pinFerriteBeadFillColor)));
	this->pinICColor              = byte4swap(obvconfig.ParseHex("pinICColor",              byte4swap(this->pinICColor)));
	this->pinICFillColor          = byte4swap(obvconfig.ParseHex("pinICFillColor",          byte4swap(this->pinICFillColor)));
	this->pinConnectorColor       = byte4swap(obvconfig.ParseHex("pinConnectorColor",       byte4swap(this->pinConnectorColor)));
	this->pinConnectorFillColor   = byte4swap(obvconfig.ParseHex("pinConnectorFillColor",   byte4swap(this->pinConnectorFillColor)));
	this->pinFuseColor            = byte4swap(obvconfig.ParseHex("pinFuseColor",            byte4swap(this->pinFuseColor)));
	this->pinFuseFillColor        = byte4swap(obvconfig.ParseHex("pinFuseFillColor",        byte4swap(this->pinFuseFillColor)));
	this->pinCrystalColor         = byte4swap(obvconfig.ParseHex("pinCrystalColor",         byte4swap(this->pinCrystalColor)));
	this->pinCrystalFillColor     = byte4swap(obvconfig.ParseHex("pinCrystalFillColor",     byte4swap(this->pinCrystalFillColor)));
	this->pinDiodeColor           = byte4swap(obvconfig.ParseHex("pinDiodeColor",           byte4swap(this->pinDiodeColor)));
	this->pinDiodeFillColor       = byte4swap(obvconfig.ParseHex("pinDiodeFillColor",       byte4swap(this->pinDiodeFillColor)));
	this->pinTransistorColor      = byte4swap(obvconfig.ParseHex("pinTransistorColor",      byte4swap(this->pinTransistorColor)));
	this->pinTransistorFillColor  = byte4swap(obvconfig.ParseHex("pinTransistorFillColor",  byte4swap(this->pinTransistorFillColor)));
	this->pinNotConnectedColor    = byte4swap(obvconfig.ParseHex("pinNotConnectedColor",    byte4swap(this->pinNotConnectedColor)));
	this->pinTestPadColor      = byte4swap(obvconfig.ParseHex("pinTestPadColor", byte4swap(this->pinTestPadColor)));
	this->pinTestPadFillColor  = byte4swap(obvconfig.ParseHex("pinTestPadFillColor", byte4swap(this->pinTestPadFillColor)));
	this->pinA1PadColor        = byte4swap(obvconfig.ParseHex("pinA1PadColor", byte4swap(this->pinA1PadColor)));

	this->pinSelectedTextColor = byte4swap(obvconfig.ParseHex("pinSelectedTextColor", byte4swap(this->pinSelectedTextColor)));
	this->pinSelectedFillColor = byte4swap(obvconfig.ParseHex("pinSelectedFillColor", byte4swap(this->pinSelectedFillColor)));
	this->pinSelectedColor     = byte4swap(obvconfig.ParseHex("pinSelectedColor", byte4swap(this->pinSelectedColor)));

	this->pinSameNetTextColor = byte4swap(obvconfig.ParseHex("pinSameNetTextColor", byte4swap(this->pinSameNetTextColor)));
	this->pinSameNetFillColor = byte4swap(obvconfig.ParseHex("pinSameNetFillColor", byte4swap(this->pinSameNetFillColor)));
	this->pinSameNetColor     = byte4swap(obvconfig.ParseHex("pinSameNetColor", byte4swap(this->pinSameNetColor)));

	this->pinHaloColor     = byte4swap(obvconfig.ParseHex("pinHaloColor", byte4swap(this->pinHaloColor)));
	this->pinNetWebColor   = byte4swap(obvconfig.ParseHex("pinNetWebColor", byte4swap(this->pinNetWebColor)));
	this->pinNetWebOSColor = byte4swap(obvconfig.ParseHex("pinNetWebOSColor", byte4swap(this->pinNetWebOSColor)));
	this->pinVoltageMismatchColor     = byte4swap(obvconfig.ParseHex("pinVoltageMismatchColor", byte4swap(this->pinVoltageMismatchColor)));
	this->pinVoltageMismatchFillColor = byte4swap(obvconfig.ParseHex("pinVoltageMismatchFillColor", byte4swap(this->pinVoltageMismatchFillColor)));

	this->annotationPartAliasColor =
	    byte4swap(obvconfig.ParseHex("annotationPartAliasColor", byte4swap(this->annotationPartAliasColor)));
	this->annotationBoxColor   = byte4swap(obvconfig.ParseHex("annotationBoxColor", byte4swap(this->annotationBoxColor)));
	this->annotationStalkColor = byte4swap(obvconfig.ParseHex("annotationStalkColor", byte4swap(this->annotationStalkColor)));
	this->annotationPopupBackgroundColor =
	    byte4swap(obvconfig.ParseHex("annotationPopupBackgroundColor", byte4swap(this->annotationPopupBackgroundColor)));
	this->annotationPopupTextColor =
	    byte4swap(obvconfig.ParseHex("annotationPopupTextColor", byte4swap(this->annotationPopupTextColor)));

	this->selectedMaskPins    = byte4swap(obvconfig.ParseHex("selectedMaskPins", byte4swap(this->selectedMaskPins)));
	this->selectedMaskParts   = byte4swap(obvconfig.ParseHex("selectedMaskParts", byte4swap(this->selectedMaskParts)));
	this->selectedMaskOutline = byte4swap(obvconfig.ParseHex("selectedMaskOutline", byte4swap(this->selectedMaskOutline)));

	this->orMaskPins    = byte4swap(obvconfig.ParseHex("orMaskPins", byte4swap(this->orMaskPins)));
	this->orMaskParts   = byte4swap(obvconfig.ParseHex("orMaskParts", byte4swap(this->orMaskParts)));
	this->orMaskOutline = byte4swap(obvconfig.ParseHex("orMaskOutline", byte4swap(this->orMaskOutline)));

	this->partTextSize            = (float)obvconfig.ParseDouble("partTextSize", 1.0);
	this->partHighlightedTextSize = (float)obvconfig.ParseDouble("partHighlightedTextSize", 1.0);
	this->pinDefaultTextSize      = (float)obvconfig.ParseDouble("pinDefaultTextSize", 1.0);
	this->pinSelectedTextSize     = (float)obvconfig.ParseDouble("pinSelectedTextSize", 1.0);
	this->pinSameNetTextSize      = (float)obvconfig.ParseDouble("pinSameNetTextSize", 1.0);
	this->annotationPopupTextSize = (float)obvconfig.ParseDouble("annotationPopupTextSize", 1.0);

	this->boardOutlineThickness  = (float)obvconfig.ParseDouble("boardOutlineThickness", 1.0);
	this->partOutlineThickness   = (float)obvconfig.ParseDouble("partOutlineThickness", 1.0);
	this->partResistorThickness  = (float)obvconfig.ParseDouble("partResistorThickness", 1.0);
	this->partCapacitorThickness = (float)obvconfig.ParseDouble("partCapacitorThickness", 1.0);
	this->partEmptyThickness     = (float)obvconfig.ParseDouble("partEmptyThickness", 1.0);
}

void ColorScheme::writeToConfig(Confparse &obvconfig) {
	obvconfig.WriteHex("backgroundColor", byte4swap(this->backgroundColor));
	obvconfig.WriteHex("boardFillColor", byte4swap(this->boardFillColor));
	obvconfig.WriteHex("boardOutlineColor", byte4swap(this->boardOutlineColor));
	obvconfig.WriteHex("partOutlineColor", byte4swap(this->partOutlineColor));
	obvconfig.WriteHex("partHullColor", byte4swap(this->partHullColor));
	obvconfig.WriteHex("partFillColor", byte4swap(this->partFillColor));
	obvconfig.WriteHex("partTextColor", byte4swap(this->partTextColor));
	obvconfig.WriteHex("partHighlightedColor", byte4swap(this->partHighlightedColor));
	obvconfig.WriteHex("partHighlightedFillColor", byte4swap(this->partHighlightedFillColor));
	obvconfig.WriteHex("partHighlightedTextColor", byte4swap(this->partHighlightedTextColor));
	obvconfig.WriteHex("partHighlightedTextBackgroundColor", byte4swap(this->partHighlightedTextBackgroundColor));
	obvconfig.WriteHex("pinDefaultColor", byte4swap(this->pinDefaultColor));
	obvconfig.WriteHex("pinDefaultTextColor", byte4swap(this->pinDefaultTextColor));
	obvconfig.WriteHex("pinTextBackgroundColor", byte4swap(this->pinTextBackgroundColor));
	obvconfig.WriteHex("pinGroundColor",         byte4swap(this->pinGroundColor));
	obvconfig.WriteHex("pinGroundFillColor",     byte4swap(this->pinGroundFillColor));
	obvconfig.WriteHex("pinPowerColor",          byte4swap(this->pinPowerColor));
	obvconfig.WriteHex("pinPowerFillColor",      byte4swap(this->pinPowerFillColor));
	obvconfig.WriteHex("pinResistorColor",        byte4swap(this->pinResistorColor));
	obvconfig.WriteHex("pinResistorFillColor",    byte4swap(this->pinResistorFillColor));
	obvconfig.WriteHex("pinCapacitorColor",       byte4swap(this->pinCapacitorColor));
	obvconfig.WriteHex("pinCapacitorFillColor",   byte4swap(this->pinCapacitorFillColor));
	obvconfig.WriteHex("pinInductorColor",        byte4swap(this->pinInductorColor));
	obvconfig.WriteHex("pinInductorFillColor",    byte4swap(this->pinInductorFillColor));
	obvconfig.WriteHex("pinRFInductorColor",      byte4swap(this->pinRFInductorColor));
	obvconfig.WriteHex("pinRFInductorFillColor",  byte4swap(this->pinRFInductorFillColor));
	obvconfig.WriteHex("pinFerriteBeadColor", byte4swap(this->pinFerriteBeadColor));
	obvconfig.WriteHex("pinFerriteBeadFillColor", byte4swap(this->pinFerriteBeadFillColor));
	obvconfig.WriteHex("pinICColor",              byte4swap(this->pinICColor));
	obvconfig.WriteHex("pinICFillColor",          byte4swap(this->pinICFillColor));
	obvconfig.WriteHex("pinConnectorColor",       byte4swap(this->pinConnectorColor));
	obvconfig.WriteHex("pinConnectorFillColor",   byte4swap(this->pinConnectorFillColor));
	obvconfig.WriteHex("pinFuseColor",            byte4swap(this->pinFuseColor));
	obvconfig.WriteHex("pinFuseFillColor",        byte4swap(this->pinFuseFillColor));
	obvconfig.WriteHex("pinCrystalColor",         byte4swap(this->pinCrystalColor));
	obvconfig.WriteHex("pinCrystalFillColor",     byte4swap(this->pinCrystalFillColor));
	obvconfig.WriteHex("pinDiodeColor",           byte4swap(this->pinDiodeColor));
	obvconfig.WriteHex("pinDiodeFillColor",       byte4swap(this->pinDiodeFillColor));
	obvconfig.WriteHex("pinTransistorColor",      byte4swap(this->pinTransistorColor));
	obvconfig.WriteHex("pinTransistorFillColor",  byte4swap(this->pinTransistorFillColor));
	obvconfig.WriteHex("pinNotConnectedColor",    byte4swap(this->pinNotConnectedColor));
	obvconfig.WriteHex("pinTestPadColor", byte4swap(this->pinTestPadColor));
	obvconfig.WriteHex("pinTestPadFillColor", byte4swap(this->pinTestPadFillColor));
	obvconfig.WriteHex("pinA1PadColor", byte4swap(this->pinA1PadColor));
	obvconfig.WriteHex("pinSelectedColor", byte4swap(this->pinSelectedColor));
	obvconfig.WriteHex("pinSelectedTextColor", byte4swap(this->pinSelectedTextColor));
	obvconfig.WriteHex("pinSelectedFillColor", byte4swap(this->pinSelectedFillColor));
	obvconfig.WriteHex("pinSameNetColor", byte4swap(this->pinSameNetColor));
	obvconfig.WriteHex("pinSameNetTextColor", byte4swap(this->pinSameNetTextColor));
	obvconfig.WriteHex("pinSameNetFillColor", byte4swap(this->pinSameNetFillColor));
	obvconfig.WriteHex("pinHaloColor", byte4swap(this->pinHaloColor));
	obvconfig.WriteHex("pinNetWebColor", byte4swap(this->pinNetWebColor));
	obvconfig.WriteHex("pinNetWebOSColor", byte4swap(this->pinNetWebOSColor));
	obvconfig.WriteHex("pinVoltageMismatchColor", byte4swap(this->pinVoltageMismatchColor));
	obvconfig.WriteHex("pinVoltageMismatchFillColor", byte4swap(this->pinVoltageMismatchFillColor));
	obvconfig.WriteHex("annotationPartAliasColor", byte4swap(this->annotationPartAliasColor));
	obvconfig.WriteHex("annotationPopupTextColor", byte4swap(this->annotationPopupTextColor));
	obvconfig.WriteHex("annotationPopupBackgroundColor", byte4swap(this->annotationPopupBackgroundColor));
	obvconfig.WriteHex("annotationBoxColor", byte4swap(this->annotationBoxColor));
	obvconfig.WriteHex("annotationStalkColor", byte4swap(this->annotationStalkColor));
	obvconfig.WriteHex("selectedMaskOutline", byte4swap(this->selectedMaskOutline));
	obvconfig.WriteHex("selectedMaskParts", byte4swap(this->selectedMaskParts));
	obvconfig.WriteHex("selectedMaskPins", byte4swap(this->selectedMaskPins));
	obvconfig.WriteHex("orMaskPins", byte4swap(this->orMaskPins));
	obvconfig.WriteHex("orMaskParts", byte4swap(this->orMaskParts));
	obvconfig.WriteHex("orMaskOutline", byte4swap(this->orMaskOutline));

	obvconfig.WriteHex("partResistorColor",       byte4swap(this->partResistorColor));
	obvconfig.WriteHex("partResistorFillColor",   byte4swap(this->partResistorFillColor));
	obvconfig.WriteHex("partCapacitorColor",      byte4swap(this->partCapacitorColor));
	obvconfig.WriteHex("partCapacitorFillColor",  byte4swap(this->partCapacitorFillColor));
	obvconfig.WriteHex("partInductorColor",       byte4swap(this->partInductorColor));
	obvconfig.WriteHex("partInductorFillColor",   byte4swap(this->partInductorFillColor));
	obvconfig.WriteHex("partRFInductorColor",     byte4swap(this->partRFInductorColor));
	obvconfig.WriteHex("partRFInductorFillColor", byte4swap(this->partRFInductorFillColor));
	obvconfig.WriteHex("partFerriteBeadColor", byte4swap(this->partFerriteBeadColor));
	obvconfig.WriteHex("partFerriteBeadFillColor", byte4swap(this->partFerriteBeadFillColor));
	obvconfig.WriteHex("partICColor",             byte4swap(this->partICColor));
	obvconfig.WriteHex("partICFillColor",         byte4swap(this->partICFillColor));
	obvconfig.WriteHex("partConnectorColor",      byte4swap(this->partConnectorColor));
	obvconfig.WriteHex("partConnectorFillColor",  byte4swap(this->partConnectorFillColor));
	obvconfig.WriteHex("partEMIFilterColor",      byte4swap(this->partEMIFilterColor));
	obvconfig.WriteHex("partEMIFilterFillColor",  byte4swap(this->partEMIFilterFillColor));
	obvconfig.WriteHex("partFuseColor",           byte4swap(this->partFuseColor));
	obvconfig.WriteHex("partFuseFillColor",       byte4swap(this->partFuseFillColor));
	obvconfig.WriteHex("partCrystalColor",        byte4swap(this->partCrystalColor));
	obvconfig.WriteHex("partCrystalFillColor",    byte4swap(this->partCrystalFillColor));
	obvconfig.WriteHex("partDiodeColor",          byte4swap(this->partDiodeColor));
	obvconfig.WriteHex("partDiodeFillColor",      byte4swap(this->partDiodeFillColor));
	obvconfig.WriteHex("partTransistorColor",     byte4swap(this->partTransistorColor));
	obvconfig.WriteHex("partTransistorFillColor", byte4swap(this->partTransistorFillColor));
	obvconfig.WriteHex("partEmptyColor",          byte4swap(this->partEmptyColor));
	obvconfig.WriteHex("partEmptyFillColor",      byte4swap(this->partEmptyFillColor));

	obvconfig.WriteFloat("partTextSize", this->partTextSize);
	obvconfig.WriteFloat("partHighlightedTextSize", this->partHighlightedTextSize);
	obvconfig.WriteFloat("pinDefaultTextSize", this->pinDefaultTextSize);
	obvconfig.WriteFloat("pinSelectedTextSize", this->pinSelectedTextSize);
	obvconfig.WriteFloat("pinSameNetTextSize", this->pinSameNetTextSize);
	obvconfig.WriteFloat("annotationPopupTextSize", this->annotationPopupTextSize);

	obvconfig.WriteFloat("boardOutlineThickness",  this->boardOutlineThickness);
	obvconfig.WriteFloat("partOutlineThickness",   this->partOutlineThickness);
	obvconfig.WriteFloat("partResistorThickness",  this->partResistorThickness);
	obvconfig.WriteFloat("partCapacitorThickness", this->partCapacitorThickness);
	obvconfig.WriteFloat("partEmptyThickness",     this->partEmptyThickness);
}
