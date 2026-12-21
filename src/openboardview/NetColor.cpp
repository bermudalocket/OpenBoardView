#include "platform.h" // Should be kept first
#include "NetColor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

float Clamp01(float value) {
	if (!std::isfinite(value)) return 0.0f;
	return std::clamp(value, 0.0f, 1.0f);
}

uint8_t FloatToByte(float value) {
	return static_cast<uint8_t>(std::lround(Clamp01(value) * 255.0f));
}

float NormalizeHue(float h) {
	if (!std::isfinite(h)) return 0.0f;
	h = std::fmod(h, 360.0f);
	if (h < 0.0f) h += 360.0f;
	if (h >= 360.0f || h == 0.0f) h = 0.0f;
	return h;
}

} // namespace

uint32_t PackABGR(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
	return (static_cast<uint32_t>(a) << 24) |
	       (static_cast<uint32_t>(b) << 16) |
	       (static_cast<uint32_t>(g) << 8) |
	       static_cast<uint32_t>(r);
}

uint32_t PackABGRFloat(float r, float g, float b, float a) {
	return PackABGR(FloatToByte(r), FloatToByte(g), FloatToByte(b), FloatToByte(a));
}

void UnpackABGRFloat(uint32_t abgr, float &r, float &g, float &b, float &a) {
	r = static_cast<float>(abgr & 0xFFu) / 255.0f;
	g = static_cast<float>((abgr >> 8) & 0xFFu) / 255.0f;
	b = static_cast<float>((abgr >> 16) & 0xFFu) / 255.0f;
	a = static_cast<float>((abgr >> 24) & 0xFFu) / 255.0f;
}

uint32_t WithAlpha(uint32_t abgr, uint8_t alpha) {
	return (abgr & 0x00FFFFFFu) | (static_cast<uint32_t>(alpha) << 24);
}

uint32_t RingColorForNetColor(uint32_t abgr) {
	return WithAlpha(abgr, 0xFFu);
}

uint32_t ApplyPinMasksToNetColor(uint32_t abgr, uint32_t cmask, uint32_t omask) {
	if (cmask == 0xFFFFFFFFu && omask == 0u) return abgr;
	const uint32_t origA = (abgr >> 24) & 0xFFu;
	const uint32_t maskA = (cmask >> 24) & 0xFFu;
	const uint32_t orA   = (omask >> 24) & 0xFFu;
	const uint32_t scaledA = std::min<uint32_t>(255u, ((origA * maskA + 127u) / 255u) | orA);
	const uint32_t rgb = ((abgr & cmask) | omask) & 0x00FFFFFFu;
	return rgb | (scaledA << 24);
}

std::string ABGRToHexString(uint32_t abgr) {
	const unsigned r = abgr & 0xFFu;
	const unsigned g = (abgr >> 8) & 0xFFu;
	const unsigned b = (abgr >> 16) & 0xFFu;
	const unsigned a = (abgr >> 24) & 0xFFu;
	char buf[16];
	if (a == 0xFFu)
		std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
	else
		std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", r, g, b, a);
	return buf;
}

void ABGRToHSV(uint32_t abgr, float &h, float &s, float &v) {
	float r, g, b, a;
	UnpackABGRFloat(abgr, r, g, b, a);
	const float cmax = std::max({r, g, b});
	const float cmin = std::min({r, g, b});
	const float delta = cmax - cmin;

	v = cmax;
	s = (cmax > 1e-6f) ? (delta / cmax) : 0.0f;
	if (delta <= 1e-6f) {
		h = 0.0f;
		return;
	}
	if (cmax == r) {
		h = 60.0f * std::fmod((g - b) / delta, 6.0f);
	} else if (cmax == g) {
		h = 60.0f * (((b - r) / delta) + 2.0f);
	} else {
		h = 60.0f * (((r - g) / delta) + 4.0f);
	}
	h = NormalizeHue(h);
}

uint32_t HSVToABGR(float h, float s, float v, float a) {
	h = NormalizeHue(h);
	s = Clamp01(s);
	v = Clamp01(v);
	a = Clamp01(a);

	const float c = v * s;
	const float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
	const float m = v - c;

	float r = 0.0f, g = 0.0f, b = 0.0f;
	if (h < 60.0f)       { r = c; g = x; b = 0.0f; }
	else if (h < 120.0f) { r = x; g = c; b = 0.0f; }
	else if (h < 180.0f) { r = 0.0f; g = c; b = x; }
	else if (h < 240.0f) { r = 0.0f; g = x; b = c; }
	else if (h < 300.0f) { r = x; g = 0.0f; b = c; }
	else                 { r = c; g = 0.0f; b = x; }

	return PackABGRFloat(r + m, g + m, b + m, a);
}

