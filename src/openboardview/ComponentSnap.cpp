#include "ComponentSnap.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ComponentSnap {

namespace {

bool IntersectsViewport(const Box &box, const Rect &view, float margin) {
	return box.maxX >= view.minX - margin && box.minX <= view.maxX + margin &&
	       box.maxY >= view.minY - margin && box.minY <= view.maxY + margin;
}

bool IsTinyClutter(const Box &moving, const Box &neighbor, const Params &params) {
	const float movingMax = moving.MaxDim();
	const float neighborMax = neighbor.MaxDim();
	if (movingMax <= 0.f || neighborMax <= 0.f) return false;
	return neighborMax < movingMax * 0.2f && neighborMax * params.scale < params.tinyNeighborScreenPx;
}

} // namespace

float ComputeSnapDistance(float scale, float snapPixels, float movingMaxDim) {
	const float safeScale = std::max(scale, 1e-4f);
	const float raw = snapPixels / safeScale;
	if (movingMaxDim > 1.f) {
		return std::max(0.5f, std::min(raw, movingMaxDim * 0.45f));
	}
	return raw;
}

float ComputeCoincideTolerance(float scale) {
	const float safeScale = std::max(scale, 1e-4f);
	return std::min(1.0f, std::max(0.1f, 0.75f / safeScale));
}

float ComputePerpendicularGap(const Box &a, const Box &b, int axis) {
	const int perp = 1 - axis;
	const float aLow = a.Low(perp);
	const float aHigh = a.High(perp);
	const float bLow = b.Low(perp);
	const float bHigh = b.High(perp);
	if (bLow > aHigh) return bLow - aHigh;
	if (aLow > bHigh) return aLow - bHigh;
	return 0.f;
}

float ComputeMaxPerpendicularGap(const Box &a, const Box &b, int axis) {
	const int perp = 1 - axis;
	const float minPerp = std::min(a.Span(perp), b.Span(perp));
	const float minMax = std::min(a.MaxDim(), b.MaxDim());
	return std::max({30.f, minPerp * 2.5f, minMax * 1.25f});
}

bool IsNeighborEligible(const Box &moving, const Box &neighbor, int axis, const Params &params) {
	const float safeScale = std::max(params.scale, 1e-4f);
	const float margin = params.viewportMarginPx / safeScale;
	if (!IntersectsViewport(neighbor, params.viewport, margin)) return false;
	if (IsTinyClutter(moving, neighbor, params)) return false;
	const float gap = ComputePerpendicularGap(moving, neighbor, axis);
	return gap <= ComputeMaxPerpendicularGap(moving, neighbor, axis);
}

