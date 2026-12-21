#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

enum class NetGradientMode {
	TwoColorHSV = 0,
	TwoColorRGB = 1,
	Spectrum    = 2,
};

enum class NetGradientOrder {
	SelectionOrder = 0,
	Alphabetical   = 1,
	SpatialTopDown = 2,
	SpatialLeftRight = 3,
};

struct NetGradientConfig {
	NetGradientMode mode = NetGradientMode::Spectrum;
	uint32_t startColor  = 0xC83B4CE6u; // ABGR (vivid red-coral, ~78% fill alpha)
	uint32_t endColor    = 0xC8E6B83Bu; // ABGR (sky cyan, ~78% fill alpha)
	float fillAlpha      = 0.78f;       // [0.1f, 1.0f]
	bool overrideAlpha   = true;
	bool longHueArc      = false;
	bool reverse         = false;
};

struct NetGradientPreset {
	const char *name;
	NetGradientMode mode;
	uint32_t startColor;
	uint32_t endColor;
};

inline constexpr uint8_t kDefaultNetColorAlpha = 0xC8u; // ~78% opacity

uint32_t PackABGR(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 0xFFu);
uint32_t PackABGRFloat(float r, float g, float b, float a = 1.0f);
void UnpackABGRFloat(uint32_t abgr, float &r, float &g, float &b, float &a);

uint32_t WithAlpha(uint32_t abgr, uint8_t alpha);
uint32_t RingColorForNetColor(uint32_t abgr);
uint32_t ApplyPinMasksToNetColor(uint32_t abgr, uint32_t cmask, uint32_t omask);

// Returns "#RRGGBB" if alpha == 0xFF, otherwise "#RRGGBBAA".
std::string ABGRToHexString(uint32_t abgr);

// HSV conversion with h in [0, 360), s in [0, 1], v in [0, 1], a in [0, 1].
void ABGRToHSV(uint32_t abgr, float &h, float &s, float &v);
uint32_t HSVToABGR(float h, float s, float v, float a = 1.0f);

std::vector<uint32_t> GenerateNetColorGradient(size_t count, const NetGradientConfig &config);

const std::array<NetGradientPreset, 6> &GetNetGradientPresets();
const std::array<uint32_t, 12> &GetNetQuickPalette();
