#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace ComponentSnap {

struct Rect {
	float minX = 0.f;
	float minY = 0.f;
	float maxX = 0.f;
	float maxY = 0.f;
};

struct Box {
	float minX = 0.f;
	float minY = 0.f;
	float maxX = 0.f;
	float maxY = 0.f;
	float centerX = 0.f;
	float centerY = 0.f;
	size_t id = 0;

	float Width() const { return maxX - minX; }
	float Height() const { return maxY - minY; }
	float MaxDim() const { return Width() > Height() ? Width() : Height(); }
	float Center(int axis) const { return axis == 0 ? centerX : centerY; }
	float Low(int axis) const { return axis == 0 ? minX : minY; }
	float High(int axis) const { return axis == 0 ? maxX : maxY; }
	float Span(int axis) const { return axis == 0 ? Width() : Height(); }
};

enum class GuideKind {
	Center = 0,
	Edge = 1,
};

struct AlignmentGuide {
	int axis = 0; // 0 = vertical line at x = coord (X alignment), 1 = horizontal line at y = coord (Y alignment)
	GuideKind kind = GuideKind::Edge;
	float coord = 0.f;
	float spanMin = 0.f; // along perpendicular axis
	float spanMax = 0.f; // along perpendicular axis
};

struct SpacingGuide {
	int axis = 0; // 0 = X spacing, 1 = Y spacing
	size_t firstId = 0;
	size_t secondId = 0;
};

struct Params {
	Rect viewport;
	float scale = 1.f;                // screen pixels per board unit (mil)
	float snapPixels = 8.f;           // DPI-scaled snap pull threshold in screen pixels
	float viewportMarginPx = 24.f;    // DPI-scaled margin around viewport
	float tinyNeighborScreenPx = 28.f; // DPI-scaled threshold below which much-smaller neighbors are ignored
	int moveAxis = 0;                 // 0 = free (X and Y), 1 = board X, 2 = board Y
};

struct SolveResult {
	float targetX = 0.f;
	float targetY = 0.f;
	std::array<bool, 2> snapped{{false, false}};
	std::array<float, 2> bestDistance{{0.f, 0.f}};
	std::array<bool, 2> hasSpacing{{false, false}};
	std::array<SpacingGuide, 2> spacing{};
	float snapDistance = 0.f;
};

float ComputeSnapDistance(float scale, float snapPixels, float movingMaxDim);
float ComputeCoincideTolerance(float scale);
float ComputePerpendicularGap(const Box &a, const Box &b, int axis);
float ComputeMaxPerpendicularGap(const Box &a, const Box &b, int axis);
bool IsNeighborEligible(const Box &moving, const Box &neighbor, int axis, const Params &params);

// Resolves body alignment (center, edge, equal spacing) for active axes.
// `moving` should already be translated to the unsnapped target position.
SolveResult SolveBodySnaps(const Box &moving, const std::vector<Box> &neighbors, const Params &params);

// Collects and deduplicates all coinciding alignment guides (left/right/top/bottom edges + centers)
// at the final snapped `moving` box position for each axis in `snappedAxes`.
std::vector<AlignmentGuide> CollectAlignmentGuides(
    const Box &moving, const std::vector<Box> &neighbors, const Params &params,
    const std::array<bool, 2> &snappedAxes);

} // namespace ComponentSnap
