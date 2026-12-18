#include "Config.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

#include "confparse.h"
#include "GUI/DPI.h"

template<size_t N>
std::array<uint32_t, N> Config::DecodeKey(const char *keytext) {
	std::array<uint32_t, N> key = {0};
	int ki;
	const char *p, *limit;
	char *ep;
	ki    = 0;
	p     = keytext;
	limit = keytext + strlen(keytext);

	if ((limit - p) > 440) {
		/*
		 * we *assume* that the key is correctly formatted in the configuration file
		 * as such it should be like FZKey = 0x12345678, 0xabcd1234, ...
		 *
		 * If your key is incorrectly formatted, or incorrect, it'll cause OBV to
		 * likely crash / segfault (for now).
		 */
		while (p && (p < limit) && ki < 44) {

			// locate the start of the u32 hex value
			while ((p < limit) && (*p != '0')) p++;

			// decode the next number, ep will be set to the end of the converted string
			key[ki] = strtoll(p, &ep, 16);

			ki++;
			p = ep;
		}
	}

	return key;
}

void Config::SetFZKey(const char *keytext) {
	if (keytext) {
		FZKeyStr = keytext;
		FZKey = DecodeKey<44>(keytext);
	}
}

void Config::SetCAEKey(const char *keytext) {
	if (keytext) {
		CAEKeyStr = keytext;
		CAEKey = DecodeKey<44>(keytext);
	}
}

void Config::SetXZZPCBKey(const std::string &keytext) {
	try {
		XZZPCBKey = std::stoull(keytext, nullptr, 0);
		XZZPCBKeyStr = keytext;
	} catch (const std::invalid_argument &) {

	} catch (const std::out_of_range &) {

	}
}

