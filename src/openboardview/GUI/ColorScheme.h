#ifndef _COLORSCHEME_H_
#define _COLORSCHEME_H_

#include <cstdint>

#include "ComponentTypes.h"
#include "confparse.h"

class ColorScheme {
public:
	/*
	 * Take note, because these are directly set
	 * the packing format is ABGR,  not RGBA
	 */
	uint32_t backgroundColor          = 0xffffffff;
	uint32_t boardFillColor           = 0xffdddddd;
	uint32_t partOutlineColor         = 0xff444444;
	uint32_t partHullColor            = 0x80808080;
	uint32_t partFillColor            = 0xffffffff;
	uint32_t partTextColor            = 0x80808080;
	uint32_t partHighlightedColor     = 0xff0000ee;
	uint32_t partHighlightedFillColor = 0xf4f0f0ff;
	uint32_t partHighlightedTextColor            = 0xff808000;
	uint32_t partHighlightedTextBackgroundColor  = 0xff00eeee;
	uint32_t boardOutlineColor        = 0xff00ffff;

	uint32_t partResistorColor       = 0xFF0077CC;
	uint32_t partResistorFillColor   = 0x77ffffff;
	uint32_t partCapacitorColor      = 0xFF992244;
	uint32_t partCapacitorFillColor  = 0x77ffffff;
	uint32_t partInductorColor       = 0xFF44BBAA;
	uint32_t partInductorFillColor   = 0x4444BBAA;
	uint32_t partRFInductorColor     = 0xFFE16941;
	uint32_t partRFInductorFillColor = 0x44E16941;
	uint32_t partFerriteBeadColor     = 0xFF1E69D2;
	uint32_t partFerriteBeadFillColor = 0x441E69D2;
	uint32_t partICColor             = 0xFFAA44FF;
	uint32_t partICFillColor         = 0x44AA44FF;
	uint32_t partConnectorColor      = 0xFF44CC44;
	uint32_t partConnectorFillColor  = 0x4444CC44;
	uint32_t partEMIFilterColor      = 0xFF44FFCC;
	uint32_t partEMIFilterFillColor  = 0x4444FFCC;
	uint32_t partFuseColor           = 0xFF2244FF;
	uint32_t partFuseFillColor       = 0x442244FF;
	uint32_t partCrystalColor        = 0xFFFF22CC;
	uint32_t partCrystalFillColor    = 0x44FF22CC;
	uint32_t partDiodeColor          = 0xFF00AAFF;
	uint32_t partDiodeFillColor      = 0x4400AAFF;
	uint32_t partTransistorColor     = 0xFFCC44CC;
	uint32_t partTransistorFillColor = 0x44CC44CC;
	uint32_t partEmptyColor          = 0xFF888888;
	uint32_t partEmptyFillColor      = 0x33888888;

	//	uint32_t boxColor = 0xffcccccc;

	uint32_t pinDefaultColor      = 0xff0000ff;
	uint32_t pinDefaultTextColor  = 0xffcc0000;
	uint32_t pinTextBackgroundColor  = 0xffffff80;
	uint32_t pinGroundColor       = 0xff0000bb;
	uint32_t pinGroundFillColor   = 0x44aa2222;
	uint32_t pinPowerColor        = 0xff0022ff;
	uint32_t pinPowerFillColor    = 0x440022ff;
	uint32_t pinResistorColor       = 0xFF2277CC;
	uint32_t pinResistorFillColor   = 0x442277CC;
	uint32_t pinCapacitorColor      = 0xFFCC8844;
	uint32_t pinCapacitorFillColor  = 0x44CC8844;
	uint32_t pinInductorColor       = 0xFF44BBAA;
	uint32_t pinInductorFillColor   = 0x4444BBAA;
	uint32_t pinRFInductorColor     = 0xFFE16941;
	uint32_t pinRFInductorFillColor = 0x44E16941;
	uint32_t pinFerriteBeadColor     = 0xFF1E69D2;
	uint32_t pinFerriteBeadFillColor = 0x441E69D2;
	uint32_t pinICColor             = 0xFFAA44FF;
	uint32_t pinICFillColor         = 0x44AA44FF;
	uint32_t pinConnectorColor      = 0xFF44CC44;
	uint32_t pinConnectorFillColor  = 0x4444CC44;
	uint32_t pinFuseColor           = 0xFF2244FF;
	uint32_t pinFuseFillColor       = 0x442244FF;
	uint32_t pinCrystalColor        = 0xFFCC22FF;
	uint32_t pinCrystalFillColor    = 0x44CC22FF;
	uint32_t pinDiodeColor          = 0xff00ccff;
	uint32_t pinDiodeFillColor      = 0x4400ccff;
	uint32_t pinTransistorColor     = 0xffcc44cc;
	uint32_t pinTransistorFillColor = 0x44cc44cc;
	uint32_t pinNotConnectedColor   = 0xffff0000;
	uint32_t pinTestPadColor        = 0xff888888;
	uint32_t pinTestPadFillColor    = 0xff8dc6d6;
	uint32_t pinA1PadColor        = 0xffdd0000;