std::vector<uint32_t> GenerateNetColorGradient(size_t count, const NetGradientConfig &config) {
	std::vector<uint32_t> out;
	if (count == 0) return out;
	out.reserve(count);

	const float overrideA = Clamp01(config.fillAlpha);
	const uint8_t overrideByte = FloatToByte(overrideA);

	auto finalizeColor = [&](uint32_t c) -> uint32_t {
		return config.overrideAlpha ? WithAlpha(c, overrideByte) : c;
	};

	if (count == 1) {
		out.push_back(finalizeColor(config.startColor));
		return out;
	}

	if (config.mode == NetGradientMode::Spectrum) {
		float h0, s0, v0;
		ABGRToHSV(config.startColor, h0, s0, v0);
		if (s0 < 0.05f) s0 = 0.85f;
		if (v0 < 0.25f) v0 = 0.95f;
		const float alpha = config.overrideAlpha ? overrideA : (static_cast<float>((config.startColor >> 24) & 0xFFu) / 255.0f);
		for (size_t i = 0; i < count; ++i) {
			const float hue = h0 + 360.0f * (static_cast<float>(i) / static_cast<float>(count));
			out.push_back(HSVToABGR(hue, s0, v0, alpha));
		}
	} else if (config.mode == NetGradientMode::TwoColorRGB) {
		float r0, g0, b0, a0;
		float r1, g1, b1, a1;
		UnpackABGRFloat(config.startColor, r0, g0, b0, a0);
		UnpackABGRFloat(config.endColor, r1, g1, b1, a1);
		for (size_t i = 0; i < count; ++i) {
			const float t = static_cast<float>(i) / static_cast<float>(count - 1);
			const float r = r0 + (r1 - r0) * t;
			const float g = g0 + (g1 - g0) * t;
			const float b = b0 + (b1 - b0) * t;
			const float a = config.overrideAlpha ? overrideA : (a0 + (a1 - a0) * t);
			out.push_back(PackABGRFloat(r, g, b, a));
		}
	} else {
		// TwoColorHSV
		float h0, s0, v0, h1, s1, v1;
		ABGRToHSV(config.startColor, h0, s0, v0);
		ABGRToHSV(config.endColor, h1, s1, v1);
		const bool s0Ach = s0 < 1e-4f;
		const bool s1Ach = s1 < 1e-4f;
		if (s0Ach && !s1Ach) h0 = h1;
		else if (s1Ach && !s0Ach) h1 = h0;

		float dh = h1 - h0;
		if (s0Ach || s1Ach) {
			dh = 0.0f;
		} else if (!config.longHueArc) {
			if (dh > 180.0f) dh -= 360.0f;
			else if (dh < -180.0f) dh += 360.0f;
		} else {
			if (dh >= 0.0f && dh < 180.0f) dh -= 360.0f;
			else if (dh < 0.0f && dh > -180.0f) dh += 360.0f;
		}
		const float a0 = static_cast<float>((config.startColor >> 24) & 0xFFu) / 255.0f;
		const float a1 = static_cast<float>((config.endColor >> 24) & 0xFFu) / 255.0f;
		for (size_t i = 0; i < count; ++i) {
			const float t = static_cast<float>(i) / static_cast<float>(count - 1);
			const float h = h0 + dh * t;
			const float s = s0 + (s1 - s0) * t;
			const float v = v0 + (v1 - v0) * t;
			const float a = config.overrideAlpha ? overrideA : (a0 + (a1 - a0) * t);
			out.push_back(HSVToABGR(h, s, v, a));
		}
	}

	if (config.reverse) {
		std::reverse(out.begin(), out.end());
	}
	return out;
}

const std::array<NetGradientPreset, 6> &GetNetGradientPresets() {
	static const std::array<NetGradientPreset, 6> kPresets = {{
	    {"Spectrum",       NetGradientMode::Spectrum,    PackABGR(235, 64, 52, kDefaultNetColorAlpha),  PackABGR(52, 168, 235, kDefaultNetColorAlpha)},
	    {"Power Warm",     NetGradientMode::TwoColorHSV, PackABGR(235, 52, 52, kDefaultNetColorAlpha),  PackABGR(250, 210, 45, kDefaultNetColorAlpha)},
	    {"Cool Rails",     NetGradientMode::TwoColorHSV, PackABGR(40, 215, 235, kDefaultNetColorAlpha), PackABGR(145, 70, 245, kDefaultNetColorAlpha)},
	    {"Cyan -> Magenta",NetGradientMode::TwoColorHSV, PackABGR(35, 220, 230, kDefaultNetColorAlpha), PackABGR(235, 55, 195, kDefaultNetColorAlpha)},
	    {"Emerald -> Gold",NetGradientMode::TwoColorHSV, PackABGR(40, 205, 120, kDefaultNetColorAlpha), PackABGR(245, 165, 35, kDefaultNetColorAlpha)},
	    {"Blue -> Red",    NetGradientMode::TwoColorRGB, PackABGR(50, 120, 245, kDefaultNetColorAlpha), PackABGR(245, 55, 65, kDefaultNetColorAlpha)},
	}};
	return kPresets;
}

const std::array<uint32_t, 12> &GetNetQuickPalette() {
	static const std::array<uint32_t, 12> kPalette = {{
	    PackABGR(235, 58, 58, kDefaultNetColorAlpha),   // Red
	    PackABGR(245, 125, 40, kDefaultNetColorAlpha),  // Orange
	    PackABGR(245, 190, 40, kDefaultNetColorAlpha),  // Amber
	    PackABGR(235, 230, 55, kDefaultNetColorAlpha),  // Yellow
	    PackABGR(140, 225, 55, kDefaultNetColorAlpha),  // Lime
	    PackABGR(50, 200, 95, kDefaultNetColorAlpha),   // Green
	    PackABGR(40, 205, 180, kDefaultNetColorAlpha),  // Teal
	    PackABGR(45, 195, 245, kDefaultNetColorAlpha),  // Cyan
	    PackABGR(65, 125, 245, kDefaultNetColorAlpha),  // Blue
	    PackABGR(125, 85, 245, kDefaultNetColorAlpha),  // Indigo
	    PackABGR(195, 75, 240, kDefaultNetColorAlpha),  // Violet
	    PackABGR(240, 70, 165, kDefaultNetColorAlpha),  // Magenta
	}};
	return kPalette;
}