void Config::readFromConfig(Confparse &obvconfig) {
	static const QuickValueButton defaultQuickValues[] = {
	    {"0\xCE\xA9", "0", 0}, {"1\xCE\xA9", "1", 0}, {"10\xCE\xA9", "10", 0},
	    {"100\xCE\xA9", "100", 0}, {"1k", "1k", 0}, {"10k", "10k", 0},
	    {"100k", "100k", 0}, {"1M", "1M", 0},
	    {"1n", "1n", 1}, {"100n", "100n", 1}, {"1\xCE\xBC", "1u", 1},
	    {"100nF", "100nF", 1}, {"120nF", "120nF", 1}, {"470nF", "470nF", 1},
	    {"1uF", "1uF", 1}, {"2uF", "2uF", 1}, {"2.2uF", "2.2uF", 1}, {"4.7uF", "4.7uF", 1},
	    {"1n", "1n", 2}, {"1\xCE\xBC", "1u", 2}, {"1p", "1p", 2}, {"1m", "1m", 2},
	};
	static const QuickResizeButton defaultQuickResize[] = {
	    {"0201", 23.62f, 11.81f, 0}, {"0402", 39.37f, 19.69f, 0}, {"0603", 62.99f, 31.50f, 0},
	    {"0805", 78.74f, 49.21f, 0}, {"1008", 98.43f, 78.74f, 0}, {"1206", 125.98f, 62.99f, 0},
	    {"1210", 125.98f, 98.43f, 0}, {"2010", 196.85f, 98.43f, 0}, {"2512", 250.00f, 125.98f, 0},
	    {"SOT-23-3", 114.17f, 51.18f, 3},
	};
	char quickKey[64];
	int quickCount = obvconfig.ParseInt("quickValueButtonCount", sizeof(defaultQuickValues) / sizeof(defaultQuickValues[0]));
	quickCount = std::max(0, std::min(128, quickCount));
	quickValueButtons.clear();
	for (int i = 0; i < quickCount; ++i) {
		const QuickValueButton &fallback = i < static_cast<int>(sizeof(defaultQuickValues) / sizeof(defaultQuickValues[0]))
		                                       ? defaultQuickValues[i]
		                                       : QuickValueButton{"", "", 2};
		QuickValueButton button = fallback;
		snprintf(quickKey, sizeof(quickKey), "quickValueLabel%d", i);
		button.label = obvconfig.ParseStr(quickKey, fallback.label.c_str());
		snprintf(quickKey, sizeof(quickKey), "quickValueValue%d", i);
		button.value = obvconfig.ParseStr(quickKey, fallback.value.c_str());
		snprintf(quickKey, sizeof(quickKey), "quickValueMode%d", i);
		button.mode = obvconfig.ParseInt(quickKey, fallback.mode);
		if (button.mode < 0 || button.mode > 2) button.mode = 2;
		quickValueButtons.push_back(button);
	}
	quickCount = obvconfig.ParseInt("quickResizeButtonCount", sizeof(defaultQuickResize) / sizeof(defaultQuickResize[0]));
	quickCount = std::max(0, std::min(128, quickCount));
	quickResizeButtons.clear();
	for (int i = 0; i < quickCount; ++i) {
		const QuickResizeButton &fallback = i < static_cast<int>(sizeof(defaultQuickResize) / sizeof(defaultQuickResize[0]))
	                                           ? defaultQuickResize[i]
	                                           : QuickResizeButton{"", 50.f, 50.f, 0};
		QuickResizeButton button = fallback;
		snprintf(quickKey, sizeof(quickKey), "quickResizeLabel%d", i);
		button.label = obvconfig.ParseStr(quickKey, fallback.label.c_str());
		snprintf(quickKey, sizeof(quickKey), "quickResizeWidth%d", i);
		button.width = static_cast<float>(obvconfig.ParseDouble(quickKey, fallback.width));
		snprintf(quickKey, sizeof(quickKey), "quickResizeHeight%d", i);
		button.height = static_cast<float>(obvconfig.ParseDouble(quickKey, fallback.height));
		snprintf(quickKey, sizeof(quickKey), "quickResizePinCount%d", i);
		button.pinCount = std::max(0, obvconfig.ParseInt(quickKey, fallback.pinCount));
		quickResizeButtons.push_back(button);
	}

	// Special test here, in case we've already set the dpi from external
	// such as command line.
	if (getDPI() == 0) dpi = obvconfig.ParseInt("dpi", 100);
	if (dpi < 50) dpi = 50;
	if (dpi > 400) dpi = 400;

	windowX = obvconfig.ParseInt("windowX", 1100);
	windowY = obvconfig.ParseInt("windowY", 700);

	fontSize            = obvconfig.ParseDouble("fontSize", 20);
	fontName            = obvconfig.ParseStr("fontName", "");
	pinSizeThresholdLow = obvconfig.ParseDouble("pinSizeThresholdLow", 0);
	pinShapeSquare      = obvconfig.ParseBool("pinShapeSquare", false);
	pinShapeCircle      = obvconfig.ParseBool("pinShapeCircle", true);

	if ((!pinShapeCircle) && (!pinShapeSquare)) {
		pinShapeSquare = true;
	}


	pinHalo          = obvconfig.ParseBool("pinHalo", true);
	pinHaloDiameter  = obvconfig.ParseDouble("pinHaloDiameter", 1.25);
	pinHaloThickness = obvconfig.ParseDouble("pinHaloThickness", 2.0);
	pinSelectMasks   = obvconfig.ParseBool("pinSelectMasks", true);

	pinA1threshold	  = obvconfig.ParseInt("pinA1threshold", 3);

	showFPS                   = obvconfig.ParseBool("showFPS", false);
	showInfoPanel             = obvconfig.ParseBool("showInfoPanel", true);
	infoPanelSelectPartsOnNet = obvconfig.ParseBool("infoPanelSelectPartsOnNet", true);
	infoPanelCenterZoomNets   = obvconfig.ParseBool("infoPanelCenterZoomNets", true);
	partZoomScaleOutFactor    = obvconfig.ParseDouble("partZoomScaleOutFactor", 3.0f);

	infoPanelWidth            = obvconfig.ParseInt("infoPanelWidth", 350);
	showPins                  = obvconfig.ParseBool("showPins", true);
	showPosition              = obvconfig.ParseBool("showPosition", true);
	showNetWeb                = obvconfig.ParseBool("showNetWeb", true);
	showAnnotations           = obvconfig.ParseBool("showAnnotations", true);
	showBackgroundImage       = obvconfig.ParseBool("showBackgroundImage", true);
	fillParts                 = obvconfig.ParseBool("fillParts", true);
	showPartName              = obvconfig.ParseBool("showPartName", true);
	showPinName               = obvconfig.ParseBool("showPinName", true);
	centerZoomSearchResults = obvconfig.ParseBool("centerZoomSearchResults", true);
	voltageTolerance        = obvconfig.ParseDouble("voltageTolerance", 0.05f);
	flipMode                  = obvconfig.ParseInt("flipMode", 0);

	boardFill        = obvconfig.ParseBool("boardFill", true);
	boardFillSpacing = obvconfig.ParseInt("boardFillSpacing", 3);

	zoomFactor   = obvconfig.ParseDouble("zoomFactor", 0.5f);
	zoomModifier = obvconfig.ParseInt("zoomModifier", 5);

	panFactor = obvconfig.ParseInt("panFactor", 30);

	panModifier = obvconfig.ParseInt("panModifier", 5);

	annotationBoxSize = obvconfig.ParseInt("annotationBoxSize", 15);

	annotationBoxOffset = obvconfig.ParseInt("annotationBoxOffset", 8);

	netWebThickness = obvconfig.ParseInt("netWebThickness", 2);
	netWebDimOpacity = obvconfig.ParseDouble("netWebDimOpacity", 0.33f);


#ifdef _WIN32
	pdfSoftwarePath = obvconfig.ParseStr("pdfSoftwarePath", "SumatraPDF.exe");
#endif

	/*
	 * Some machines (Atom etc) don't have enough CPU/GPU
	 * grunt to cope with the large number of AA'd circles
	 * generated on a large dense board like a Macbook Pro
	 * so we have the lowCPU option which will let people
	 * trade good-looks for better FPS
	 *
	 * If we want slowCPU to take impact from a command line
	 * parameter, we need it to be set to false before we
	 * call this.
	 */
	slowCPU |= obvconfig.ParseBool("slowCPU", false);

	/*
	 * The asus .fz and Asrock .cae file formats require a specific key to be decoded.
	 *
	 * This key is supplied in the obv.conf file as a long single line
	 * of comma/space separated 32-bit hex values 0x1234abcd etc.
	 *
	 */
	SetFZKey(obvconfig.ParseStr("FZKey", ""));
	SetCAEKey(obvconfig.ParseStr("CAEKey", ""));
	SetXZZPCBKey(obvconfig.ParseStr("XZZPCBKey", ""));
}

