#include "imgui/imgui.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <climits>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "vectorhulls.h"

float MinimumPadPitch(std::vector<ImVec2> points, float limit) {
	if (points.size() < 2) return limit;
	// Sweep along the longer axis (including single-row and single-column headers).
	ImVec2 lo = points.front(), hi = lo;
	for (const auto &p : points) {
		if (!std::isfinite(p.x) || !std::isfinite(p.y)) return 0.f;
		lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
		hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
	}
	if (hi.y - lo.y > hi.x - lo.x) for (auto &p : points) std::swap(p.x, p.y);
	std::sort(points.begin(), points.end(), [](ImVec2 a, ImVec2 b) {
		return a.x != b.x ? a.x < b.x : a.y < b.y;
	});
	for (size_t i = 0; i < points.size(); ++i) {
		for (size_t j = i + 1; j < points.size() && points[j].x - points[i].x < limit; ++j) {
			const float dy = points[j].y - points[i].y;
			if (std::abs(dy) < limit) limit = std::min(limit, std::hypot(points[j].x - points[i].x, dy));
		}
	}
	return limit;
}

void VHRotateV(double *px, double *py, double ox, double oy, double theta) {
	double tx, ty, ttx, tty;

	tx = *px - ox;
	ty = *py - oy;

	// With not a lot of parts on the boards, we can get away with using the
	// precision trig functions, might have to change to LUT based later.
	ttx = tx * cos(theta) - ty * sin(theta);
	tty = tx * sin(theta) + ty * cos(theta);

	*px = ttx + ox;
	*py = tty + oy;
}

ImVec2 VHRotateV(ImVec2 v, ImVec2 o, double theta) {
	double tx, ty, ttx, tty;

	tx = v.x - o.x;
	ty = v.y - o.y;

	// With not a lot of parts on the boards, we can get away with using the
	// precision trig functions, might have to change to LUT based later.
	ttx = tx * cos(theta) - ty * sin(theta);
	tty = tx * sin(theta) + ty * cos(theta);

	return ImVec2(ttx + o.x, tty + o.y);
}

ImVec2 VHRotateV(ImVec2 v, double theta) {
	double nx, ny;

	nx = v.x * cos(theta) - v.y * sin(theta);
	ny = v.x * sin(theta) + v.y * cos(theta);

	return ImVec2(nx, ny);
}

double VHAngleToX(ImVec2 a, ImVec2 b) {
	return atan2((b.y - a.y), (b.x - a.x));
}

std::array<ImVec2, 4> VHMBBCalculate(std::vector<ImVec2> hull, double psz) {
	std::array<ImVec2, 4> box;

	double mbAngle = 0, cumulative_angle = 0;
	double mbArea = DBL_MAX; // fake area to initialise
	ImVec2 mbb, mba, origin; // Box bottom left, box top right

	// Find the lowest hull point, if it's below the x-axis just bring it up to
	// compensate
	// NOTE: we're not modifying the actual hull point, just a copy
	origin.x = FLT_MAX;
	origin.y = FLT_MAX;

	// find bottom corner
	for (size_t i = 0; i < hull.size(); i++) {
		if (hull[i].y < origin.y) origin.y = hull[i].y;
		if (hull[i].x < origin.x) origin.x = hull[i].x;
	}

	// transpose
	for (size_t i = 0; i < hull.size(); i++) {
		hull[i].x -= origin.x;
		hull[i].y -= origin.y;
	}

	// rotate hull on each side and work out the smallest area
	for (size_t i = 0; i < hull.size(); i++) {
		int ni = i + 1;
		double area;

		ImVec2 current = hull[i];
		ImVec2 next    = hull[ni % hull.size()];

		double angle = VHAngleToX(current, next); // angle formed between current and next hull points;
		cumulative_angle += angle;

		double top, bot, left, right; // bounding rect limits
		top = right = -DBL_MAX;
		bot = left = DBL_MAX;

		for (size_t x = 0; x < hull.size(); x++) {
			ImVec2 rp = VHRotateV(hull[x], -angle);

			hull[x] = rp;

			if (rp.y > top) top     = rp.y;
			if (rp.y < bot) bot     = rp.y;
			if (rp.x > right) right = rp.x;
			if (rp.x < left) left   = rp.x;
		}
		area = (right - left) * (top - bot);

		if (area < mbArea) {
			mbArea  = area;
			mbAngle = cumulative_angle; // total angle we've had to rotate the board
			                            // to get to this orientation;
			mba = ImVec2(left, bot);
			mbb = ImVec2(right, top);
		}
	} // for all points on hull

	// expand by pin size
	mba.x -= psz;
	mba.y -= psz;
	mbb.x += psz;
	mbb.y += psz;

	// Form our rectangle, has to be all 4 points as it's a polygon now that'll be
	// rotated
	box[0] = VHRotateV(mba, +mbAngle);
	box[1] = VHRotateV(ImVec2(mbb.x, mba.y), +mbAngle);
	box[2] = VHRotateV(mbb, +mbAngle);
	box[3] = VHRotateV(ImVec2(mba.x, mbb.y), +mbAngle);

	// Transpose MBB back
	for (size_t i = 0; i < 4; i++) {
		box[i].x += origin.x;
		box[i].y += origin.y;
	}

	return box;
}

