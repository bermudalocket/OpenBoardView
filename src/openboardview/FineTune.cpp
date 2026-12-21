#include "platform.h" // Should be kept first
#include "FineTune.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <unordered_set>

namespace FineTune {

namespace {

Rect NormalizeRect(const Rect &r) {
	return {
	    std::min(r.minX, r.maxX),
	    std::min(r.minY, r.maxY),
	    std::max(r.minX, r.maxX),
	    std::max(r.minY, r.maxY),
	};
}

std::vector<size_t> UniqueValidIndices(const std::vector<size_t> &indices, size_t count) {
	std::vector<size_t> out;
	out.reserve(indices.size());
	std::vector<bool> seen(count, false);
	for (size_t idx : indices) {
		if (idx < count && !seen[idx]) {
			seen[idx] = true;
			out.push_back(idx);
		}
	}
	return out;
}

bool ParseStrictPositiveInt(const std::string &text, long long &outValue) {
	if (text.empty()) return false;
	long long value = 0;
	for (unsigned char ch : text) {
		if (ch < '0' || ch > '9') return false;
		if (value > (std::numeric_limits<long long>::max() - 9) / 10) return false;
		value = value * 10 + (ch - '0');
	}
	if (value <= 0) return false;
	outValue = value;
	return true;
}

bool ResolveHorizontalAxis(const std::vector<PinItem> &pins, const std::vector<size_t> &sel, RespaceAxis axis) {
	if (axis == RespaceAxis::Horizontal) return true;
	if (axis == RespaceAxis::Vertical) return false;
	float minX = pins[sel[0]].x, maxX = pins[sel[0]].x;
	float minY = pins[sel[0]].y, maxY = pins[sel[0]].y;
	for (size_t idx : sel) {
		minX = std::min(minX, pins[idx].x);
		maxX = std::max(maxX, pins[idx].x);
		minY = std::min(minY, pins[idx].y);
		maxY = std::max(maxY, pins[idx].y);
	}
	return (maxX - minX) >= (maxY - minY);
}

constexpr float kMoveEpsilon = 1e-4f;

} // namespace

float RadiusToDiameterMm(float radiusMils) {
	if (!std::isfinite(radiusMils) || radiusMils < 0.f) return 0.f;
	return radiusMils * 2.f * kMmPerMil;
}

float DiameterMmToRadiusMils(float diameterMm) {
	if (!std::isfinite(diameterMm)) return kMinPadRadiusMils;
	const float radiusMils = (diameterMm / kMmPerMil) * 0.5f;
	return std::clamp(radiusMils, kMinPadRadiusMils, kMaxPadRadiusMils);
}

Vec2 ViewTransform::BoardToScreen(Vec2 board) const {
	const float sx = side ? -1.f : 1.f;
	const float lx = sx * (board.x - viewCenter.x) * scale;
	const float ly = -(board.y - viewCenter.y) * scale;
	float rx = lx;
	float ry = ly;
	switch (rotation & 3) {
		case 0: rx = lx;  ry = ly;  break;
		case 1: rx = -ly; ry = lx;  break;
		case 2: rx = -lx; ry = -ly; break;
		default: rx = ly; ry = -lx; break;
	}
	return {canvasOrigin.x + canvasSize.x * 0.5f + rx,
	        canvasOrigin.y + canvasSize.y * 0.5f + ry};
}

Vec2 ViewTransform::ScreenToBoard(Vec2 screen) const {
	const float rx = screen.x - (canvasOrigin.x + canvasSize.x * 0.5f);
	const float ry = screen.y - (canvasOrigin.y + canvasSize.y * 0.5f);
	const Vec2 delta = ScreenDeltaToBoardDelta({rx, ry});
	return {viewCenter.x + delta.x, viewCenter.y + delta.y};
}

Vec2 ViewTransform::ScreenDeltaToBoardDelta(Vec2 screenDelta) const {
	float lx = screenDelta.x;
	float ly = screenDelta.y;
	switch (rotation & 3) {
		case 0: lx = screenDelta.x;  ly = screenDelta.y;  break;
		case 1: lx = screenDelta.y;  ly = -screenDelta.x; break;
		case 2: lx = -screenDelta.x; ly = -screenDelta.y; break;
		default: lx = -screenDelta.y; ly = screenDelta.x; break;
	}
	const float invScale = scale > 1e-6f ? (1.f / scale) : 1.f;
	const float sx = side ? -1.f : 1.f;
	return {lx * sx * invScale, -ly * invScale};
}

Vec2 ViewTransform::ScreenAxisToBoardDir(bool horizontalScreen) const {
	ViewTransform unit = *this;
	unit.scale = 1.f;
	return unit.ScreenDeltaToBoardDelta(horizontalScreen ? Vec2{1.f, 0.f} : Vec2{0.f, 1.f});
}

ViewTransform ViewTransform::Fit(const Rect &bodyBounds, const std::vector<PinItem> &pins,
                                 Vec2 canvasOrigin, Vec2 canvasSize, int side, int rotation,
                                 float zoom, Vec2 panBoard) {
	Rect bounds = NormalizeRect(bodyBounds);
	for (const auto &pin : pins) {
		if (!std::isfinite(pin.x) || !std::isfinite(pin.y)) continue;
		const float r = (std::isfinite(pin.radius) && pin.radius > 0.f) ? pin.radius : 0.f;
		bounds.minX = std::min(bounds.minX, pin.x - r);
		bounds.maxX = std::max(bounds.maxX, pin.x + r);
		bounds.minY = std::min(bounds.minY, pin.y - r);
		bounds.maxY = std::max(bounds.maxY, pin.y + r);
	}

	const float bw = std::max(1.f, bounds.Width());
	const float bh = std::max(1.f, bounds.Height());
	const float margin = std::max(bw, bh) * 0.25f + 20.f;
	const float viewW = bw + 2.f * margin;
	const float viewH = bh + 2.f * margin;

	const int rot = rotation & 3;
	const bool swapped = (rot & 1) != 0;
	const float screenSpanW = swapped ? viewH : viewW;
	const float screenSpanH = swapped ? viewW : viewH;

	const float safeW = std::max(1.f, canvasSize.x);
	const float safeH = std::max(1.f, canvasSize.y);
	const float clampedZoom = std::isfinite(zoom) ? std::clamp(zoom, kMinZoom, kMaxZoom) : 1.f;

	ViewTransform vt;
	vt.baseCenter = bounds.Center();
	vt.viewCenter = {vt.baseCenter.x + (std::isfinite(panBoard.x) ? panBoard.x : 0.f),
	                 vt.baseCenter.y + (std::isfinite(panBoard.y) ? panBoard.y : 0.f)};
	vt.canvasOrigin = canvasOrigin;
	vt.canvasSize = {safeW, safeH};
	vt.baseScale = std::min(safeW / screenSpanW, safeH / screenSpanH);
	vt.scale = vt.baseScale * clampedZoom;
	vt.side = side ? 1 : 0;
	vt.rotation = rot;
	return vt;
}

void ViewTransform::ZoomAt(const ViewTransform &current, Vec2 mouseScreen, float targetZoom,
                           float &inOutZoom, Vec2 &inOutPanBoard) {
	const float nextZoom = std::isfinite(targetZoom) ? std::clamp(targetZoom, kMinZoom, kMaxZoom) : inOutZoom;
	if (std::fabs(nextZoom - inOutZoom) < 1e-6f) return;

	const Vec2 boardBefore = current.ScreenToBoard(mouseScreen);
	ViewTransform next = current;
	next.scale = current.baseScale * nextZoom;
	const Vec2 boardAfter = next.ScreenToBoard(mouseScreen);

	inOutZoom = nextZoom;
	inOutPanBoard.x += boardBefore.x - boardAfter.x;
	inOutPanBoard.y += boardBefore.y - boardAfter.y;
}

int HitTestPin(const std::vector<PinItem> &pins, const ViewTransform &view, Vec2 mouseScreen, float minHitRadiusPx) {
	int bestIdx = -1;
	float bestDist2 = std::numeric_limits<float>::max();
	const float minR = std::max(1.f, minHitRadiusPx);
	for (size_t i = 0; i < pins.size(); ++i) {
		const Vec2 spos = view.BoardToScreen({pins[i].x, pins[i].y});
		const float rad = std::max(minR, pins[i].radius * view.scale);
		const float dx = mouseScreen.x - spos.x;
		const float dy = mouseScreen.y - spos.y;
		const float d2 = dx * dx + dy * dy;
		if (d2 <= rad * rad && d2 < bestDist2) {
			bestDist2 = d2;
			bestIdx = static_cast<int>(i);
		}
	}
	return bestIdx;
}

std::vector<size_t> PinsInScreenRect(const std::vector<PinItem> &pins, const ViewTransform &view,
                                     Vec2 cornerA, Vec2 cornerB) {
	const float minX = std::min(cornerA.x, cornerB.x);
	const float maxX = std::max(cornerA.x, cornerB.x);
	const float minY = std::min(cornerA.y, cornerB.y);
	const float maxY = std::max(cornerA.y, cornerB.y);
	std::vector<size_t> hits;
	for (size_t i = 0; i < pins.size(); ++i) {
		const Vec2 spos = view.BoardToScreen({pins[i].x, pins[i].y});
		if (spos.x >= minX && spos.x <= maxX && spos.y >= minY && spos.y <= maxY) {
			hits.push_back(i);
		}
	}
	return hits;
}

DragSnapResult SolveDragSnap(const std::vector<PinItem> &startPins, const std::vector<bool> &movingMask,
                             size_t anchorIndex, Vec2 rawDeltaBoard, Vec2 bodyCenter,
                             float snapDeltaMils, bool snapEnabled, bool snapVSym, bool snapHSym,
                             bool lockAxis) {
	DragSnapResult res;
	if (anchorIndex >= startPins.size()) return res;

	Vec2 delta = rawDeltaBoard;
	bool allowSnapX = snapEnabled && snapDeltaMils > 0.f;
	bool allowSnapY = snapEnabled && snapDeltaMils > 0.f;

	if (lockAxis) {
		if (std::fabs(delta.x) >= std::fabs(delta.y)) {
			delta.y = 0.f;
			allowSnapY = false;
		} else {
			delta.x = 0.f;
			allowSnapX = false;
		}
	}

	const Vec2 anchorStart{startPins[anchorIndex].x, startPins[anchorIndex].y};
	Vec2 candidate{anchorStart.x + delta.x, anchorStart.y + delta.y};

	float bestDistX = snapDeltaMils;
	float bestDistY = snapDeltaMils;

	auto considerX = [&](float targetX, bool isSym) {
		const float d = std::fabs(targetX - candidate.x);
		if (d < bestDistX) {
			bestDistX = d;
			res.snappedX = true;
			res.guideX = {0, targetX, isSym};
		}
	};
	auto considerY = [&](float targetY, bool isSym) {
		const float d = std::fabs(targetY - candidate.y);
		if (d < bestDistY) {
			bestDistY = d;
			res.snappedY = true;
			res.guideY = {1, targetY, isSym};
		}
	};

	if (allowSnapX || allowSnapY) {
		for (size_t i = 0; i < startPins.size(); ++i) {
			if (i == anchorIndex) continue;
			if (i < movingMask.size() && movingMask[i]) continue;
			if (allowSnapX) considerX(startPins[i].x, false);
			if (allowSnapY) considerY(startPins[i].y, false);
		}
		if (allowSnapX && snapVSym) considerX(bodyCenter.x, true);
		if (allowSnapY && snapHSym) considerY(bodyCenter.y, true);
	}

	if (res.snappedX) candidate.x = res.guideX.coord;
	if (res.snappedY) candidate.y = res.guideY.coord;

	res.delta = {candidate.x - anchorStart.x, candidate.y - anchorStart.y};
	return res;
}

bool AlignPins(std::vector<PinItem> &pins, const std::vector<size_t> &selectedIndices,
               AlignMode mode, int side, int rotation) {
	const auto sel = UniqueValidIndices(selectedIndices, pins.size());
	if (sel.size() < 2) return false;

	ViewTransform basis;
	basis.side = side ? 1 : 0;
	basis.rotation = rotation & 3;
	basis.scale = 1.f;

	const bool horizontalScreen = (mode == AlignMode::Left || mode == AlignMode::CenterH || mode == AlignMode::Right);
	const Vec2 dir = basis.ScreenAxisToBoardDir(horizontalScreen);
	const bool alignBoardX = std::fabs(dir.x) >= std::fabs(dir.y);
	const float sign = alignBoardX ? dir.x : dir.y;

	auto getCoord = [&](size_t idx) -> float & {
		return alignBoardX ? pins[idx].x : pins[idx].y;
	};

	float target = 0.f;
	const bool isCenter = (mode == AlignMode::CenterH || mode == AlignMode::CenterV);
	if (isCenter) {
		double sum = 0.0;
		for (size_t idx : sel) sum += getCoord(idx);
		target = static_cast<float>(sum / static_cast<double>(sel.size()));
	} else {
		const bool wantMinScreen = (mode == AlignMode::Left || mode == AlignMode::Top);
		const bool wantMinBoard = wantMinScreen ? (sign > 0.f) : (sign < 0.f);
		target = getCoord(sel[0]);
		for (size_t i = 1; i < sel.size(); ++i) {
			const float v = getCoord(sel[i]);
			target = wantMinBoard ? std::min(target, v) : std::max(target, v);
		}
	}

	bool changed = false;
	for (size_t idx : sel) {
		float &c = getCoord(idx);
		if (std::fabs(c - target) > kMoveEpsilon) changed = true;
		c = target;
	}
	return changed;
}

bool DistributePins(std::vector<PinItem> &pins, const std::vector<size_t> &selectedIndices, RespaceAxis axis) {
	auto sel = UniqueValidIndices(selectedIndices, pins.size());
	if (sel.size() < 3) return false;

	const bool horizontal = ResolveHorizontalAxis(pins, sel, axis);
	std::stable_sort(sel.begin(), sel.end(), [&](size_t a, size_t b) {
		const float pa = horizontal ? pins[a].x : pins[a].y;
		const float pb = horizontal ? pins[b].x : pins[b].y;
		if (pa != pb) return pa < pb;
		const float sa = horizontal ? pins[a].y : pins[a].x;
		const float sb = horizontal ? pins[b].y : pins[b].x;
		if (sa != sb) return sa < sb;
		return pins[a].originalNumber < pins[b].originalNumber;
	});

	const float first = horizontal ? pins[sel.front()].x : pins[sel.front()].y;
	const float last = horizontal ? pins[sel.back()].x : pins[sel.back()].y;
	const float step = (last - first) / static_cast<float>(sel.size() - 1);

	bool changed = false;
	for (size_t i = 1; i + 1 < sel.size(); ++i) {
		float &coord = horizontal ? pins[sel[i]].x : pins[sel[i]].y;
		const float next = first + step * static_cast<float>(i);
		if (std::fabs(coord - next) > kMoveEpsilon) changed = true;
		coord = next;
	}
	return changed;
}

bool RespacePins(std::vector<PinItem> &pins, const std::vector<size_t> &selectedIndices,
                 const Rect &bodyBounds, float pitchMils, RespaceAxis axis) {
	auto sel = UniqueValidIndices(selectedIndices, pins.size());
	if (sel.size() < 2 || !std::isfinite(pitchMils) || pitchMils <= 0.f) return false;

	const Rect body = NormalizeRect(bodyBounds);
	const bool horizontal = ResolveHorizontalAxis(pins, sel, axis);

	double sumX = 0.0, sumY = 0.0;
	for (size_t idx : sel) {
		sumX += pins[idx].x;
		sumY += pins[idx].y;
	}
	const float avgX = static_cast<float>(sumX / static_cast<double>(sel.size()));
	const float avgY = static_cast<float>(sumY / static_cast<double>(sel.size()));

	std::stable_sort(sel.begin(), sel.end(), [&](size_t a, size_t b) {
		const float pa = horizontal ? pins[a].x : pins[a].y;
		const float pb = horizontal ? pins[b].x : pins[b].y;
		if (pa != pb) return pa < pb;
		const float sa = horizontal ? pins[a].y : pins[a].x;
		const float sb = horizontal ? pins[b].y : pins[b].x;
		if (sa != sb) return sa < sb;
		return pins[a].originalNumber < pins[b].originalNumber;
	});

	const float bodyMin = horizontal ? body.minX : body.minY;
	const float bodyMax = horizontal ? body.maxX : body.maxY;
	const float maxSpan = std::max(0.f, bodyMax - bodyMin);
	const float effectivePitch = (maxSpan > 0.f)
	    ? std::min(pitchMils, maxSpan / static_cast<float>(sel.size() - 1))
	    : 0.f;
	const float span = static_cast<float>(sel.size() - 1) * effectivePitch;

	// Clamp the group center (not individual pins) so equal pitch is preserved inside the body.
	float center = horizontal ? avgX : avgY;
	if (maxSpan > 0.f) {
		const float minCenter = bodyMin + span * 0.5f;
		const float maxCenter = bodyMax - span * 0.5f;
		center = (minCenter <= maxCenter) ? std::clamp(center, minCenter, maxCenter)
		                                  : (bodyMin + bodyMax) * 0.5f;
	}
	const float start = center - span * 0.5f;

	bool changed = false;
	for (size_t i = 0; i < sel.size(); ++i) {
		const float nextX = horizontal ? (start + static_cast<float>(i) * effectivePitch) : avgX;
		const float nextY = horizontal ? avgY : (start + static_cast<float>(i) * effectivePitch);
		auto &p = pins[sel[i]];
		if (std::fabs(p.x - nextX) > kMoveEpsilon || std::fabs(p.y - nextY) > kMoveEpsilon)
			changed = true;
		p.x = nextX;
		p.y = nextY;
	}
	return changed;
}

bool SnapPinsToEdges(std::vector<PinItem> &pins, const std::vector<size_t> &targetIndices,
                     const Rect &bodyBounds, float paddingMils) {
	const auto targets = UniqueValidIndices(targetIndices, pins.size());
	if (targets.empty() || !std::isfinite(paddingMils)) return false;

	const Rect body = NormalizeRect(bodyBounds);
	const float pad = std::max(0.f, paddingMils);
	const float padX = std::min(pad, body.Width() * 0.5f);
	const float padY = std::min(pad, body.Height() * 0.5f);

	bool changed = false;
	for (size_t idx : targets) {
		auto &p = pins[idx];
		const float dL = std::fabs(p.x - body.minX);
		const float dR = std::fabs(body.maxX - p.x);
		const float dB = std::fabs(p.y - body.minY);
		const float dT = std::fabs(body.maxY - p.y);
		const float dMin = std::min({dL, dR, dB, dT});

		float nextX = p.x;
		float nextY = p.y;
		if (dMin == dL)      nextX = body.minX + padX;
		else if (dMin == dR) nextX = body.maxX - padX;
		else if (dMin == dB) nextY = body.minY + padY;
		else                 nextY = body.maxY - padY;

		if (std::fabs(p.x - nextX) > kMoveEpsilon || std::fabs(p.y - nextY) > kMoveEpsilon)
			changed = true;
		p.x = nextX;
		p.y = nextY;
	}
	return changed;
}

const char *GenerateGridPins(const Rect &bodyBounds, const GridParams &params,
                             const std::vector<std::string> &existingNumbers, bool replaceExisting,
                             std::vector<PinItem> &outPins) {
	outPins.clear();
	if (params.rows < 1 || params.cols < 1 || params.rows > kMaxGridDim || params.cols > kMaxGridDim)
		return "Rows and columns must be between 1 and 256.";
	const long long total = static_cast<long long>(params.rows) * static_cast<long long>(params.cols);
	if (total > kMaxGridPins)
		return "Grid cannot exceed 4,096 pins.";
	if (!std::isfinite(params.pitchMils) || params.pitchMils <= 0.f)
		return "Enter a positive pitch.";
	if (!std::isfinite(params.paddingMils) || params.paddingMils < 0.f)
		return "Enter a non-negative edge padding.";
	if (!std::isfinite(params.padDiameterMils) || params.padDiameterMils <= 0.f)
		return "Enter a positive pad diameter.";

	const Rect body = NormalizeRect(bodyBounds);
	const Vec2 center = body.Center();
	const float availW = std::max(0.f, body.Width() - 2.f * params.paddingMils);
	const float availH = std::max(0.f, body.Height() - 2.f * params.paddingMils);
	const float pitchX = (params.cols > 1) ? std::min(params.pitchMils, availW / static_cast<float>(params.cols - 1)) : 0.f;
	const float pitchY = (params.rows > 1) ? std::min(params.pitchMils, availH / static_cast<float>(params.rows - 1)) : 0.f;

	const float halfSpanX = static_cast<float>(params.cols - 1) * pitchX * 0.5f;
	const float halfSpanY = static_cast<float>(params.rows - 1) * pitchY * 0.5f;
	const float xDir = params.side ? -1.f : 1.f;
	const float radius = std::clamp(params.padDiameterMils * 0.5f, kMinPadRadiusMils, kMaxPadRadiusMils);

	std::unordered_set<std::string> used;
	long long nextNum = 1;
	if (!replaceExisting) {
		used.reserve(existingNumbers.size());
		long long maxExisting = 0;
		for (const auto &num : existingNumbers) {
			used.insert(num);
			long long parsed = 0;
			if (ParseStrictPositiveInt(num, parsed) && parsed > maxExisting)
				maxExisting = parsed;
		}
		nextNum = maxExisting + 1;
	}

	outPins.reserve(static_cast<size_t>(total));
	// Rows run visual top-to-bottom (descending board Y since board Y increases upward).
	// Columns run visual left-to-right as seen from the component's side.
	for (int r = 0; r < params.rows; ++r) {
		const float y = center.y + halfSpanY - static_cast<float>(r) * pitchY;
		for (int c = 0; c < params.cols; ++c) {
			const float localX = -halfSpanX + static_cast<float>(c) * pitchX;
			const float x = center.x + xDir * localX;
			std::string numStr;
			do {
				numStr = std::to_string(nextNum++);
			} while (!replaceExisting && used.count(numStr) != 0);
			if (!replaceExisting) used.insert(numStr);

			PinItem pin;
			pin.originalNumber = numStr;
			pin.displayName = numStr;
			pin.x = x;
			pin.y = y;
			pin.radius = radius;
			outPins.push_back(std::move(pin));
		}
	}
	return nullptr;
}

std::string JedecRowLabel(int row) {
	if (row < 0) return {};
	static constexpr char kLetters[] = "ABCDEFGHJKLMNPRTUVWY";
	static constexpr int kBase = sizeof(kLetters) - 1;
	std::string result;
	for (int index = row + 1; index > 0; index = (index - 1) / kBase)
		result.insert(result.begin(), kLetters[(index - 1) % kBase]);
	return result;
}

int ParseJedecRowLabel(const std::string &label) {
	if (label.empty()) return -1;
	static constexpr char kLetters[] = "ABCDEFGHJKLMNPRTUVWY";
	static constexpr int kBase = sizeof(kLetters) - 1;
	long long index = 0;
	for (unsigned char ch : label) {
		const char upper = static_cast<char>(std::toupper(ch));
		int pos = -1;
		for (int i = 0; i < kBase; ++i) {
			if (kLetters[i] == upper) { pos = i; break; }
		}
		if (pos < 0) return -1;
		if (index > (std::numeric_limits<int>::max() - kBase) / kBase) return -1;
		index = index * kBase + (pos + 1);
	}
	return static_cast<int>(index - 1);
}

bool ParseBgaBallName(const std::string &name, int &outRow, int &outCol) {
	if (name.size() < 2) return false;
	size_t split = 0;
	while (split < name.size() && std::isalpha(static_cast<unsigned char>(name[split]))) ++split;
	if (split == 0 || split == name.size()) return false;
	const int row = ParseJedecRowLabel(name.substr(0, split));
	if (row < 0) return false;
	long long col = 0;
	if (!ParseStrictPositiveInt(name.substr(split), col) || col > std::numeric_limits<int>::max())
		return false;
	outRow = row;
	outCol = static_cast<int>(col);
	return true;
}

BgaGridInfo DetectBgaGrid(const std::vector<PinItem> &pins, int side) {
	BgaGridInfo info;
	struct ParsedBall {
		int row = 0;
		int col = 1;
		float x = 0.f;
		float y = 0.f;
		float radius = 10.f;
	};

	std::vector<ParsedBall> balls;
	balls.reserve(pins.size());
	std::map<int, std::vector<ParsedBall>> byCol;
	std::map<int, std::vector<ParsedBall>> byRow;
	std::set<int> rowSet, colSet;
	std::vector<float> radii;

	for (const auto &p : pins) {
		if (!std::isfinite(p.x) || !std::isfinite(p.y)) continue;
		int row = 0, col = 0;
		if (!ParseBgaBallName(p.originalNumber, row, col)) continue;
		ParsedBall b{row, col, p.x, p.y, p.radius};
		balls.push_back(b);
		byCol[col].push_back(b);
		byRow[row].push_back(b);
		rowSet.insert(row);
		colSet.insert(col);
		if (std::isfinite(p.radius) && p.radius > 0.f) radii.push_back(p.radius);
	}
	if (balls.size() < 2) return info;

	double sumRowX = 0.0, sumRowY = 0.0;
	int rowPairs = 0;
	for (auto &entry : byCol) {
		auto &colBalls = entry.second;
		std::sort(colBalls.begin(), colBalls.end(), [](const ParsedBall &a, const ParsedBall &b) {
			return a.row < b.row;
		});
		for (size_t i = 0; i + 1 < colBalls.size(); ++i) {
			const int dr = colBalls[i + 1].row - colBalls[i].row;
			if (dr <= 0) continue;
			sumRowX += static_cast<double>(colBalls[i + 1].x - colBalls[i].x) / static_cast<double>(dr);
			sumRowY += static_cast<double>(colBalls[i + 1].y - colBalls[i].y) / static_cast<double>(dr);
			++rowPairs;
		}
	}

	double sumColX = 0.0, sumColY = 0.0;
	int colPairs = 0;
	for (auto &entry : byRow) {
		auto &rowBalls = entry.second;
		std::sort(rowBalls.begin(), rowBalls.end(), [](const ParsedBall &a, const ParsedBall &b) {
			return a.col < b.col;
		});
		for (size_t i = 0; i + 1 < rowBalls.size(); ++i) {
			const int dc = rowBalls[i + 1].col - rowBalls[i].col;
			if (dc <= 0) continue;
			sumColX += static_cast<double>(rowBalls[i + 1].x - rowBalls[i].x) / static_cast<double>(dc);
			sumColY += static_cast<double>(rowBalls[i + 1].y - rowBalls[i].y) / static_cast<double>(dc);
			++colPairs;
		}
	}

	if (rowPairs == 0 && colPairs == 0) return info;

	Vec2 rowStep{0.f, 0.f};
	Vec2 colStep{0.f, 0.f};
	if (rowPairs > 0) {
		rowStep = {static_cast<float>(sumRowX / rowPairs), static_cast<float>(sumRowY / rowPairs)};
	}
	if (colPairs > 0) {
		colStep = {static_cast<float>(sumColX / colPairs), static_cast<float>(sumColY / colPairs)};
	}
	// Top side is Y-up (rowStep is 90 deg CW from colStep); bottom side mirrors X, reversing chirality.
	const float orient = side ? -1.f : 1.f;
	if (rowPairs == 0) {
		rowStep = {orient * colStep.y, -orient * colStep.x};
	}
	if (colPairs == 0) {
		colStep = {-orient * rowStep.y, orient * rowStep.x};
	}

	if (std::hypot(rowStep.x, rowStep.y) <= 1e-3f || std::hypot(colStep.x, colStep.y) <= 1e-3f)
		return info;

	double originX = 0.0, originY = 0.0;
	for (const auto &b : balls) {
		originX += static_cast<double>(b.x) - static_cast<double>(b.row) * rowStep.x -
		           static_cast<double>(b.col - 1) * colStep.x;
		originY += static_cast<double>(b.y) - static_cast<double>(b.row) * rowStep.y -
		           static_cast<double>(b.col - 1) * colStep.y;
	}

	info.valid = true;
	info.minRow = *rowSet.begin();
	info.maxRow = *rowSet.rbegin();
	info.minCol = *colSet.begin();
	info.maxCol = *colSet.rbegin();
	info.origin = {static_cast<float>(originX / static_cast<double>(balls.size())),
	               static_cast<float>(originY / static_cast<double>(balls.size()))};
	info.rowStep = rowStep;
	info.colStep = colStep;
	info.populatedRows.assign(rowSet.begin(), rowSet.end());
	info.populatedCols.assign(colSet.begin(), colSet.end());
	if (!radii.empty()) {
		std::nth_element(radii.begin(), radii.begin() + radii.size() / 2, radii.end());
		info.ballRadius = std::clamp(radii[radii.size() / 2], kMinPadRadiusMils, kMaxPadRadiusMils);
	}
	return info;
}

const char *ExtendBgaGrid(const std::vector<PinItem> &existingPins, const Rect &bodyBounds,
                          const BgaExtendParams &params, BgaExtendResult &outResult) {
	outResult = BgaExtendResult{};
	const BgaGridInfo info = DetectBgaGrid(existingPins, params.side);
	if (!info.valid) return "Could not detect an existing BGA/FBGA pin grid.";

	if (params.targetRows < info.RowCount() || params.targetCols < info.ColCount())
		return "Target rows and columns must be at least the current grid size.";
	if (params.targetRows > kMaxGridDim || params.targetCols > kMaxGridDim)
		return "Rows and columns must be between 1 and 256.";
	const long long totalSites = static_cast<long long>(params.targetRows) * static_cast<long long>(params.targetCols);
	if (totalSites > kMaxGridPins)
		return "Grid cannot exceed 4,096 pins.";
	if (params.targetRows == info.RowCount() && params.targetCols == info.ColCount())
		return "Grid already has at least that many rows and columns.";

	std::unordered_set<std::string> existingNames;
	existingNames.reserve(existingPins.size());
	for (const auto &p : existingPins) existingNames.insert(p.originalNumber);

	const std::unordered_set<int> popRows(info.populatedRows.begin(), info.populatedRows.end());
	const std::unordered_set<int> popCols(info.populatedCols.begin(), info.populatedCols.end());

	for (int r = 0; r < params.targetRows; ++r) {
		const bool isNewRow = (r >= info.RowCount());
		const std::string rowLbl = JedecRowLabel(r);
		if (rowLbl.empty()) return "Could not generate JEDEC row label.";
		for (int c = 1; c <= params.targetCols; ++c) {
			const bool isNewCol = (c > info.ColCount());
			if (!isNewRow && !isNewCol) continue; // Keep existing area untouched.
			if (params.preserveBlankPattern) {
				if (isNewRow && !isNewCol && popCols.count(c) == 0) continue;
				if (isNewCol && !isNewRow && popRows.count(r) == 0) continue;
			}
			const std::string name = rowLbl + std::to_string(c);
			if (existingNames.count(name) != 0) continue;

			PinItem pin;
			pin.originalNumber = name;
			pin.displayName = name;
			pin.x = info.origin.x + static_cast<float>(r) * info.rowStep.x + static_cast<float>(c - 1) * info.colStep.x;
			pin.y = info.origin.y + static_cast<float>(r) * info.rowStep.y + static_cast<float>(c - 1) * info.colStep.y;
			pin.radius = info.ballRadius;
			outResult.addedPins.push_back(std::move(pin));
		}
	}

	if (outResult.addedPins.empty())
		return "No new pins to add.";

	if (params.recenterInBody) {
		float minX = std::numeric_limits<float>::max();
		float maxX = -std::numeric_limits<float>::max();
		float minY = std::numeric_limits<float>::max();
		float maxY = -std::numeric_limits<float>::max();
		auto include = [&](float x, float y) {
			if (!std::isfinite(x) || !std::isfinite(y)) return;
			minX = std::min(minX, x);
			maxX = std::max(maxX, x);
			minY = std::min(minY, y);
			maxY = std::max(maxY, y);
		};
		for (const auto &p : existingPins) include(p.x, p.y);
		for (const auto &p : outResult.addedPins) include(p.x, p.y);
		if (minX <= maxX && minY <= maxY) {
			const Vec2 bodyCenter = NormalizeRect(bodyBounds).Center();
			const Vec2 gridCenter{(minX + maxX) * 0.5f, (minY + maxY) * 0.5f};
			outResult.existingShift = {bodyCenter.x - gridCenter.x, bodyCenter.y - gridCenter.y};
			for (auto &p : outResult.addedPins) {
				p.x += outResult.existingShift.x;
				p.y += outResult.existingShift.y;
			}
		}
	}

	return nullptr;
}

const char *ApplyJedecPreset(const std::vector<PinItem> &existingPins, const Rect &bodyBounds,
                             const AddComponent::FbgaPreset &preset, int side,
                             bool replaceExisting, bool recenterInBody,
                             JedecPresetResult &outResult) {
	outResult = JedecPresetResult{};
	const Rect body = NormalizeRect(bodyBounds);

	if (!replaceExisting) {
		const BgaGridInfo info = DetectBgaGrid(existingPins, side);
		if (info.valid) {
			std::unordered_set<std::string> existingNames;
			existingNames.reserve(existingPins.size());
			for (const auto &p : existingPins) existingNames.insert(p.originalNumber);

			const bool hasBlankCols = preset.blankColStart > 0 && preset.blankColEnd >= preset.blankColStart;
			const bool hasBlankRows = preset.blankRowStart > 0 && preset.blankRowEnd >= preset.blankRowStart;

			for (int r = 0; r < preset.rows; ++r) {
				if (hasBlankRows && (r + 1) >= preset.blankRowStart && (r + 1) <= preset.blankRowEnd)
					continue;
				const std::string rowLbl = JedecRowLabel(r);
				if (rowLbl.empty()) return "Could not generate JEDEC row label.";
				for (int c = 1; c <= preset.cols; ++c) {
					if (hasBlankCols && c >= preset.blankColStart && c <= preset.blankColEnd)
						continue;
					const std::string name = rowLbl + std::to_string(c);
					if (existingNames.count(name) != 0) continue;

					PinItem pin;
					pin.originalNumber = name;
					pin.displayName = name;
					pin.x = info.origin.x + static_cast<float>(r) * info.rowStep.x + static_cast<float>(c - 1) * info.colStep.x;
					pin.y = info.origin.y + static_cast<float>(r) * info.rowStep.y + static_cast<float>(c - 1) * info.colStep.y;
					pin.radius = info.ballRadius;
					outResult.addedPins.push_back(std::move(pin));
				}
			}

			if (outResult.addedPins.empty())
				return "Component already has all balls from this preset.";

			if (recenterInBody) {
				float minX = std::numeric_limits<float>::max();
				float maxX = -std::numeric_limits<float>::max();
				float minY = std::numeric_limits<float>::max();
				float maxY = -std::numeric_limits<float>::max();
				auto include = [&](float x, float y) {
					if (!std::isfinite(x) || !std::isfinite(y)) return;
					minX = std::min(minX, x);
					maxX = std::max(maxX, x);
					minY = std::min(minY, y);
					maxY = std::max(maxY, y);
				};
				for (const auto &p : existingPins) include(p.x, p.y);
				for (const auto &p : outResult.addedPins) include(p.x, p.y);
				if (minX <= maxX && minY <= maxY) {
					const Vec2 bodyCenter = body.Center();
					const Vec2 gridCenter{(minX + maxX) * 0.5f, (minY + maxY) * 0.5f};
					outResult.existingShift = {bodyCenter.x - gridCenter.x, bodyCenter.y - gridCenter.y};
					for (auto &p : outResult.addedPins) {
						p.x += outResult.existingShift.x;
						p.y += outResult.existingShift.y;
					}
				}
			}
			outResult.replaced = false;
			return nullptr;
		}
	}

	AddComponent::ComponentDraft draft;
	draft.body.name = "PRESET";
	draft.body.side = side ? 1 : 0;
	AddComponent::ApplyFbgaPreset(draft, preset);

	AddComponent::ComponentFootprint fp;
	if (const char *err = AddComponent::BuildComponentFootprint(draft, fp))
		return err;

	std::unordered_set<std::string> existingNames;
	if (!replaceExisting) {
		existingNames.reserve(existingPins.size());
		for (const auto &p : existingPins) existingNames.insert(p.originalNumber);
	}

	const Vec2 center = body.Center();
	outResult.addedPins.reserve(fp.pads.size());
	for (const auto &pad : fp.pads) {
		if (!replaceExisting && existingNames.count(pad.number) != 0) continue;
		PinItem pin;
		pin.originalNumber = pad.number;
		pin.displayName = pad.number;
		pin.x = center.x + pad.x;
		pin.y = center.y + pad.y;
		pin.radius = pad.diameter;
		outResult.addedPins.push_back(std::move(pin));
	}
	if (outResult.addedPins.empty())
		return "Component already has all balls from this preset.";

	if (replaceExisting && !existingPins.empty()) {
		outResult.replaced = true;
		outResult.removedNumbers.reserve(existingPins.size());
		for (const auto &p : existingPins) outResult.removedNumbers.push_back(p.originalNumber);
	}
	return nullptr;
}

} // namespace FineTune