void Config::writeToConfig(Confparse &obvconfig) {
	char quickKey[64];
	obvconfig.WriteInt("quickValueButtonCount", static_cast<int>(quickValueButtons.size()));
	for (size_t i = 0; i < quickValueButtons.size(); ++i) {
		snprintf(quickKey, sizeof(quickKey), "quickValueLabel%u", static_cast<unsigned int>(i));
		obvconfig.WriteStr(quickKey, quickValueButtons[i].label.c_str());
		snprintf(quickKey, sizeof(quickKey), "quickValueValue%u", static_cast<unsigned int>(i));
		obvconfig.WriteStr(quickKey, quickValueButtons[i].value.c_str());
		snprintf(quickKey, sizeof(quickKey), "quickValueMode%u", static_cast<unsigned int>(i));
		obvconfig.WriteInt(quickKey, quickValueButtons[i].mode);
	}
	obvconfig.WriteInt("quickResizeButtonCount", static_cast<int>(quickResizeButtons.size()));
	for (size_t i = 0; i < quickResizeButtons.size(); ++i) {
		snprintf(quickKey, sizeof(quickKey), "quickResizeLabel%u", static_cast<unsigned int>(i));
		obvconfig.WriteStr(quickKey, quickResizeButtons[i].label.c_str());
		snprintf(quickKey, sizeof(quickKey), "quickResizeWidth%u", static_cast<unsigned int>(i));
		obvconfig.WriteFloat(quickKey, quickResizeButtons[i].width);
		snprintf(quickKey, sizeof(quickKey), "quickResizeHeight%u", static_cast<unsigned int>(i));
		obvconfig.WriteFloat(quickKey, quickResizeButtons[i].height);
		snprintf(quickKey, sizeof(quickKey), "quickResizePinCount%u", static_cast<unsigned int>(i));
		obvconfig.WriteInt(quickKey, quickResizeButtons[i].pinCount);
	}

	obvconfig.WriteInt("dpi", dpi);
	obvconfig.WriteInt("windowX", windowX);
	obvconfig.WriteInt("windowY", windowY);

	obvconfig.WriteFloat("fontSize", fontSize);
	obvconfig.WriteStr("fontName", fontName.c_str());
	obvconfig.WriteFloat("pinSizeThresholdLow", pinSizeThresholdLow);
	obvconfig.WriteBool("pinShapeSquare", pinShapeSquare);
	obvconfig.WriteBool("pinShapeCircle", pinShapeCircle);

	obvconfig.WriteBool("pinHalo", pinHalo);
	obvconfig.WriteFloat("pinHaloDiameter", pinHaloDiameter);
	obvconfig.WriteFloat("pinHaloThickness", pinHaloThickness);
	obvconfig.WriteBool("pinSelectMasks", pinSelectMasks);

	obvconfig.WriteInt("pinA1threshold", pinA1threshold);

	obvconfig.WriteBool("showFPS", showFPS);
	obvconfig.WriteBool("showInfoPanel", showInfoPanel);
	obvconfig.WriteBool("infoPanelSelectPartsOnNet", infoPanelSelectPartsOnNet);
	obvconfig.WriteBool("infoPanelCenterZoomNets", infoPanelCenterZoomNets);
	obvconfig.WriteFloat("partZoomScaleOutFactor", partZoomScaleOutFactor);

	obvconfig.WriteInt("infoPanelWidth", infoPanelWidth);
	obvconfig.WriteBool("showPins", showPins);
	obvconfig.WriteBool("showPosition", showPosition);
	obvconfig.WriteBool("showNetWeb", showNetWeb);
	obvconfig.WriteBool("showAnnotations", showAnnotations);
	obvconfig.WriteBool("showBackgroundImage", showBackgroundImage);
	obvconfig.WriteBool("fillParts", fillParts);
	obvconfig.WriteBool("showPartName", showPartName);
	obvconfig.WriteBool("showPinName", showPinName);
	obvconfig.WriteBool("centerZoomSearchResults", centerZoomSearchResults);
	obvconfig.WriteFloat("voltageTolerance", voltageTolerance);
	obvconfig.WriteInt("flipMode", flipMode);

	obvconfig.WriteBool("boardFill", boardFill);
	obvconfig.WriteInt("boardFillSpacing", boardFillSpacing);

	obvconfig.WriteFloat("zoomFactor", zoomFactor);
	obvconfig.WriteInt("zoomModifier", zoomModifier);

	obvconfig.WriteInt("panFactor", panFactor);

	obvconfig.WriteInt("panModifier", panModifier);

	obvconfig.WriteInt("annotationBoxSize", annotationBoxSize);

	obvconfig.WriteInt("annotationBoxOffset", annotationBoxOffset);

	obvconfig.WriteInt("netWebThickness", netWebThickness);
	obvconfig.WriteFloat("netWebDimOpacity", netWebDimOpacity);


#ifdef _WIN32
	obvconfig.WriteStr("pdfSoftwarePath", pdfSoftwarePath.c_str());
#endif

	obvconfig.WriteBool("slowCPU", slowCPU);

	obvconfig.WriteStr("FZKey", FZKeyStr.c_str());
	obvconfig.WriteStr("CAEKey", CAEKeyStr.c_str());
	obvconfig.WriteStr("XZZPCBKey", XZZPCBKeyStr.c_str());
}
