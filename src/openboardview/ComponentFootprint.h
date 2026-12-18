#pragma once

#include "BoardState.h"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace AddComponent {

enum class PadLayout { Horizontal, Vertical, TwoRows, FourSides, BallGrid };

struct ComponentDraft {
	BoardState::UserComponent body;
	PadLayout layout = PadLayout::Horizontal;
	int pinCount = 2;
	int rows = 4, cols = 4;
	float pitch = 50.f;
	float rowSpacing = 0.f; // Zero places two rows on the package edges.
	std::array<int, 4> qfnSideCounts{{4, 4, 4, 4}}; // Left, bottom, right, top as viewed from the component side.
	bool qfnOverrideSides = false;
	bool qfnManualSize = false;
	bool qfnExposedPad = false;
	std::string qfnExposedPadLabel = "EP";
	float ballPitchMm = 0.508f, ballDiameterMm = 0.254f, ballMarginMm = 0.508f;
	bool explicitBgaSize = false;
	float bgaWidthMm = 2.54f, bgaHeightMm = 2.54f;
	int firstPosition = 0;
	std::string firstLabel = "1";
};

struct ComponentFootprint {
	BoardState::UserComponent body;
	std::vector<BoardState::UserComponentPin> pads;
};

struct FootprintPreset {
	const char *name;
	PadLayout layout;
	int count;
	float width, height, pitch;
};

constexpr int kMaxPads = 256;
constexpr int kMaxBalls = 4096;
constexpr float kMilsPerMm = 1.f / 0.0254f;

const std::array<FootprintPreset, 13> &PackagePresets();
const FootprintPreset *FindPackagePreset(const char *name);

void ApplyPackagePreset(ComponentDraft &draft, const FootprintPreset &preset);
void StartQfn(ComponentDraft &draft);
std::array<int, 4> DefaultQfnSideCounts(int count, int firstPosition);
std::string BallRowLabel(int row);
std::string TrimRefdes(const std::string &text);
bool ValidIdentifier(const std::string &text);
bool ValidLength(float length, float minimum = 0.1f);
const char *BuildComponentFootprint(const ComponentDraft &draft, ComponentFootprint &footprint);

} // namespace AddComponent