SolveResult SolveBodySnaps(const Box &moving, const std::vector<Box> &neighbors, const Params &params) {
	SolveResult result;
	result.targetX = moving.centerX;
	result.targetY = moving.centerY;
	result.snapDistance = ComputeSnapDistance(params.scale, params.snapPixels, moving.MaxDim());
	result.bestDistance = {result.snapDistance, result.snapDistance};

	const float safeScale = std::max(params.scale, 1e-4f);
	const float tieEps = 0.5f / safeScale;

	for (int axis = 0; axis < 2; ++axis) {
		if (params.moveAxis == 1 && axis != 0) continue;
		if (params.moveAxis == 2 && axis != 1) continue;

		const float movingCenter = moving.Center(axis);
		const float movingLow = moving.Low(axis);
		const float movingHigh = moving.High(axis);

		struct SnapCandidate {
			float dist = 0.f;
			float perpGap = 0.f;
			float targetCoord = 0.f;
			bool isSpacing = false;
			const Box *first = nullptr;
			const Box *second = nullptr;
		};
		std::vector<SnapCandidate> candidates;
		float minDist = result.snapDistance;

		auto tryCandidate = [&](float targetCoord, float perpGap, bool isSpacing,
		                        const Box *first, const Box *second) {
			const float dist = std::fabs(targetCoord - movingCenter);
			if (dist >= result.snapDistance) return;
			if (dist < minDist) minDist = dist;
			candidates.push_back({dist, perpGap, targetCoord, isSpacing, first, second});
		};

		std::vector<const Box *> eligible;
		eligible.reserve(neighbors.size());
		for (const auto &neighbor : neighbors) {
			if (!IsNeighborEligible(moving, neighbor, axis, params)) continue;
			eligible.push_back(&neighbor);

			const float perpGap = ComputePerpendicularGap(moving, neighbor, axis);
			// Center alignment
			tryCandidate(neighbor.Center(axis), perpGap, false, nullptr, nullptr);
			// Low-to-low edge alignment (left-to-left / bottom-to-bottom)
			tryCandidate(movingCenter + (neighbor.Low(axis) - movingLow), perpGap, false, nullptr, nullptr);
			// High-to-high edge alignment (right-to-right / top-to-top)
			tryCandidate(movingCenter + (neighbor.High(axis) - movingHigh), perpGap, false, nullptr, nullptr);
		}

		// Equal-spacing candidates among adjacent eligible neighbors along this axis.
		std::sort(eligible.begin(), eligible.end(), [axis](const Box *a, const Box *b) {
			return a->Center(axis) < b->Center(axis);
		});

		for (size_t i = 0; i + 1 < eligible.size(); ++i) {
			const Box &first = *eligible[i];
			const Box &second = *eligible[i + 1];
			const float firstLow = first.Low(axis);
			const float firstHigh = first.High(axis);
			const float secondLow = second.Low(axis);
			const float secondHigh = second.High(axis);

			// Require a real positive gap between the two reference neighbors along the drag axis.
			const float pairGap = secondLow - firstHigh;
			if (pairGap <= 1.f) continue;

			// Both reference neighbors must belong to the same perpendicular neighborhood.
			const float pairPerpGap = ComputePerpendicularGap(first, second, axis);
			if (pairPerpGap > ComputeMaxPerpendicularGap(first, second, axis)) continue;

			const float perpGap = std::max(ComputePerpendicularGap(moving, first, axis),
			                               ComputePerpendicularGap(moving, second, axis));

			// Equal spacing between first and second (only if moving component fits with positive gaps).
			if (pairGap > moving.Span(axis) + 1.f) {
				const float between = movingCenter + 0.5f * (firstHigh + secondLow - movingLow - movingHigh);
				tryCandidate(between, perpGap, true, &first, &second);
			}
			// Equal spacing before first and after second.
			const float before = movingCenter + (firstLow - pairGap - movingHigh);
			const float after = movingCenter + (secondHigh + pairGap - movingLow);
			tryCandidate(before, perpGap, true, &first, &second);
			tryCandidate(after, perpGap, true, &first, &second);
		}

		if (!candidates.empty()) {
			const SnapCandidate *best = nullptr;
			for (const auto &c : candidates) {
				if (c.dist > minDist + tieEps) continue;
				if (!best || c.perpGap < best->perpGap ||
				    (c.perpGap == best->perpGap && c.dist < best->dist)) {
					best = &c;
				}
			}
			if (best) {
				result.snapped[axis] = true;
				result.bestDistance[axis] = best->dist;
				if (axis == 0) result.targetX = best->targetCoord;
				else result.targetY = best->targetCoord;

				if (best->isSpacing && best->first && best->second) {
					result.hasSpacing[axis] = true;
					result.spacing[axis] = {axis, best->first->id, best->second->id};

					// On single-axis constrained moves, gently align onto the same row/column line
					// when both spacing anchors already share that line.
					if (params.moveAxis != 0) {
						const int perp = 1 - axis;
						const float firstAcross = best->first->Center(perp);
						const float secondAcross = best->second->Center(perp);
						const float across = moving.Center(perp);
						const float halfWidth = moving.Span(perp) * 0.5f;
						if (std::fabs(firstAcross - secondAcross) <= std::min(result.snapDistance, halfWidth) &&
						    std::fabs(firstAcross - across) <= halfWidth) {
							if (perp == 0) result.targetX = firstAcross;
							else result.targetY = firstAcross;
						}
					}
				}
			}
		}
	}

	return result;
}

