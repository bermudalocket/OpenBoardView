#ifndef _CONFIG_H_
#define _CONFIG_H_

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "confparse.h"

struct QuickValueButton {
	std::string label;
	std::string value;
	int mode; // 0 = resistor, 1 = capacitor, 2 = smart unit for the component type
};

struct QuickResizeButton {
	std::string label;
	float width;
	float height;
	int pinCount; // 0 = any component
};

class Config {
public:
	int windowX = 1200;
	int windowY = 700;
	int dpi = 100;
	double fontSize              = 20.0;
	std::string fontName         = "";
	float zoomFactor             = 0.5f;
	float partZoomScaleOutFactor = 3.0f;
	int zoomModifier             = 5;
	int panFactor                = 30;
	int panModifier              = 5;
	int flipMode                 = 0;

	int annotationBoxOffset = 8;
	int annotationBoxSize   = 20;

	int pinA1threshold = 3; // pincount of package to show 1/A1 pin
	int netWebThickness = 2;
	// Opacity (0 = invisible, 1 = full) of net-web lines going to a test pad or a
	// DNP'd (component- or pin-level) part -- lets those be dimmed out of the starburst.
	float netWebDimOpacity = 0.33f;

	float pinSizeThresholdLow = 0.0f;
	bool pinShapeSquare       = false;
	bool pinShapeCircle       = true;
	bool pinSelectMasks       = true;
	bool slowCPU              = false;
	bool showFPS              = false;
	bool showNetWeb           = true;
	bool showInfoPanel        = true;
	int infoPanelWidth        = 300;
	bool showPins             = true;
	bool showAnnotations      = true;
	bool showBackgroundImage  = true;
	bool pinHalo              = false;
	float pinHaloDiameter     = 1.1;
	float pinHaloThickness    = 4.00;
	bool fillParts            = true;
	bool boardFill            = true;
	bool showPartName         = true;
	bool showPinName          = true;
	int boardFillSpacing      = 3;
	bool showPosition  = true;

	bool infoPanelCenterZoomNets   = true;
	bool infoPanelSelectPartsOnNet = true;
	bool centerZoomSearchResults = true;

	float voltageTolerance = 0.05f; // 5% relative tolerance for voltage mismatch
	std::vector<QuickValueButton> quickValueButtons = {
	    {"0\xCE\xA9", "0", 0}, {"1\xCE\xA9", "1", 0}, {"10\xCE\xA9", "10", 0},
	    {"100\xCE\xA9", "100", 0}, {"1k", "1k", 0}, {"10k", "10k", 0},
	    {"100k", "100k", 0}, {"1M", "1M", 0},
	    {"1n", "1n", 1}, {"100n", "100n", 1}, {"1\xCE\xBC", "1u", 1},
	    {"100nF", "100nF", 1}, {"120nF", "120nF", 1}, {"470nF", "470nF", 1},
	    {"1uF", "1uF", 1}, {"2uF", "2uF", 1}, {"2.2uF", "2.2uF", 1}, {"4.7uF", "4.7uF", 1},
	    {"1n", "1n", 2}, {"1\xCE\xBC", "1u", 2}, {"1p", "1p", 2}, {"1m", "1m", 2},
	};
	std::vector<QuickResizeButton> quickResizeButtons = {
	    {"0201", 23.62f, 11.81f, 0}, {"0402", 39.37f, 19.69f, 0}, {"0603", 62.99f, 31.50f, 0},
	    {"0805", 78.74f, 49.21f, 0}, {"1008", 98.43f, 78.74f, 0}, {"1206", 125.98f, 62.99f, 0},
	    {"1210", 125.98f, 98.43f, 0}, {"2010", 196.85f, 98.43f, 0}, {"2512", 250.00f, 125.98f, 0},
	    {"SOT-23-3", 114.17f, 51.18f, 3},
	};

#ifdef _WIN32
	std::string pdfSoftwarePath = "";
#endif

	template<size_t N>
	std::array<uint32_t, N> DecodeKey(const char *keytext);

	std::string FZKeyStr = "";
	std::array<uint32_t, 44> FZKey = {0};
	void SetFZKey(const char *keytext);

	std::string CAEKeyStr = "";
	std::array<uint32_t, 44> CAEKey = {0};
	void SetCAEKey(const char *keytext);

	std::string XZZPCBKeyStr = "";
	uint64_t XZZPCBKey = 0ul;
	void SetXZZPCBKey(const std::string &keytext);

	void readFromConfig(Confparse &obvconfig);
	void writeToConfig(Confparse &obvconfig);
};

#endif//_CONFIG_H_