// To find orientation of ordered triplet (p, q, r).
// The function returns following values
// 0 --> p, q and r are colinear
// 1 --> Clockwise
// 2 --> Counterclockwise
int VHConvexHullOrientation(ImVec2 p, ImVec2 q, ImVec2 r) {
	const double val = (double(q.y) - p.y) * (double(r.x) - q.x) -
	                   (double(q.x) - p.x) * (double(r.y) - q.y);

	if (val == 0.0) return 0;   // colinear
	return (val > 0.0) ? 1 : 2; // clock or counterclock wise
}

std::vector<ImVec2> VHConvexHull(const std::vector<ImVec2> &points) {
	std::vector<ImVec2> hull;

	// There must be at least 3 points
	if (points.size() < 3) return hull;

	// Find the leftmost point
	int l = 0;
	for (size_t i = 1; i < points.size(); i++) {
		if (points[i].x < points[l].x) {
			l = i;
		}
	}

	// Start from leftmost point, keep moving counterclockwise
	// until reach the start point again.  This loop runs O(h)
	// times where h is number of points in result or output.
	int p = l, q;
	do {
		// Add current point to result
		//		hull[hpc] = CoordToScreen(points[p].x, points[p].y);
		hull.push_back({points[p].x, points[p].y});

		// Search for a point 'q' such that orientation(p, x,
		// q) is counterclockwise for all points 'x'. The idea
		// is to keep track of last visited most counterclock-
		// wise point in q. If any point 'i' is more counterclock-
		// wise than q, then update q.
		q = (p + 1) % points.size();
		for (size_t i = 0; i < points.size(); i++) {
			// If i is more counterclockwise than current q, then update q
			if (VHConvexHullOrientation(points[p], points[i], points[q]) == 2) {
				q = i;
			}
		}

		// Now q is the most counterclockwise with respect to p
		// Set p as q for next iteration, so that q is added to
		// result 'hull'
		p = q;

	} while ((p != l) && (hull.size() < points.size())); // While we don't come to first point

	return hull;
}

int VHTightenHull(ImVec2 hull[], int n, double threshold) {
	if (n < 3) return n > 0 ? n : 0;

	// Mark vertices whose turn angle is below threshold without mutating hull[] mid-pass.
	std::vector<bool> keep(static_cast<size_t>(n), true);
	for (int i = 0; i < n; i++) {
		const ImVec2 &a = hull[i];
		const ImVec2 &b = hull[(i + 1) % n];
		const ImVec2 &c = hull[(i + 2) % n];

		const double a1 = VHAngleToX(a, b);
		const double a2 = VHAngleToX(b, c);
		double ad = std::fabs(a1 - a2);
		if (ad > M_PI) ad = 2.0 * M_PI - ad;

		if (ad < threshold) {
			keep[static_cast<size_t>((i + 1) % n)] = false;
		}
	}

	int output_index = 0;
	for (int i = 0; i < n; i++) {
		if (!keep[static_cast<size_t>(i)]) continue;
		if (output_index > 0 &&
		    hull[output_index - 1].x == hull[i].x &&
		    hull[output_index - 1].y == hull[i].y) {
			continue;
		}
		hull[output_index++] = hull[i];
	}
	if (output_index > 1 &&
	    hull[output_index - 1].x == hull[0].x &&
	    hull[output_index - 1].y == hull[0].y) {
		--output_index;
	}

	return output_index;
}

bool GetIntersection(ImVec2 p0, ImVec2 p1, ImVec2 p2, ImVec2 p3, ImVec2 *i) {
	const double s1x = double(p1.x) - p0.x;
	const double s1y = double(p1.y) - p0.y;
	const double s2x = double(p3.x) - p2.x;
	const double s2y = double(p3.y) - p2.y;
	const double denom = -s2x * s1y + s1x * s2y;
	if (denom == 0.0) return false;

	const double s = (-s1y * (double(p0.x) - p2.x) + s1x * (double(p0.y) - p2.y)) / denom;
	const double t = ( s2x * (double(p0.y) - p2.y) - s2y * (double(p0.x) - p2.x)) / denom;

	if (s >= 0.0 && s <= 1.0 && t >= 0.0 && t <= 1.0) {
		// Collision detected
		if (i) {
			i->x = static_cast<float>(p0.x + (t * s1x));
			i->y = static_cast<float>(p0.y + (t * s1y));
		}
		return true;
	}

	return false; // No collision
}