std::vector<AlignmentGuide> CollectAlignmentGuides(
    const Box &moving, const std::vector<Box> &neighbors, const Params &params,
    const std::array<bool, 2> &snappedAxes) {
	const float tol = ComputeCoincideTolerance(params.scale);

	struct GuideGroup {
		int axis = 0;
		GuideKind kind = GuideKind::Edge;
		float coord = 0.f;
		bool hasNeg = false;
		float negDist = std::numeric_limits<float>::max();
		float negEnd = 0.f;
		bool hasPos = false;
		float posDist = std::numeric_limits<float>::max();
		float posEnd = 0.f;
		bool hasOverlap = false;
		float overlapMin = 0.f;
		float overlapMax = 0.f;
	};

	std::vector<GuideGroup> groups;

	auto addMatch = [&](int axis, GuideKind kind, float coord, const Box &neighbor) {
		const int perp = 1 - axis;
		GuideGroup *group = nullptr;
		for (auto &g : groups) {
			if (g.axis == axis && g.kind == kind && std::fabs(g.coord - coord) <= tol) {
				group = &g;
				break;
			}
		}
		if (!group) {
			groups.push_back({});
			group = &groups.back();
			group->axis = axis;
			group->kind = kind;
			group->coord = coord;
			if (kind == GuideKind::Edge) {
				group->overlapMin = moving.Low(perp);
				group->overlapMax = moving.High(perp);
			} else {
				group->overlapMin = moving.Center(perp);
				group->overlapMax = moving.Center(perp);
			}
		}

		const float mLow = moving.Low(perp);
		const float mHigh = moving.High(perp);
		const float nLow = neighbor.Low(perp);
		const float nHigh = neighbor.High(perp);

		if (nHigh < mLow) {
			const float dist = mLow - nHigh;
			if (!group->hasNeg || dist < group->negDist) {
				group->hasNeg = true;
				group->negDist = dist;
				group->negEnd = (kind == GuideKind::Edge) ? nLow : neighbor.Center(perp);
			}
		} else if (nLow > mHigh) {
			const float dist = nLow - mHigh;
			if (!group->hasPos || dist < group->posDist) {
				group->hasPos = true;
				group->posDist = dist;
				group->posEnd = (kind == GuideKind::Edge) ? nHigh : neighbor.Center(perp);
			}
		} else {
			group->hasOverlap = true;
			const float endMin = (kind == GuideKind::Edge) ? nLow : neighbor.Center(perp);
			const float endMax = (kind == GuideKind::Edge) ? nHigh : neighbor.Center(perp);
			group->overlapMin = std::min(group->overlapMin, endMin);
			group->overlapMax = std::max(group->overlapMax, endMax);
		}
	};

	for (int axis = 0; axis < 2; ++axis) {
		if (!snappedAxes[axis]) continue;
		const float movingCenter = moving.Center(axis);
		const float movingLow = moving.Low(axis);
		const float movingHigh = moving.High(axis);

		for (const auto &neighbor : neighbors) {
			if (!IsNeighborEligible(moving, neighbor, axis, params)) continue;

			if (std::fabs(movingCenter - neighbor.Center(axis)) <= tol) {
				addMatch(axis, GuideKind::Center, neighbor.Center(axis), neighbor);
			}
			if (std::fabs(movingLow - neighbor.Low(axis)) <= tol) {
				addMatch(axis, GuideKind::Edge, neighbor.Low(axis), neighbor);
			}
			if (std::fabs(movingHigh - neighbor.High(axis)) <= tol) {
				addMatch(axis, GuideKind::Edge, neighbor.High(axis), neighbor);
			}
		}
	}

	std::vector<AlignmentGuide> guides;
	guides.reserve(groups.size());
	for (const auto &g : groups) {
		const int perp = 1 - g.axis;
		float spanMin = (g.kind == GuideKind::Edge) ? moving.Low(perp) : moving.Center(perp);
		float spanMax = (g.kind == GuideKind::Edge) ? moving.High(perp) : moving.Center(perp);
		if (g.hasNeg) spanMin = std::min(spanMin, g.negEnd);
		if (g.hasPos) spanMax = std::max(spanMax, g.posEnd);
		if (g.hasOverlap) {
			spanMin = std::min(spanMin, g.overlapMin);
			spanMax = std::max(spanMax, g.overlapMax);
		}
		guides.push_back({g.axis, g.kind, g.coord, spanMin, spanMax});
	}

	return guides;
}

} // namespace ComponentSnap