	uint32_t pinSelectedColor     = 0x00000000;
	uint32_t pinSelectedFillColor = 0xffff8888;
	uint32_t pinSelectedTextColor = 0xffffffff;

	uint32_t pinSameNetColor     = 0xffaa4040;
	uint32_t pinSameNetFillColor = 0xffff9999;
	uint32_t pinSameNetTextColor = 0xff111111;

	uint32_t pinHaloColor     = 0x8822FF22;
	uint32_t pinNetWebColor   = 0xff0000ff;
	uint32_t pinNetWebOSColor = 0x0000ff22;

	uint32_t pinVoltageMismatchColor     = 0xff0066ff; // bright orange-red (ABGR)
	uint32_t pinVoltageMismatchFillColor = 0xff0044cc;

	uint32_t annotationPartAliasColor       = 0xcc00ffff;
	uint32_t annotationBoxColor             = 0xaa0000ff;
	uint32_t annotationStalkColor           = 0xff000000;
	uint32_t annotationPopupBackgroundColor = 0xffeeeeee;
	uint32_t annotationPopupTextColor       = 0xff000000;

	uint32_t selectedMaskPins    = 0xFFFFFFFF;
	uint32_t selectedMaskParts   = 0xFFFFFFFF;
	uint32_t selectedMaskOutline = 0xFFFFFFFF;

	uint32_t orMaskPins    = 0x00000000;
	uint32_t orMaskParts   = 0x00000000;
	uint32_t orMaskOutline = 0x00000000;

	// Text size multipliers (1.0 = default size, 0.5 = half, 2.0 = double)
	float partTextSize            = 1.0f;
	float partHighlightedTextSize = 1.0f;
	float pinDefaultTextSize      = 1.0f;
	float pinSelectedTextSize     = 1.0f;
	float pinSameNetTextSize      = 1.0f;
	float annotationPopupTextSize = 1.0f;

	// Outline thickness in pixels
	float boardOutlineThickness     = 1.0f;
	float partOutlineThickness      = 1.0f;
	float partResistorThickness     = 1.0f;
	float partCapacitorThickness    = 1.0f;
	float partEmptyThickness        = 1.0f;

	static uint32_t byte4swap(uint32_t x);

	// Returns true and sets outline/fill when the type has specific part colors.
	// thickness is always set (falls back to partOutlineThickness for uncolored types).
	bool GetPartColors(EComponentType type, uint32_t &outline, uint32_t &fill, float &thickness) const;

	// Returns true and sets color/fill (with cmask/omask applied) when the type has specific pin colors.
	bool GetPinColors(EComponentType type, uint32_t cmask, uint32_t omask, uint32_t &color, uint32_t &fill) const;

	void ThemeSetStyle(const char *name);
	void readFromConfig(Confparse &obvconfig);
	void writeToConfig(Confparse &obvconfig);
};

#endif//_COLORSCHEME_H_
