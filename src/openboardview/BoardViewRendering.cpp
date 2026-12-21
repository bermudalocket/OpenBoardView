#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "NetColor.h"
#include "Board.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "annotations.h"
#include "utils.h"
#include "vectorhulls.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

// Draw channels share a vertex buffer. Scaling the emitted alpha also covers
// text, anti-aliased edges and package markings drawn in different channels.
static void DimComponentVertices(ImDrawList *draw, int firstVertex) {
	for (int i = firstVertex; i < draw->VtxBuffer.Size; ++i) {
		ImU32 &color = draw->VtxBuffer[i].col;
		const ImU32 alpha = (color & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
		color = (color & ~IM_COL32_A_MASK) | ((alpha / 5) << IM_COL32_A_SHIFT);
	}
}

static void AddCenteredRotatedText(ImDrawList *draw, ImFont *font, float fontSize, ImVec2 center,
	                              ImU32 color, const char *text, float angle) {
	ImVec2 size = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
	ImVec2 pos(center.x - size.x * 0.5f, center.y - size.y * 0.5f);
	int firstVertex = draw->VtxBuffer.Size;
	draw->AddText(font, fontSize, pos, color, text);
	float c = cosf(angle), s = sinf(angle);
	for (int i = firstVertex; i < draw->VtxBuffer.Size; ++i) {
		ImDrawVert &v = draw->VtxBuffer[i];
		float x = v.pos.x - center.x;
		float y = v.pos.y - center.y;
		v.pos.x = center.x + x * c - y * s;
		v.pos.y = center.y + x * s + y * c;
	}
}

static void SetDatasheetTooltipWidth(const std::string *description) {
	if (!description || description->empty()) return;
	const float maxWidth = std::max(DPIF(120.f), std::min(DPIF(700.f), ImGui::GetIO().DisplaySize.x - DPIF(32.f)));
	const float textWidth = ImGui::CalcTextSize(description->c_str()).x + DPIF(32.f);
	if (textWidth > DPIF(260.f))
		ImGui::SetNextWindowSize(ImVec2(std::min(textWidth, maxWidth), 0.f), ImGuiCond_Always);
}

void BoardView::OutlineGenFillDraw(ImDrawList *draw, int ydelta, double thickness = 1.0f) {

	auto io = ImGui::GetIO();
	std::vector<ImVec2> scanhits;
	static ImVec2 min, max; // board min/max points
	                        //	double steps = 500;
	double vdelta;
	double y, ystart, yend;

	if (!config.boardFill || config.slowCPU) return;
	if (!m_file) return;

	scanhits.reserve(20);

	draw->ChannelsSetCurrent(kChannelFill);

	// find the orthagonal bounding box
	// probably can put this as a predefined
	if (!boardMinMaxDone) {
		min.x = min.y = 100000000000;
		max.x = max.y = -100000000000;
		for (auto &p : m_board->OutlinePoints()) {
			if (p->x < min.x) min.x = p->x;
			if (p->y < min.y) min.y = p->y;
			if (p->x > max.x) max.x = p->x;
			if (p->y > max.y) max.y = p->y;
		}
		for (auto &s: m_board->OutlineSegments()) {
			if (s.first.x < min.x) min.x = s.first.x;
			if (s.second.x < min.x) min.x = s.second.x;
			if (s.first.y < min.y) min.y = s.first.y;
			if (s.second.y < min.y) min.y = s.second.y;
			if (s.first.x > max.x) max.x = s.first.x;
			if (s.second.x > max.x) max.x = s.second.x;
			if (s.first.y > max.y) max.y = s.first.y;
			if (s.second.y > max.y) max.y = s.second.y;
		}
		boardMinMaxDone = true;
	}

	// Get the viewport limits, so we don't waste time scanning what we don't need
	ImVec2 vpa = ScreenToCoord(0, 0);
	ImVec2 vpb = ScreenToCoord(io.DisplaySize.x, io.DisplaySize.y);

	if (vpa.y > vpb.y) {
		ystart = vpb.y;
		yend   = vpa.y;
	} else {
		ystart = vpa.y;
		yend   = vpb.y;
	}

	if (ystart < min.y) ystart = min.y;
	if (yend > max.y) yend = max.y;

	//	vdelta = (ystart - yend) / steps;

	vdelta = ydelta / m_scale;

	/*
	 * Go through each scan line
	 */
	y = ystart;
	while (y < yend) {

		scanhits.resize(0);
		// scan outline segments to see if any intersect with our horizontal scan line

		/*
		 * While we haven't yet exhausted possible scan hits
		 */

		{

			int jump = 1;
			Point fp;

			auto &outline_points = m_board->OutlinePoints();

			// set our initial draw point, so we can detect when we encounter it again
			if (!outline_points.empty()) {
				fp = *outline_points[0];

				for (size_t i = 0; i < outline_points.size() - 1; i++) {
					Point &pa = *outline_points[i];
					Point &pb = *outline_points[i + 1];

					// jump double/dud points
					if (pa.x == pb.x && pa.y == pb.y) continue;

					// if we encounter our hull/poly start point, then we've now created the
					// closed
					// hull, jump the next segment and reset the first-point
					if ((!jump) && (fp.x == pb.x) && (fp.y == pb.y)) {
						if (i < outline_points.size() - 2) {
							fp   = *outline_points[i + 2];
							jump = 1;
							i++;
						}
					} else {
						jump = 0;
					}

					// test to see if this segment makes the scan-cut.
					if ((pa.y > pb.y && y < pa.y && y > pb.y) || (pa.y < pb.y && y > pa.y && y < pb.y)) {
						ImVec2 intersect;

						intersect.y = y;
						if (pa.x == pb.x)
							intersect.x = pa.x;
						else
							intersect.x = (pb.x - pa.x) / (pb.y - pa.y) * (y - pa.y) + pa.x;
						scanhits.push_back(intersect);
					}
				} // if we did get an intersection
			}

			for (auto &s: m_board->OutlineSegments()) {
				auto pa = s.first;
				auto pb = s.second;

				// jump double/dud segments
				if (pa.x == pb.x && pa.y == pb.y) continue;

				// test to see if this segment makes the scan-cut.
				if ((pa.y > pb.y && y < pa.y && y > pb.y) || (pa.y < pb.y && y > pa.y && y < pb.y)) {
					ImVec2 intersect;

					intersect.y = y;
					if (pa.x == pb.x)
						intersect.x = pa.x;
					else
						intersect.x = (pb.x - pa.x) / (pb.y - pa.y) * (y - pa.y) + pa.x;
					scanhits.push_back(intersect);
				}
			}

			sort(scanhits.begin(), scanhits.end(), [](ImVec2 const &a, ImVec2 const &b) { return a.x < b.x; });
			// Some boards contain duplicate outline segments (possibly with points swapped) that generate duplicate intersections
			// which interferes with the process of generating alterating segments for the scanlines, so remove duplicates.
			scanhits.erase(std::unique(scanhits.begin(), scanhits.end(), [](const ImVec2 &a, const ImVec2 &b) {return a.x == b.x && a.y == b.y;}), scanhits.end());

			// now finally generate the lines.
			{
				int i = 0;
				int l = scanhits.size() - 1;
				for (i = 0; i < l; i += 2) {
					draw->AddLine(
					    CoordToScreen(scanhits[i].x, y), CoordToScreen(scanhits[i + 1].x, y), m_colors.boardFillColor, thickness);
				}
			}
		}
		y += vdelta;
	} // for each scan line
}

void BoardView::DrawDiamond(ImDrawList *draw, ImVec2 c, double r, uint32_t color) {
	ImVec2 dia[4];

	dia[0] = ImVec2(c.x, c.y - r);
	dia[1] = ImVec2(c.x + r, c.y);
	dia[2] = ImVec2(c.x, c.y + r);
	dia[3] = ImVec2(c.x - r, c.y);

	draw->AddPolyline(dia, 4, color, true, 1.0f);
}

void BoardView::DrawHex(ImDrawList *draw, ImVec2 c, double r, uint32_t color) {
	double da, db;
	ImVec2 hex[6];

	da = r * 0.5;         // cos(60')
	db = r * 0.866025404; // sin(60')

	hex[0] = ImVec2(c.x - r, c.y);
	hex[1] = ImVec2(c.x - da, c.y - db);
	hex[2] = ImVec2(c.x + da, c.y - db);
	hex[3] = ImVec2(c.x + r, c.y);
	hex[4] = ImVec2(c.x + da, c.y + db);
	hex[5] = ImVec2(c.x - da, c.y + db);

	draw->AddPolyline(hex, 6, color, true, 1.0f);
}

void BoardView::DrawOutlineSegments(ImDrawList *draw) {
	const auto &segments = m_board->OutlineSegments();

	draw->ChannelsSetCurrent(kChannelPolylines);

	for (auto &segment: segments) {
		ImVec2 spa = CoordToScreen(segment.first.x, segment.first.y);
		ImVec2 spb = CoordToScreen(segment.second.x, segment.second.y);

		/*
		 * If we have a pin selected, we mask off the colour to shade out
		 * things and make it easier to see associated pins/points
		 */
		if ((config.pinSelectMasks) && (m_pinSelected || m_pinHighlighted.size())) {
			draw->AddLine(spa, spb, (m_colors.boardOutlineColor & m_colors.selectedMaskOutline) | m_colors.orMaskOutline, m_colors.boardOutlineThickness);
		} else {
			draw->AddLine(spa, spb, m_colors.boardOutlineColor, m_colors.boardOutlineThickness);
		}
	}
}

void BoardView::DrawOutlinePoints(ImDrawList *draw) {
	int jump = 1;
	Point fp;

	auto &outline = m_board->OutlinePoints();
	if (outline.size() < 1) { // Nothing to draw
		return;
	}

	draw->ChannelsSetCurrent(kChannelPolylines);

	// set our initial draw point, so we can detect when we encounter it again
	fp = *outline[0];

	draw->PathClear();
	for (size_t i = 0; i < outline.size() - 1; i++) {
		Point &pa = *outline[i];
		Point &pb = *outline[i + 1];

		// jump double/dud points
		if (pa.x == pb.x && pa.y == pb.y) continue;

		// if we encounter our hull/poly start point, then we've now created the
		// closed
		// hull, jump the next segment and reset the first-point
		if ((!jump) && (fp.x == pb.x) && (fp.y == pb.y)) {
			if (i < outline.size() - 2) {
				fp   = *outline[i + 2];
				jump = 1;
				i++;
			}
		} else {
			jump = 0;
		}

		ImVec2 spa = CoordToScreen(pa.x, pa.y);
		ImVec2 spb = CoordToScreen(pb.x, pb.y);

		/*
		 * If we have a pin selected, we mask off the colour to shade out
		 * things and make it easier to see associated pins/points
		 */
		if ((config.pinSelectMasks) && (m_pinSelected || m_pinHighlighted.size())) {
			draw->AddLine(spa, spb, (m_colors.boardOutlineColor & m_colors.selectedMaskOutline) | m_colors.orMaskOutline, m_colors.boardOutlineThickness);
		} else {
			draw->AddLine(spa, spb, m_colors.boardOutlineColor, m_colors.boardOutlineThickness);
		}
	} // for
}

void BoardView::DrawOutline(ImDrawList *draw) {
	DrawOutlineSegments(draw);
	DrawOutlinePoints(draw);
}

static void DrawDashedLine(ImDrawList *draw, ImVec2 a, ImVec2 b, ImU32 col, float thickness,
                           float dash_len = 8.0f, float gap_len = 6.0f, double offset = 0.0) {
	const double dx = double(b.x) - a.x, dy = double(b.y) - a.y;
	const double total = std::hypot(dx, dy);
	if (total < 1.0 || !std::isfinite(total)) return;
	const double nx = dx / total, ny = dy / total;
	// Limit emitted dashes to the visible span, keeping their phase anchored at a.
	double begin = 0.0, end = total;
	const auto clipAxis = [&](double start, double direction, double low, double high) {
		if (direction == 0.0) return start >= low && start <= high;
		double near = (low - start) / direction, far = (high - start) / direction;
		if (far < near) std::swap(near, far);
		begin = std::max(begin, near);
		end = std::min(end, far);
		return begin < end;
	};
	const auto low = draw->GetClipRectMin(), high = draw->GetClipRectMax();
	const float margin = thickness + 2.f;
	if (!clipAxis(a.x, nx, low.x - margin, high.x + margin) ||
	    !clipAxis(a.y, ny, low.y - margin, high.y + margin)) return;
	const double period = dash_len + gap_len;
	const double phase = std::fmod(offset + begin, period);
	const auto point = [&](double t) {
		return ImVec2(float(a.x + nx * begin + nx * t), float(a.y + ny * begin + ny * t));
	};
	for (double dash = -phase, span = end - begin; dash < span; dash += period) {
		const double first = std::max(0.0, dash), last = std::min(span, dash + dash_len);
		if (last > first) draw->AddLine(point(first), point(last), col, thickness);
	}
}

static constexpr ImU32 kPadConnectionColor = IM_COL32(72, 214, 220, 235);

namespace {
struct PadConnectionObstacle {
	ImRect bounds;
	const Component *component;
	const Pin *pad;
};

std::vector<PadConnectionObstacle> CollectPadConnectionObstacles(BoardView &view, const ImDrawList &draw) {
	ImRect visible(draw.GetClipRectMin(), draw.GetClipRectMax());
	visible.Expand(DPIF(32.f));
	const float clearance = DPIF(3.f);
	std::vector<PadConnectionObstacle> obstacles;
	for (const auto &part : view.m_board->Components()) {
		if (!view.ComponentIsPresentInActiveRevision(part.get())) continue;
		ImRect body(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
		if (!part->is_dummy() && (part->board_side == view.m_current_side || part->board_side == kBoardSideBoth ||
		    view.PartIsHighlighted(part)) && view.ComponentOutlineIsValid(*part)) {
			for (const auto &point : view.ComponentDisplayOutline(*part))
				body.Add(view.CoordToScreen(point.x, point.y));
			body.Expand(clearance);
			if (body.Overlaps(visible)) obstacles.push_back({body, part.get(), nullptr});
		}
		const float testPadSize = view.DefaultTestPadOutlineSize(*part);
		for (const auto &pad : part->pins) {
			if (pad->board_side != view.m_current_side && pad->board_side != kBoardSideBoth) continue;
			const float radius = (testPadSize > 0.f ? testPadSize * 0.5f : pad->diameter) * view.m_scale + clearance;
			if (!(radius > 0.f) || !std::isfinite(radius)) continue;
			const auto center = view.CoordToScreen(pad->position.x, pad->position.y);
			const ImRect bounds(center.x - radius, center.y - radius, center.x + radius, center.y + radius);
			if (bounds.Overlaps(visible) && !body.Contains(bounds)) obstacles.push_back({bounds, nullptr, pad.get()});
		}
	}
	return obstacles;
}

// Find the first intersection with a padded footprint or pad along a segment.
size_t FirstPadConnectionObstacle(const std::vector<PadConnectionObstacle> &obstacles,
                                  const Component *source, const Component *target,
                                  const Pin *first, const Pin *second, ImVec2 a, ImVec2 b, double &entry) {
	const ImRect span(std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
	const double dx = double(b.x) - a.x, dy = double(b.y) - a.y;
	size_t hit = obstacles.size();
	entry = 1.0;
	for (size_t i = 0; i < obstacles.size(); ++i) {
		const auto &obstacle = obstacles[i];
		if (obstacle.component ? (obstacle.component == source || obstacle.component == target)
		                       : (obstacle.pad == first || obstacle.pad == second)) continue;
		const auto &box = obstacle.bounds;
		if (span.Max.x < box.Min.x || span.Min.x > box.Max.x || span.Max.y < box.Min.y || span.Min.y > box.Max.y) continue;
		double near = 0.0, far = entry;
		const auto clip = [&](double start, double delta, double low, double high) {
			if (delta == 0.0) return true; // The span test already checked this axis.
			double enter = (low - start) / delta, leave = (high - start) / delta;
			if (leave < enter) std::swap(enter, leave);
			near = std::max(near, enter);
			far = std::min(far, leave);
			return near <= far;
		};
		if (clip(a.x, dx, box.Min.x, box.Max.x) && clip(a.y, dy, box.Min.y, box.Max.y)) {
			entry = near;
			hit = i;
			if (entry == 0.0) break;
		}
	}
	return hit;
}

struct PadRoutePoint {
	ImVec2 position;
	double remaining;
	double distance = INFINITY;
	size_t parent = 0;
	size_t checked = 0;
	PadRoutePoint(ImVec2 point, ImVec2 goal)
	    : position(point), remaining(std::hypot(double(point.x) - goal.x, double(point.y) - goal.y)) {}
};

// Discover corners only when a candidate segment meets an obstacle. Keeping the
// search bounded also limits the work while the preview follows the cursor.
std::vector<ImVec2> FindPadConnectionRoute(const std::vector<PadConnectionObstacle> &obstacles,
                                          const Pin *first, const Pin *second, ImVec2 start, ImVec2 goal) {
	const auto source = first->GetComponent();
	const auto target = second ? second->GetComponent() : nullptr;
	const auto blocker = [&](ImVec2 a, ImVec2 b, double &entry) {
		return FirstPadConnectionObstacle(obstacles, source.get(), target.get(), first, second, a, b, entry);
	};
	double entry;
	if (blocker(start, goal, entry) == obstacles.size()) return {start, goal};
	if (entry == 0.0) return {};
	blocker(goal, start, entry);
	if (entry == 0.0) return {};

	constexpr size_t maxPoints = 98;
	std::vector<PadRoutePoint> points;
	points.reserve(maxPoints);
	points.emplace_back(start, goal);
	points.emplace_back(goal, goal);
	points.front().distance = 0.0;
	std::vector<bool> visited(obstacles.size());
	for (size_t iteration = 0; iteration < maxPoints * 2; ++iteration) {
		size_t next = points.size();
		double best = INFINITY;
		for (size_t i = 0; i < points.size(); ++i) {
			const auto &point = points[i];
			const double estimate = point.distance + point.remaining;
			if ((i == 1 || point.checked < points.size()) && estimate < best) {
				best = estimate;
				next = i;
			}
		}
		if (next == points.size()) break;
		if (next == 1) {
			std::vector<ImVec2> route;
			for (size_t i = next; i != 0; i = points[i].parent) route.push_back(points[i].position);
			route.push_back(start);
			std::reverse(route.begin(), route.end());
			return route;
		}
		auto &from = points[next];
		while (from.checked < points.size()) {
			const size_t candidate = from.checked++;
			auto &to = points[candidate];
			const double distance = from.distance + std::hypot(double(from.position.x) - to.position.x,
			                                                   double(from.position.y) - to.position.y);
			if (distance >= to.distance) continue;
			const size_t hit = blocker(from.position, to.position, entry);
			if (hit == obstacles.size()) {
				to.distance = distance;
				to.parent = next;
				to.checked = 0;
			} else if (!visited[hit] && points.size() + 4 <= maxPoints) {
				visited[hit] = true;
				auto box = obstacles[hit].bounds;
				box.Expand(0.5f);
				for (const auto &corner : {box.GetTL(), box.GetTR(), box.GetBR(), box.GetBL()})
					points.emplace_back(corner, goal);
			}
		}
	}
	return {};
}

void DrawRoutedPadConnection(ImDrawList *draw, const std::vector<PadConnectionObstacle> &obstacles,
                             const Pin *first, const Pin *second, ImVec2 a, ImVec2 b, ImU32 color) {
	if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y)) return;
	const float thickness = DPIF(1.5f), dash = DPIF(7.f), gap = DPIF(4.f);
	const auto route = FindPadConnectionRoute(obstacles, first, second, a, b);
	if (!route.empty()) {
		double offset = 0.0;
		for (size_t i = 1; i < route.size(); ++i) {
			const auto &start = route[i - 1], &end = route[i];
			DrawDashedLine(draw, start, end, color, thickness, dash, gap, offset);
			offset += std::hypot(double(end.x) - start.x, double(end.y) - start.y);
		}
		return;
	}

	// Overlapping footprints can enclose an endpoint. Show only the unobstructed ends.
	const auto source = first->GetComponent();
	const auto target = second ? second->GetComponent() : nullptr;
	const auto drawEnd = [&](ImVec2 start, ImVec2 end) {
		double entry;
		FirstPadConnectionObstacle(obstacles, source.get(), target.get(), first, second, start, end, entry);
		const ImVec2 stop(float(start.x + (double(end.x) - start.x) * entry),
		                  float(start.y + (double(end.y) - start.y) * entry));
		DrawDashedLine(draw, start, stop, color, thickness, dash, gap);
	};
	drawEnd(a, b);
	if (second) drawEnd(b, a);
}
} // namespace

void BoardView::DrawPadConnections(ImDrawList *draw) {
	if (m_boardState.padConnections.empty()) return;
	std::map<BoardState::PadIdentity, const Pin *> endpoints;
	for (const auto &connection : m_boardState.padConnections) {
		endpoints.emplace(connection.first, nullptr);
		endpoints.emplace(connection.second, nullptr);
	}
	// Look up live pads so moves, side changes and edit undo use current geometry.
	for (const auto &pin : m_board->Pins()) {
		const auto owner = pin->GetComponent();
		if (!owner) continue;
		const auto endpoint = endpoints.find(PadIdentityFor(*pin, *owner));
		if (endpoint != endpoints.end() && ComponentIsPresentInActiveRevision(owner.get()))
			endpoint->second = pin.get();
	}
	const auto obstacles = CollectPadConnectionObstacles(*this, *draw);
	draw->ChannelsSetCurrent(kChannelPins);
	for (const auto &connection : m_boardState.padConnections) {
		const Pin *first = endpoints.at(connection.first);
		const Pin *second = endpoints.at(connection.second);
		if (!first || !second) continue;
		const bool firstVisible = first->board_side == m_current_side || first->board_side == kBoardSideBoth;
		const bool secondVisible = second->board_side == m_current_side || second->board_side == kBoardSideBoth;
		if (!firstVisible && !secondVisible) continue;
		const auto a = CoordToScreen(first->position.x, first->position.y);
		const auto b = CoordToScreen(second->position.x, second->position.y);
		const ImU32 farColor = IM_COL32(72, 214, 220, 135);
		const float radius = DPIF(5.f);
		DrawRoutedPadConnection(draw, obstacles, first, second, a, b,
		                        firstVisible && secondVisible ? kPadConnectionColor : farColor);
		if (IsVisibleScreen(a.x, a.y, radius))
			draw->AddCircle(a, radius, firstVisible ? kPadConnectionColor : farColor, 0, DPIF(1.5f));
		if (IsVisibleScreen(b.x, b.y, radius))
			draw->AddCircle(b, radius, secondVisible ? kPadConnectionColor : farColor, 0, DPIF(1.5f));
	}
}

void BoardView::DrawPadConnectionPreview(ImDrawList *draw) {
	if (!m_padConnectionStart || !ImGui::IsWindowHovered()) return;
	const auto &position = m_padConnectionStart->position;
	const auto source = CoordToScreen(position.x, position.y);
	const float radius = DPIF(5.f);
	const auto cursor = ImGui::GetMousePos();
	const auto targetPad = FindPinAt(ScreenToCoord(cursor.x, cursor.y));
	const auto target = targetPad ? CoordToScreen(targetPad->position.x, targetPad->position.y) : cursor;
	const auto obstacles = CollectPadConnectionObstacles(*this, *draw);
	DrawRoutedPadConnection(draw, obstacles, m_padConnectionStart.get(), targetPad.get(), source, target, kPadConnectionColor);
	if (IsVisibleScreen(source.x, source.y, radius))
		draw->AddCircle(source, radius, kPadConnectionColor, 0, DPIF(1.5f));
}

void BoardView::DrawNetWeb(ImDrawList *draw) {
	if (!config.showNetWeb) return;

	/*
	 * Some nets we don't bother showing, because they're not relevant or
	 * produce too many results (such as ground!)
	 */
	if (m_pinSelected->type == Pin::kPinTypeNotConnected) return;
	if (m_pinSelected->type == Pin::kPinTypeUnkown) return;
	if (!m_pinSelected->net || m_pinSelected->net->is_ground) return;
	// Avoid drawing a web into the unconnected-net catch-all (potentially thousands of pins)
	if (m_pinSelected->net->name.rfind("UNCONNECTED", 0) == 0) return;

	ImVec2 src = CoordToScreen(m_pinSelected->position.x, m_pinSelected->position.y);
	struct OffscreenPin {
		ImVec2 edgePoint;
		ImVec2 direction;
		std::string label;
		uint32_t color;
		int edge; // left, right, top, bottom
	};
	std::vector<OffscreenPin> offscreenPins;
	ImVec2 clipMin = draw->GetClipRectMin();
	ImVec2 clipMax = draw->GetClipRectMax();
	float inset = DPIF(12.f);
	float left = clipMin.x + inset, right = clipMax.x - inset;
	float top = clipMin.y + inset, bottom = clipMax.y - inset;

	const auto *net = m_pinSelected->net;
	uint32_t netWebColor = m_colors.pinNetWebColor;
	if (!m_boardState.netColors.empty()) {
		auto cit = m_boardState.netColors.find(net->original_name);
		if (cit != m_boardState.netColors.end() && cit->second != 0u) {
			netWebColor = RingColorForNetColor(cit->second);
		}
	}
	for (const auto &p : net->pins) {
		if (p->net != net) continue;
		const auto component = p->GetComponent();
		if (!component || !ComponentIsPresentInActiveRevision(component.get())) continue;
		uint32_t col = netWebColor;
		if (!BoardElementIsVisible(component)) {
			col = m_colors.pinNetWebOSColor;
			draw->AddCircle(CoordToScreen(p->position.x, p->position.y), p->diameter * m_scale, col, 16);
		}

		ImVec2 dst = CoordToScreen(p->position.x, p->position.y);
		if (p != m_pinSelected && (dst.x < left || dst.x > right || dst.y < top || dst.y > bottom)) {
			float dx = dst.x - src.x, dy = dst.y - src.y;
			float t = 1.f;
			int edge = -1;
			if (dx < 0.f && src.x > left) { float candidate = (left - src.x) / dx; if (candidate < t) { t = candidate; edge = 0; } }
			if (dx > 0.f && src.x < right) { float candidate = (right - src.x) / dx; if (candidate < t) { t = candidate; edge = 1; } }
			if (dy < 0.f && src.y > top) { float candidate = (top - src.y) / dy; if (candidate < t) { t = candidate; edge = 2; } }
			if (dy > 0.f && src.y < bottom) { float candidate = (bottom - src.y) / dy; if (candidate < t) { t = candidate; edge = 3; } }
			if (edge >= 0) {
				ImVec2 point(src.x + dx * t, src.y + dy * t);
				point.x = std::max(left, std::min(right, point.x));
				point.y = std::max(top, std::min(bottom, point.y));
				std::string label = component ? component->name : std::string("?");
				label += "." + (p->name.empty() ? p->number : p->name);
				offscreenPins.push_back({point, ImVec2(dx, dy), label, netWebColor, edge});
			}
		}

		// Test pad: either the pin itself is a probe/test-pad contact, or the whole
		// part is a TP-prefixed test-pad component (ClassifyByRefdes -> kComponentTypeTestPad).
		bool is_test_pad = (p->type == Pin::kPinTypeTestPad) ||
		                   (component && component->component_type == kComponentTypeTestPad);
		// DNP: marked at the whole-component level, or just this one pin.
		bool is_dnp = component && ComponentIsEmpty(component->original_name);
		if (!is_dnp && !m_boardState.pinEmpty.empty()) {
			std::string pin_key = (p->original_component_name.empty() ? component->original_name : p->original_component_name) + ":" + p->original_number;
			is_dnp = m_boardState.pinEmpty.count(pin_key) > 0;
		}

		if (is_test_pad || is_dnp) {
			// Dashed line at user-configurable reduced opacity for test pads and DNP parts/pins
			uint8_t dim_alpha = (uint8_t)(config.netWebDimOpacity * 255.0f + 0.5f);
			uint32_t dash_col = (col & 0x00FFFFFF) | ((uint32_t)dim_alpha << 24);
			DrawDashedLine(draw, src, dst, ImColor(dash_col), config.netWebThickness);
		} else {
			draw->AddLine(src, dst, ImColor(col), config.netWebThickness);
		}
	}

	// Net strands are clipped at the board window. Put a labeled, outward-pointing
	// marker where each hidden strand leaves the viewport, so the destinations stay
	// identifiable without changing the current zoom.
	if (!offscreenPins.empty()) {
		struct EdgeLabel { OffscreenPin *pin; float along; float width; };
		std::vector<EdgeLabel> edges[4];
		ImFont *font = ImGui::GetIO().Fonts->Fonts[0];
		float fontSize = std::min(ImGui::GetFontSize() * 0.85f, DPIF(13.f));
		for (auto &pin : offscreenPins) {
			float width = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, pin.label.c_str()).x;
			width = std::min(width, m_board_surface.x * 0.35f);
			edges[pin.edge].push_back({&pin, pin.edge < 2 ? pin.edgePoint.y : pin.edgePoint.x, width});
		}

		draw->ChannelsSetCurrent(kChannelAnnotations);
		for (int edge = 0; edge < 4; ++edge) {
			auto &labels = edges[edge];
			if (labels.empty()) continue;
			std::sort(labels.begin(), labels.end(), [](const EdgeLabel &a, const EdgeLabel &b) { return a.along < b.along; });
			bool vertical = edge < 2;
			float edgeStart = vertical ? top : left;
			float edgeEnd = vertical ? bottom : right;
			const float boxH = fontSize + DPIF(6.f);
			auto extent = [&](const EdgeLabel &label) { return vertical ? boxH : label.width; };
			for (auto &label : labels) {
				float half = extent(label) * 0.5f + DPIF(7.f);
				label.along = std::max(edgeStart + half, std::min(edgeEnd - half, label.along));
			}
			for (size_t i = 1; i < labels.size(); ++i) {
				float gap = (extent(labels[i - 1]) + extent(labels[i])) * 0.5f + DPIF(10.f);
				labels[i].along = std::max(labels[i].along, labels[i - 1].along + gap);
			}
			for (size_t i = labels.size(); i > 1; --i) {
				EdgeLabel &current = labels[i - 1];
				EdgeLabel &previous = labels[i - 2];
				float gap = (extent(current) + extent(previous)) * 0.5f + DPIF(10.f);
				float maxCenter = edgeEnd - extent(current) * 0.5f - DPIF(7.f);
				current.along = std::min(current.along, maxCenter);
				previous.along = std::min(previous.along, current.along - gap);
			}
			for (auto &label : labels) {
				OffscreenPin &pin = *label.pin;
				float dx = pin.direction.x, dy = pin.direction.y;
				float len = std::max(1.f, sqrtf(dx * dx + dy * dy));
				dx /= len; dy /= len;
				float nx = -dy, ny = dx;
				ImVec2 tip = pin.edgePoint;
				ImVec2 base(tip.x - dx * DPIF(8.f), tip.y - dy * DPIF(8.f));
				draw->AddTriangleFilled(tip,
				    ImVec2(base.x + nx * DPIF(4.f), base.y + ny * DPIF(4.f)),
				    ImVec2(base.x - nx * DPIF(4.f), base.y - ny * DPIF(4.f)), pin.color);

				float boxW = label.width + DPIF(10.f), boxH = fontSize + DPIF(6.f);
				ImVec2 center;
				if (edge == 0) center = ImVec2(left + boxW * 0.5f + DPIF(5.f), label.along);
				else if (edge == 1) center = ImVec2(right - boxW * 0.5f - DPIF(5.f), label.along);
				else if (edge == 2) center = ImVec2(label.along, top + boxH * 0.5f + DPIF(5.f));
				else center = ImVec2(label.along, bottom - boxH * 0.5f - DPIF(5.f));
				draw->AddRectFilled(ImVec2(center.x - boxW * 0.5f, center.y - boxH * 0.5f),
				                    ImVec2(center.x + boxW * 0.5f, center.y + boxH * 0.5f),
				                    m_colors.annotationPopupBackgroundColor, DPIF(3.f));
				draw->AddRect(ImVec2(center.x - boxW * 0.5f, center.y - boxH * 0.5f),
				              ImVec2(center.x + boxW * 0.5f, center.y + boxH * 0.5f), pin.color, DPIF(3.f));
				draw->AddText(font, fontSize,
				              ImVec2(center.x - label.width * 0.5f, center.y - fontSize * 0.5f),
				              m_colors.annotationPopupTextColor, pin.label.c_str());
			}
		}
		draw->ChannelsSetCurrent(kChannelPins);
	}

	return;
}

inline void BoardView::DrawPins(ImDrawList *draw) {

	uint32_t cmask      = 0xFFFFFFFF;
	uint32_t omask      = 0x00000000;
	float baseThreshold = 0;
	auto io             = ImGui::GetIO();

	if (!config.showPins) return;

	/*
	 * If we have a pin selected, then it makes it
	 * easier to see where the associated pins are
	 * by masking out (alpha or channel) the other
	 * pins so they're fainter.
	 */
	if (config.pinSelectMasks) {
		if (m_pinSelected || m_pinHighlighted.size()) {
			cmask = m_colors.selectedMaskPins;
			omask = m_colors.orMaskPins;
		}
	}

	if (config.slowCPU) {
		baseThreshold = 2.0f;
	}
	if (config.pinSizeThresholdLow > baseThreshold) baseThreshold = config.pinSizeThresholdLow;

	draw->ChannelsSetCurrent(kChannelPins);

	if (m_pinSelected) DrawNetWeb(draw);

	std::unordered_set<const Pin *> highlighted;
	highlighted.reserve(m_pinHighlighted.size());
	for (const auto &pin : m_pinHighlighted) highlighted.insert(pin.get());

	std::unordered_set<const Component *> highlightedParts;
	if (!m_partHighlighted.empty() || m_pinSelected) {
		highlightedParts.reserve(m_partHighlighted.size() + 1);
		for (const auto &part : m_partHighlighted) highlightedParts.insert(part.get());
		if (m_pinSelected) {
			if (auto selectedComp = m_pinSelected->GetComponent()) highlightedParts.insert(selectedComp.get());
		}
	}

	for (const auto &pin : m_board->Pins()) {
		if (pin->board_side != m_current_side && pin->board_side != kBoardSideBoth) continue;
		const auto component = pin->GetComponent();
		if (!component || !ComponentIsPresentInActiveRevision(component.get())) continue;
		bool pin_is_test_pad = pin->type == Pin::kPinTypeTestPad || component->component_type == kComponentTypeTestPad;
		const float testPadSize = pin_is_test_pad ? DefaultTestPadOutlineSize(*component) : 0.f;
		const float psz = (testPadSize > 0.f ? testPadSize * 0.5f : pin->diameter) * m_scale;
		float threshold       = baseThreshold;
		uint32_t fill_color   = 0xFFFF8888; // fallback fill colour
		uint32_t text_color = m_colors.pinDefaultTextColor;
		float text_size_mult = m_colors.pinDefaultTextSize;
		uint32_t color      = (m_colors.pinDefaultColor & cmask) | omask;
		bool fill_pin       = false;
		bool show_text      = false;
		bool draw_ring      = true;
		bool custom_net_hl  = false;

		ImVec2 pos = CoordToScreen(pin->position.x, pin->position.y);
		{
			if (!IsVisibleScreen(pos.x, pos.y, psz)) continue;
		}

		const bool pinHighlighted = !highlighted.empty() && highlighted.count(pin.get());
		if (!m_pinSelected && !pinHighlighted && psz < threshold) continue;

		const int firstVertex = draw->VtxBuffer.Size;
		const bool partHighlighted = !highlightedParts.empty() && highlightedParts.count(component.get());
		// color & text depending on app state & pin type

		{
			/*
			 * Pins resulting from a net search
			 */
			if (pinHighlighted) {
				text_size_mult = m_colors.pinSelectedTextSize;
				text_color = m_colors.pinSelectedTextColor;
				fill_color = m_colors.pinSelectedFillColor;
				color      = m_colors.pinSelectedColor;
				// text_color = color = m_colors.pinSameNetColor;
				fill_pin  = true;
				show_text = true;
				draw_ring = true;
				//				draw->AddCircle(ImVec2(pos.x, pos.y), psz * pinHaloDiameter, ImColor(0xff0000ff), 32);
			}

			/*
			 * If the part is selected, as part of search or otherwise
			 */
			if (partHighlighted) {
				color          = m_colors.pinDefaultColor;
				text_color     = m_colors.pinDefaultTextColor;
				text_size_mult = m_colors.pinDefaultTextSize;
				fill_pin   = false;
				draw_ring  = true;
				show_text  = true;
				threshold  = 0;
			}

			// If the part itself is highlighted ( CVMShowPins )
			// if (p_pin->component->visualmode == p_pin->component->CVMSelected) {
			if (component->visualmode == component->CVMSelected) {
				color          = m_colors.pinDefaultColor;
				text_color     = m_colors.pinDefaultTextColor;
				text_size_mult = m_colors.pinDefaultTextSize;
				fill_pin   = false;
				draw_ring  = true;
				show_text  = true;
				threshold  = 0;
			}

			if (!pin->net || pin->type == Pin::kPinTypeNotConnected) {
				color = (m_colors.pinNotConnectedColor & cmask) | omask;
			} else if (pin->net->is_ground) {
				color      = (m_colors.pinGroundColor & cmask) | omask;
				fill_color = m_colors.pinGroundFillColor;
				fill_pin   = true;
			} else if (pin->net->is_power) {
				color      = (m_colors.pinPowerColor & cmask) | omask;
				fill_color = m_colors.pinPowerFillColor;
				fill_pin   = true;
			} else if (pin_is_test_pad) {
				color      = (m_colors.pinTestPadColor & cmask) | omask;
				fill_color = (m_colors.pinTestPadFillColor & cmask) | omask;
				fill_pin   = true;
			}

			// Color by component type (lower priority than net-based coloring)
			if (!pin_is_test_pad && (!pin->net || (!pin->net->is_ground && !pin->net->is_power))) {
				if (m_colors.GetPinColors(component->component_type, cmask, omask, color, fill_color))
					fill_pin = true;
			}

			// Custom per-net color (overrides power/ground/test-pad/component-type defaults)
			bool has_custom_net_color = false;
			if (!m_boardState.netColors.empty() && pin->net) {
				auto cit = m_boardState.netColors.find(pin->net->original_name);
				if (cit != m_boardState.netColors.end() && cit->second != 0u) {
					has_custom_net_color = true;
					const uint32_t ringCol = RingColorForNetColor(cit->second);
					if (pinHighlighted) {
						color         = ringCol;
						fill_color    = cit->second;
						custom_net_hl = true;
					} else {
						color      = ApplyPinMasksToNetColor(ringCol, cmask, omask);
						fill_color = ApplyPinMasksToNetColor(cit->second, cmask, omask);
					}
					fill_pin  = true;
					draw_ring = true;
				}
			}

			// Preserve highlight visibility for selected nets (Net List / multi-select)
			if (pinHighlighted) {
				threshold = 0;
				show_text = true;
				fill_pin  = true;
				if (!has_custom_net_color) {
					text_size_mult = m_colors.pinSelectedTextSize;
					text_color     = m_colors.pinSelectedTextColor;
					fill_color     = m_colors.pinSelectedFillColor;
					color          = m_colors.pinSelectedColor;
				}
			}

			// pin is on the same net as selected pin: highlight > rest
			if (m_pinSelected && pin->net == m_pinSelected->net) {
				text_size_mult = m_colors.pinSameNetTextSize;
				color      = m_colors.pinSameNetColor;
				text_color = m_colors.pinSameNetTextColor;
				fill_color = m_colors.pinSameNetFillColor;
				draw_ring  = false;
				fill_pin   = true;
				show_text  = true; // is this something we want? Maybe an optional thing?
				threshold  = 0;
			}

			// Voltage mismatch overrides net color when both expected and actual are set
			if (pin->net) {
				auto vit = m_boardState.netVoltages.find(pin->net->original_name);
				if (vit != m_boardState.netVoltages.end()) {
					const auto &ve = vit->second;
					if (ve.has_expected && ve.has_actual) {
						bool mismatch;
						float exp_v = ve.expected, act_v = ve.actual;
						if (std::abs(exp_v) > 0.001f)
							mismatch = std::abs(act_v - exp_v) / std::abs(exp_v) > config.voltageTolerance;
						else
							mismatch = std::abs(act_v - exp_v) > 0.05f;
						if (mismatch) {
							color      = m_colors.pinVoltageMismatchColor;
							fill_color = m_colors.pinVoltageMismatchFillColor;
							fill_pin   = true;
							draw_ring  = true;
							threshold  = 0;
						}
					}
				}
			}

			// pin selected overwrites everything
			// if (p_pin == m_pinSelected) {
			if (pin == m_pinSelected) {
				text_size_mult = m_colors.pinSelectedTextSize;
				color      = m_colors.pinSelectedColor;
				text_color = m_colors.pinSelectedTextColor;
				fill_color = m_colors.pinSelectedFillColor;
				draw_ring  = false;
				show_text  = true;
				fill_pin   = true;
				threshold  = 0;
			}

			// Check for BGA pin '1'
			//
			if (pin->name == "A1") {
				color = fill_color = m_colors.pinA1PadColor;
				fill_pin           = m_colors.pinA1PadColor;
				draw_ring          = false;
			}

			if ((pin->number == "1")) {
				if (component->pins.size() >= static_cast<unsigned int>(config.pinA1threshold)) { // config.pinA1threshold is never negative
					color = fill_color = m_colors.pinA1PadColor;
					fill_pin           = m_colors.pinA1PadColor;
					draw_ring          = false;
				}
			}

			// don't show text if it doesn't make sense
			if (component->pins.size() <= 1) show_text = false;
			if (pin_is_test_pad) show_text = false;
		}

		// DNP override: gray fill + no ring so the pin looks absent
		bool pin_is_dnp = false;
		if (!m_boardState.pinEmpty.empty()) {
			std::string pin_key = (pin->original_component_name.empty() ? component->original_name : pin->original_component_name) + ":" + pin->original_number;
			if (m_boardState.pinEmpty.count(pin_key)) {
				pin_is_dnp = true;
				if (pin != m_pinSelected) {
					color      = (m_colors.partEmptyColor & cmask) | omask;
					fill_color = m_colors.partEmptyFillColor;
					fill_pin   = true;
					draw_ring  = false;
					show_text  = false;
				}
			}
		}

		// Drawing
		{
			int segments;
			//			draw->ChannelsSetCurrent(kChannelImages);

			// for the round pin representations, choose how many circle segments need
			// based on the pin size
			segments = round(psz);
			if (segments > 32) segments = 32;
			if (segments < 8) segments = 8;
			float h = psz / 2 + 0.5f;

			if (pin_is_test_pad) {
				if (psz > threshold) {
					if (fill_pin) draw->AddCircleFilled(ImVec2(pos.x, pos.y), psz, fill_color, segments);
					draw->AddCircle(ImVec2(pos.x, pos.y), psz, color, segments, custom_net_hl ? 2.5f : 1.0f);
				}
			} else {
				if ((psz > 3) && (psz > threshold)) {
					if (config.pinShapeSquare || config.slowCPU) {
						if (fill_pin)
							draw->AddRectFilled(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), fill_color);
						if (draw_ring) draw->AddRect(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), color, 0.f, 0, custom_net_hl ? 2.5f : 1.0f);
					} else {
						if (fill_pin) draw->AddCircleFilled(ImVec2(pos.x, pos.y), psz, fill_color, segments);
						if (draw_ring) draw->AddCircle(ImVec2(pos.x, pos.y), psz, color, segments, custom_net_hl ? 2.5f : 1.0f);
					}
				} else if (psz > threshold) {
					if (fill_pin) draw->AddRectFilled(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), fill_color);
					if (draw_ring) draw->AddRect(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), color, 0.f, 0, custom_net_hl ? 2.5f : 1.0f);
				}
			}

			// Draw X through DNP pins — slightly oversized and using the empty thickness
			if (pin_is_dnp) {
				float xh = h * 1.3f;
				draw->AddLine(ImVec2(pos.x - xh, pos.y - xh), ImVec2(pos.x + xh, pos.y + xh),
				              m_colors.partEmptyColor, m_colors.partEmptyThickness);
				draw->AddLine(ImVec2(pos.x + xh, pos.y - xh), ImVec2(pos.x - xh, pos.y + xh),
				              m_colors.partEmptyColor, m_colors.partEmptyThickness);
			}

			// if (p_pin == m_pinSelected) {
			//		if (pin.get() == m_pinSelected) {
			//			draw->AddCircle(ImVec2(pos.x, pos.y), psz + 1.25, m_colors.pinSelectedTextColor, segments);
			//		}

			//		if ((color == m_colors.pinSameNetColor) && (pinHalo == true)) {
			//			draw->AddCircle(ImVec2(pos.x, pos.y), psz * pinHaloDiameter, m_colors.pinHaloColor, segments,
			// config.pinHaloThickness);
			//		}

			// Show all pin names when config.showPinName is enabled and pin diameter is above threshold or show pin name only for selected part
			if ((config.showPinName && psz > 3) || show_text) {
				// Keep selected labels readable without inflating the pin shape.
				const float labelRadius = show_text ? std::max<float>(psz, config.fontSize * 0.5f * text_size_mult) : psz;
				const char *net_name_str = pin->net ? pin->net->name.c_str() : "";

				// Ball/pin function label (e.g. "EN", "MODE") -- only surfaced while the owning
				// IC (or one of its own pins) is actually selected, so boards aren't cluttered
				// with annotations except when a rail like 3V3 fans out to several named balls.
				std::string func_str;
				if (component && !pin->original_number.empty() &&
				    (component->visualmode == component->CVMSelected || partHighlighted)) {
					const std::string &owner = pin->original_component_name.empty() ? component->original_name : pin->original_component_name;
					auto fit = m_boardState.pinFunctions.find(owner + ":" + pin->original_number);
					if (fit != m_boardState.pinFunctions.end()) func_str = fit->second;
			}
				bool show_function = !func_str.empty();

				std::string text = (show_function ? func_str + "\n" : std::string()) + pin->name + "\n" + net_name_str;
				ImFont *font = ImGui::GetIO().Fonts->Fonts[0]; // Default font
				ImVec2 text_size_normalized = font->CalcTextSizeA(1.0f, FLT_MAX, 0.0f, text.c_str());

				float maxfontwidth = labelRadius * 2.125 / text_size_normalized.x; // Fit horizontally with 6.75% overflow (should still avoid colliding with neighbours)
				maxfontwidth = std::min(Fonts::MAX_FONT_SIZE, maxfontwidth); // Clamp to try not to overflow texture size
				float line_count = show_function ? 3.0f : 2.0f;
				float maxfontheight = labelRadius * (0.75f * line_count) / text_size_normalized.y; // same per-line height ratio as the 2-line case, extended to 3 lines
				maxfontheight = std::min(Fonts::MAX_FONT_SIZE, maxfontheight); // Clamp to try not to overflow texture size
				float maxfontsize = std::min(maxfontwidth, maxfontheight);

				// Apply per-color text size multiplier
				float pin_name_fs = std::min(maxfontheight * text_size_mult, (float)Fonts::MAX_FONT_SIZE);
				float net_name_fs = std::min(maxfontsize * text_size_mult, (float)Fonts::MAX_FONT_SIZE);
				float func_name_fs = pin_name_fs;

				// Font size for pin name only depends on height of text (rather than width of full text incl. net name) to scale to pin bounding box
				ImVec2 size_pin_name = font->CalcTextSizeA(pin_name_fs, FLT_MAX, 0.0f, pin->name.c_str());
				// Font size for net name also depends on width of full text to avoid overflowing too much and colliding with text from other pin
				ImVec2 size_net_name = font->CalcTextSizeA(net_name_fs, FLT_MAX, 0.0f, net_name_str);
				ImVec2 size_func_name = show_function ? font->CalcTextSizeA(func_name_fs, FLT_MAX, 0.0f, func_str.c_str()) : ImVec2(0.f, 0.f);

				// Show function (if any) above pin name above net name, full text is centered vertically
				ImVec2 pos_pin_name   = ImVec2(pos.x - size_pin_name.x * 0.5f, pos.y - size_pin_name.y);
				ImVec2 pos_net_name   = ImVec2(pos.x - size_net_name.x * 0.5f, pos.y);
				ImVec2 pos_func_name  = ImVec2(pos.x - size_func_name.x * 0.5f, pos_pin_name.y - size_func_name.y);

				// Background rectangle
				draw->AddRectFilled(ImVec2(pos_net_name.x - m_scale * 0.5f, pos_net_name.y), // Begining of text with slight padding
										ImVec2(pos_net_name.x + size_net_name.x + m_scale * 0.5f, pos_net_name.y + size_net_name.y), // End of text with slight padding
										m_colors.pinTextBackgroundColor,
										m_scale * 0.5f/*rounding*/);

				draw->ChannelsSetCurrent(kChannelText);
				if (show_function) draw->AddText(font, func_name_fs, pos_func_name, text_color, func_str.c_str());
				draw->AddText(font, pin_name_fs, pos_pin_name, text_color, pin->name.c_str());
				draw->AddText(font, net_name_fs, pos_net_name, text_color, net_name_str);
				draw->ChannelsSetCurrent(kChannelPins);
			}
		}
		if (m_boardState.IsComponentHidden(component->original_name)) DimComponentVertices(draw, firstVertex);
	}
}

void BoardView::BuildComponentOutline(Component &part) {
	part.resizeCenterOffset = {};
	part.resizeWidthEdge = -1;
	if (part.pins.empty()) {
		const Point &a = part.p1;
		const Point &b = part.p2;
		if (std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(b.x) && std::isfinite(b.y) &&
		    (a.x != 0.f || a.y != 0.f || b.x != 0.f || b.y != 0.f)) {
			part.centerpoint = ImVec2(a.x * 0.5f + b.x * 0.5f, a.y * 0.5f + b.y * 0.5f);
			part.omin = ImVec2(std::min(a.x, b.x), std::min(a.y, b.y));
			part.omax = ImVec2(std::max(a.x, b.x), std::max(a.y, b.y));
			part.outline = {{part.omin, {part.omax.x, part.omin.y}, part.omax, {part.omin.x, part.omax.y}}};
			part.outline_done = true;
		} else {
			part.centerpoint = ImVec2(m_mx, m_my);
		}
		return;
	}

	int pincount = 0;
	double min_x = 0.0, min_y = 0.0, max_x = 0.0, max_y = 0.0;
	std::vector<ImVec2> pva;
	std::array<ImVec2, 4> dbox;
	part.hull.clear();

	for (auto &pin : part.pins) {
		pincount++;

		// scale box around pins as a fallback, else either use polygon or convex
		// hull for better shape fidelity
		if (pincount == 1) {
			min_x = pin->position.x;
			min_y = pin->position.y;
			max_x = min_x;
			max_y = min_y;
		}

		pva.push_back({pin->position.x, pin->position.y});

		if (pin->position.x > max_x) {
			max_x = pin->position.x;

		} else if (pin->position.x < min_x) {
			min_x = pin->position.x;
		}
		if (pin->position.y > max_y) {
			max_y = pin->position.y;

		} else if (pin->position.y < min_y) {
			min_y = pin->position.y;
		}
	}

	part.omin        = ImVec2(min_x, min_y);
	part.omax        = ImVec2(max_x, max_y);
	part.centerpoint = ImVec2((max_x - min_x) / 2 + min_x, (max_y - min_y) / 2 + min_y);

	const double distance = sqrt((max_x - min_x) * (max_x - min_x) + (max_y - min_y) * (max_y - min_y));

	float pin_radius = m_pinDiameter / 2.0f;

	// Keep calibrated two-pad packages and scale intermediate sizes with pitch.
	// Pin::diameter is a radius in board units throughout geometry and picking.
	const bool twoPadPassive = pincount == 2 && (part.component_type == kComponentTypeResistor ||
	    part.component_type == kComponentTypeCapacitor || IsInductorType(part.component_type) ||
	    IsDiodeType(part.component_type));
	float outlinePadding = pin_radius;
	if (pincount == 2 && distance > 0 && std::isfinite(distance) &&
	    part.component_type != kComponentTypeIC && part.component_type != kComponentTypeTransistor) {
		static const struct { float low, high, radius; } packages[] = {
		    {18, 22, 5}, {28, 32, 10}, {52, 57, 15}, {64, 68, 25}, {101, 112, 30},
		    {165, 169, 35}, {195, 199, 50}, {247, 253, 50}
		};
		if (twoPadPassive) pin_radius = float(distance * 0.28);
		bool sizePads = twoPadPassive;
		for (const auto &package : packages) {
			if (distance > package.low && distance < package.high) {
				pin_radius = package.radius;
				sizePads = true;
				break;
			}
		}
		if (sizePads) for (auto &pin : part.pins) pin->diameter = pin_radius;
		outlinePadding = pin_radius;
	} else if (pincount >= 3 && !part.is_dummy() && distance > 0 && std::isfinite(distance)) {
		const float pitch = MinimumPadPitch(pva, float(distance));
		if (pitch > 0) {
			// Keep sensible native pad sizes; bring outliers into proportion with
			// the closest leads and leave clearance around the outer row.
			float largest = 0.f;
			for (auto &pin : part.pins) {
				pin->diameter = std::max(pitch * .20f, std::min(pin->diameter, pitch * .34f));
				largest = std::max(largest, pin->diameter);
			}
			outlinePadding = largest * 1.35f;
		}
	}

	min_x -= outlinePadding;
	max_x += outlinePadding;
	min_y -= outlinePadding;
	max_y += outlinePadding;

	dbox[0].x = dbox[3].x = min_x;
	dbox[1].x = dbox[2].x = max_x;
	dbox[0].y = dbox[1].y = min_y;
	dbox[3].y = dbox[2].y = max_y;

	/*
	 * Draw all 2~3 pin devices as if they're not orthagonal.  It's a bit more
	 * CPU
	 * overhead but it keeps the code simpler and saves us replicating things.
	 */

	if ((pincount == 3) &&
	    (IsDiodeType(part.component_type) || part.component_type == kComponentTypeTransistor)) {

		part.outline = dbox;
		part.outline_done = true;

		part.hull.clear();
		for (auto &pin : part.pins) {
			part.hull.push_back({pin->position.x, pin->position.y});
		}

		/*
		 * handle all other devices not specifically handled above
		 */
	} else if (twoPadPassive) {
		double dx, dy;
		double tx, ty;
		double armx, army;

		dx    = part.pins[1]->position.x - part.pins[0]->position.x;
		dy    = part.pins[1]->position.y - part.pins[0]->position.y;
		const double angle = atan2(dy, dx);

		if (IsInductorType(part.component_type) && (distance > 50)) {
			pin_radius = std::max(float(distance * 0.10), std::min(15.f, float(distance * 0.28)));
			for (auto &pin : part.pins) {
				pin->diameter = pin_radius; // * 0.05;
			}
			army = distance / 2;
			armx = pin_radius;
		} else if ((part.component_type == kComponentTypeCapacitor) && (distance > 90)) {
			double mpx, mpy;

			pin_radius = std::max(float(distance * 0.10), std::min(15.f, float(distance * 0.28)));
			for (auto &pin : part.pins) {
				pin->diameter = pin_radius; // * 0.05;
			}
			army = distance / 2 - distance / 4;
			armx = pin_radius;

			mpx = dx / 2 + part.pins[0]->position.x;
			mpy = dy / 2 + part.pins[0]->position.y;
			VHRotateV(&mpx, &mpy, dx / 2 + part.pins[0]->position.x, dy / 2 + part.pins[0]->position.y, angle);

			part.expanse        = distance;
			part.centerpoint.x  = mpx;
			part.centerpoint.y  = mpy;

		} else {
			armx = army = pin_radius;
		}

		// TODO: Compact this bit of code, maybe. It works at least.
		tx = part.pins[0]->position.x - armx;
		ty = part.pins[0]->position.y - army;
		VHRotateV(&tx, &ty, part.pins[0]->position.x, part.pins[0]->position.y, angle);
		// a = CoordToScreen(tx, ty);
		part.outline[0].x = tx;
		part.outline[0].y = ty;

		tx = part.pins[0]->position.x - armx;
		ty = part.pins[0]->position.y + army;
		VHRotateV(&tx, &ty, part.pins[0]->position.x, part.pins[0]->position.y, angle);
		// b = CoordToScreen(tx, ty);
		part.outline[1].x = tx;
		part.outline[1].y = ty;

		tx = part.pins[1]->position.x + armx;
		ty = part.pins[1]->position.y + army;
		VHRotateV(&tx, &ty, part.pins[1]->position.x, part.pins[1]->position.y, angle);
		// c = CoordToScreen(tx, ty);
		part.outline[2].x = tx;
		part.outline[2].y = ty;

		tx = part.pins[1]->position.x + armx;
		ty = part.pins[1]->position.y - army;
		VHRotateV(&tx, &ty, part.pins[1]->position.x, part.pins[1]->position.y, angle);
		// d = CoordToScreen(tx, ty);
		part.outline[3].x = tx;
		part.outline[3].y = ty;

		part.outline_done = true;

		// rendered = 1;

	} else {

		/*
		 * If we have (typically) a connector with a non uniform pin distribution
		 * then we can try use the minimal bounding box algorithm
		 * to give it a more sane outline
		 */
		if ((pincount >= 4) &&
	    (part.component_type == kComponentTypeIC ||
		     part.component_type == kComponentTypeConnector ||
		     IsInductorType(part.component_type))) {
			// Find our hull
			std::vector<ImVec2> hull = VHConvexHull(pva);

			// If we had a valid hull, then find the MBB for it
			if (hull.size() > 0) {
				part.hull = hull;

				std::array<ImVec2, 4> bbox = VHMBBCalculate(hull, outlinePadding);
				part.outline = bbox;
				part.outline_done = true;

				/*
				 * Tighten the hull, removes any small angle segments
				 * such as a sequence of pins in a line, might be an overkill
				 */
				// hpc = TightenHull(hull, hpc, 0.1f);
			}
		} else {
			// if it wasn't at an odd angle, or wasn't large, or wasn't a connector,
			// just an ordinary
			// type part, then this is where we'll likely end up
			part.outline = dbox;
			part.outline_done = true;
		}
	}

	if (part.outline_done) {
		part.omin = part.omax = part.outline[0];
		for (size_t i = 1; i < part.outline.size(); ++i) {
			part.omin.x = std::min(part.omin.x, part.outline[i].x);
			part.omin.y = std::min(part.omin.y, part.outline[i].y);
			part.omax.x = std::max(part.omax.x, part.outline[i].x);
			part.omax.y = std::max(part.omax.y, part.outline[i].y);
		}
	}
}

void BoardView::PrepareComponentGeometry(const std::shared_ptr<Component> &part) {
	const bool needsOutline = !part->outline_done;
	if (needsOutline && !part->pins.empty()) {
		BuildComponentOutline(*part);
		if (part->outline_done) m_sizeBucketsDirty = true;
	}

	// Saved sizes are applied after locating the part and building its base outline.
	auto size = m_boardState.componentSizes.find(part->original_name);
	if (size != m_boardState.componentSizes.end()) {
		const auto &saved = size->second;
		if (saved.fixedPins) {
			if (!part->saved_size_applied || needsOutline) {
				if (saved.pinLayoutW > 0.f && saved.pinLayoutH > 0.f) {
					if (saved.outlineOnly) {
						const bool applyPinScale = !part->saved_size_applied;
						if (RebuildComponentOutline(*part, saved.pinLayoutW, saved.pinLayoutH) && applyPinScale)
							for (auto &pin : part->pins) pin->diameter *= saved.pinScale;
					} else if (!part->saved_size_applied) {
						ResizeComponentTo(part, saved.pinLayoutW, saved.pinLayoutH);
					}
				}
				RestoreAlignedPins(*part);
				ResizeComponentTo(part, saved.w, saved.h, false);
			}
			return;
		}
		if (saved.outlineOnly && (!part->saved_size_applied || needsOutline)) {
			const bool applyPinScale = !part->saved_size_applied;
			if (RebuildComponentOutline(*part, saved.w, saved.h)) {
				if (applyPinScale) {
					for (auto &pin : part->pins) pin->diameter *= saved.pinScale;
				}
				RestoreAlignedPins(*part);
			}
		} else if (!part->saved_size_applied) {
			ResizeComponentTo(part, saved.w, saved.h);
		}
	}
	if (m_firstFrame || needsOutline) RestoreAlignedPins(*part);
}

BoardState::TestPadOutline BoardView::TestPadPackageOutline(const Component &part) const {
	auto shape = m_boardState.testPadOutlines.find(part.original_name);
	if (shape != m_boardState.testPadOutlines.end()) return shape->second;
	if (!m_boardState.legacyTestPadShapes.empty() && !part.is_dummy()) {
		for (const auto &pin : part.pins) {
			// A legacy setting follows the original package, including after a pin rename.
			if (!pin->original_component_name.empty()) continue;
			if (part.component_type != kComponentTypeTestPad && pin->type != Pin::kPinTypeTestPad) continue;
			auto legacy = m_boardState.legacyTestPadShapes.find(part.original_name + ":" + pin->original_number);
			if (legacy != m_boardState.legacyTestPadShapes.end()) return legacy->second;
		}
	}
	return BoardState::kDefaultTestPadOutline;
}

float BoardView::DefaultTestPadOutlineSize(const Component &part) const {
	const float size = boardSettings.singlePinTestPadOutlineSize();
	if (size <= 0.f || part.pins.size() != 1 || part.is_dummy()) return 0.f;
	if (part.component_type != kComponentTypeTestPad && part.pins.front()->type != Pin::kPinTypeTestPad)
		return 0.f;
	return m_boardState.componentSizes.count(part.original_name) ? 0.f : size;
}

std::array<ImVec2, 4> BoardView::ComponentDisplayOutline(const Component &part) const {
	const auto &outline = part.outline;
	const float halfSize = DefaultTestPadOutlineSize(part) * 0.5f;
	if (!part.outline_done || halfSize <= 0.f) return outline;

	const auto &a = outline[0], &b = outline[1], &c = outline[2], &d = outline[3];
	const ImVec2 center((a.x + c.x) * 0.5f, (a.y + c.y) * 0.5f);
	ImVec2 u(b.x - a.x, b.y - a.y), v(d.x - a.x, d.y - a.y);
	const float width = std::hypot(u.x, u.y), height = std::hypot(v.x, v.y);
	if (!(width > 0.f && height > 0.f)) return outline;
	u = ImVec2(u.x / width * halfSize, u.y / width * halfSize);
	v = ImVec2(v.x / height * halfSize, v.y / height * halfSize);
	return {{{center.x - u.x - v.x, center.y - u.y - v.y},
	         {center.x + u.x - v.x, center.y + u.y - v.y},
	         {center.x + u.x + v.x, center.y + u.y + v.y},
	         {center.x - u.x + v.x, center.y - u.y + v.y}}};
}

bool BoardView::ComponentOutlineContains(const Component &part, const ImVec2 &point) const {
	const auto outline = ComponentDisplayOutline(part);
	if (TestPadPackageOutline(part) == BoardState::kTestPadOutlineCircle) {
		const auto &a = outline[0], &b = outline[1], &c = outline[2], &d = outline[3];
		const ImVec2 u(b.x - a.x, b.y - a.y), v(d.x - a.x, d.y - a.y);
		const float widthSquared = u.x * u.x + u.y * u.y;
		const float heightSquared = v.x * v.x + v.y * v.y;
		if (widthSquared <= 0.f || heightSquared <= 0.f) return false;
		const float dx = point.x - (a.x + c.x) * 0.5f;
		const float dy = point.y - (a.y + c.y) * 0.5f;
		const float x = 2.f * (dx * u.x + dy * u.y) / widthSquared;
		const float y = 2.f * (dx * v.x + dy * v.y) / heightSquared;
		return x * x + y * y <= 1.f;
	}
	bool inside = false;
	for (size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
		const auto &a = outline[i], &b = outline[j];
		if (((a.y > point.y) != (b.y > point.y)) &&
		    point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x)
			inside = !inside;
	}
	return inside;
}

static void DrawPackageHatch(ImDrawList *draw, const std::array<ImVec2, 4> &outline, bool round, ImU32 color) {
	const auto &a = outline[0], &b = outline[1], &c = outline[2], &d = outline[3];
	const ImVec2 center((a.x + c.x) * 0.5f, (a.y + c.y) * 0.5f);
	const ImVec2 u((b.x - a.x) * 0.5f, (b.y - a.y) * 0.5f);
	const ImVec2 v((d.x - a.x) * 0.5f, (d.y - a.y) * 0.5f);
	// Intersect diagonal lines x + y = constant with the package in local coordinates.
	const float du = u.x + u.y, dv = v.x + v.y;
	const float radius = std::hypot(du, dv);
	const float extent = round ? radius : std::abs(du) + std::abs(dv);
	if (!(radius > 0.f) || !std::isfinite(extent)) return;

	const double centerSum = double(center.x) + center.y;
	const ImVec2 clipMin = draw->GetClipRectMin(), clipMax = draw->GetClipRectMax();
	const double first = std::max(-double(extent), double(clipMin.x) + clipMin.y - centerSum);
	const double last = std::min(double(extent), double(clipMax.x) + clipMax.y - centerSum);
	const float spacing = std::max(4.f, DPIF(7.f));
	const ImVec2 normal(du / radius, dv / radius);
	const ImVec2 tangent(-normal.y, normal.x);
	for (double offset = std::ceil(first / spacing) * spacing; offset <= last; offset += spacing) {
		const float along = offset / radius;
		const ImVec2 origin(along * normal.x, along * normal.y);
		float lo, hi;
		if (round) {
			hi = std::sqrt(std::max(0.f, 1.f - along * along));
			lo = -hi;
		} else {
			lo = -FLT_MAX;
			hi = FLT_MAX;
			auto clipAxis = [&](float position, float direction) {
				if (direction == 0.f) return std::abs(position) <= 1.f;
				const float t1 = (-1.f - position) / direction, t2 = (1.f - position) / direction;
				lo = std::max(lo, std::min(t1, t2));
				hi = std::min(hi, std::max(t1, t2));
				return lo < hi;
			};
			if (!clipAxis(origin.x, tangent.x) || !clipAxis(origin.y, tangent.y)) continue;
		}
		auto toScreen = [&](float t) {
			const float x = origin.x + t * tangent.x, y = origin.y + t * tangent.y;
			return ImVec2(center.x + x * u.x + y * v.x, center.y + x * u.y + y * v.y);
		};
		if (lo < hi) draw->AddLine(toScreen(lo), toScreen(hi), color);
	}
}

static void DrawPackageOutline(ImDrawList *draw, const std::array<ImVec2, 4> &outline, bool round,
                               ImU32 fill, ImU32 stroke, float thickness, ImU32 hatch = 0) {
	const auto &a = outline[0], &b = outline[1], &c = outline[2], &d = outline[3];
	if (round) {
		const ImVec2 center((a.x + c.x) * 0.5f, (a.y + c.y) * 0.5f);
		const ImVec2 radii(std::hypot(b.x - a.x, b.y - a.y) * 0.5f, std::hypot(d.x - a.x, d.y - a.y) * 0.5f);
		const float angle = atan2f(b.y - a.y, b.x - a.x);
		if (fill) draw->AddEllipseFilled(center, radii, fill, angle);
		if (hatch) DrawPackageHatch(draw, outline, round, hatch);
		draw->AddEllipse(center, radii, stroke, angle, 0, thickness);
	} else {
		if (fill) draw->AddQuadFilled(a, b, c, d, fill);
		if (hatch) DrawPackageHatch(draw, outline, round, hatch);
		draw->AddQuad(a, b, c, d, stroke, thickness);
	}
}

static void DrawFerriteBeadMark(ImDrawList *draw, const std::array<ImVec2, 4> &outline, ImU32 color) {
	const auto &a = outline[0], &b = outline[1], &c = outline[2], &d = outline[3];
	ImVec2 along(b.x - a.x, b.y - a.y), across(d.x - a.x, d.y - a.y);
	float length = std::hypot(along.x, along.y), width = std::hypot(across.x, across.y);
	if (width > length) {
		std::swap(along, across);
		std::swap(length, width);
	}
	const float size = std::min({length * 0.20f, width * 0.48f, DPIF(16.f)});
	if (!(size >= DPIF(3.f))) return;

	// A wire through a slanted ferrite sleeve, offset from the centered part name.
	const ImVec2 center((a.x + c.x) * 0.5f - across.x * 0.32f, (a.y + c.y) * 0.5f - across.y * 0.32f);
	auto point = [&](float x, float y) {
		return ImVec2(center.x + along.x / length * x * size + across.x / width * y * size,
		              center.y + along.y / length * x * size + across.y / width * y * size);
	};
	const float stroke = std::min(DPIF(1.5f), size * 0.20f);
	draw->AddLine(point(-1.f, 0.f), point(1.f, 0.f), color, stroke);
	draw->AddQuad(point(-0.27f, -0.30f), point(0.49f, -0.30f),
	              point(0.27f, 0.30f), point(-0.49f, 0.30f), color, stroke);
}

static void DrawRevisionAsterisk(ImDrawList *draw, const std::array<ImVec2, 4> &outline, bool round, ImU32 color) {
	ImVec2 corner = *std::min_element(outline.begin(), outline.end(), [](ImVec2 a, ImVec2 b) {
		return a.x + a.y < b.x + b.y;
	});
	if (round) {
		const ImVec2 center((outline[0].x + outline[2].x) * 0.5f, (outline[0].y + outline[2].y) * 0.5f);
		corner = {center.x + (corner.x - center.x) * 0.70710678f, center.y + (corner.y - center.y) * 0.70710678f};
	}
	const float radius = DPIF(4.f);
	const float offset = radius + DPIF(2.f);
	const ImVec2 center(corner.x - offset, corner.y - offset);
	const ImVec2 strokes[] = {{0.f, radius}, {0.8660254f * radius, radius * 0.5f},
	                          {0.8660254f * radius, -radius * 0.5f}};
	draw->ChannelsSetCurrent(kChannelAnnotations);
	for (const auto &stroke : strokes) {
		draw->AddLine({center.x - stroke.x, center.y - stroke.y}, {center.x + stroke.x, center.y + stroke.y},
		              color, DPIF(1.5f));
	}
	draw->ChannelsSetCurrent(kChannelPolylines);
}

inline void BoardView::DrawParts(ImDrawList *draw) {
	uint32_t color = m_colors.partOutlineColor;
	draw->ChannelsSetCurrent(kChannelPolylines);
	const bool masked = config.pinSelectMasks && (m_pinSelected || !m_pinHighlighted.empty());
	if (masked) {
		color = (m_colors.partOutlineColor & m_colors.selectedMaskParts) | m_colors.orMaskParts;
	}
	const float viewLeft   = m_sidebar_width;
	const float viewRight  = m_sidebar_width + m_board_surface.x;
	const float viewTop    = m_menu_height;
	const float viewBottom = m_menu_height + m_board_surface.y;
	const float baseCullPad = std::max(DPIF(12.f), m_colors.partOutlineThickness * 2.f);

	std::unordered_set<const Component *> highlightedParts;
	if (!m_partHighlighted.empty() || m_pinSelected) {
		highlightedParts.reserve(m_partHighlighted.size() + 1);
		for (const auto &part : m_partHighlighted) highlightedParts.insert(part.get());
		if (m_pinSelected) {
			if (auto selectedComp = m_pinSelected->GetComponent()) highlightedParts.insert(selectedComp.get());
		}
	}

	m_componentsWithGeometryIssues.clear();
	for (const auto &part : m_board->Components()) {
		if (part->is_dummy()) continue;
		PrepareComponentGeometry(part);

		if (!ComponentIsPresentInActiveRevision(part.get())) continue;
		const bool highlighted = !highlightedParts.empty() && highlightedParts.count(part.get());
		const bool sideVisible = part->board_side == m_current_side || part->board_side == kBoardSideBoth;
		if (ComponentGeometryIssue(*part)) {
			m_componentsWithGeometryIssues.push_back(part);
			if (part == m_componentRepairTarget && highlighted && sideVisible) {
				const ImVec2 center = ComponentRepairPosition(*part);
				ImVec2 pos = CoordToScreen(center.x, center.y);
				if (std::isfinite(pos.x) && std::isfinite(pos.y)) {
					const ImU32 warningColor = IM_COL32(255, 190, 75, 255);
					draw->AddCircle(pos, DPIF(9), warningColor, 24, DPIF(2));
					draw->AddText(ImVec2(pos.x + DPIF(13), pos.y - ImGui::GetFontSize() * 0.5f),
					              warningColor, part->name.c_str());
				}
			}
			if (!ComponentOutlineIsValid(*part)) continue;
		}
		if (!sideVisible && !highlighted) continue;

		if (part->outline_done) {
			/*
			 * Draw the bounding box for the part
			 */
			auto outline = ComponentDisplayOutline(*part);
			for (auto &point : outline) point = CoordToScreen(point.x, point.y);
			const auto &a = outline[0], &b = outline[1], &c = outline[2], &d = outline[3];
			const float minx = std::min({a.x, b.x, c.x, d.x});
			const float miny = std::min({a.y, b.y, c.y, d.y});
			const float maxx = std::max({a.x, b.x, c.x, d.x});
			const float maxy = std::max({a.y, b.y, c.y, d.y});
			if (!highlighted) {
				float cullPad = baseCullPad;
				if (part->component_type == kComponentTypeCapacitor && part->expanse > 90) {
					cullPad = std::max(cullPad, static_cast<float>((part->expanse / 3.0) * m_scale));
				}
				if (maxx + cullPad < viewLeft || minx - cullPad > viewRight ||
				    maxy + cullPad < viewTop  || miny - cullPad > viewBottom) {
					continue;
				}
			}

			const int firstVertex = draw->VtxBuffer.Size;

			const int status = m_boardState.GetComponentState(part->original_name, m_boardState.activeRevision);
			const bool part_is_empty = status == BoardState::kRevisionEmpty;
			auto masked_color  = [&](uint32_t c) -> uint32_t {
				return masked ? (c & m_colors.selectedMaskParts) | m_colors.orMaskParts : c;
			};

			const bool part_is_capacitor = part->component_type == kComponentTypeCapacitor;
			const auto &componentValue = m_boardState.GetComponentMeasurement(part->original_name);
			const int anodeIndex = DiodeAnodeIndex(part->component_type, componentValue);

			uint32_t part_outline_color, part_fill_color;
			float    part_outline_thickness;
			if (part_is_empty) {
				part_outline_color     = m_colors.partEmptyColor;
				part_fill_color        = m_colors.partEmptyFillColor;
				part_outline_thickness = m_colors.partEmptyThickness;
			} else if (m_colors.GetPartColors(part->component_type, part_outline_color, part_fill_color, part_outline_thickness)) {
				part_outline_color = masked_color(part_outline_color);
			} else {
				part_outline_color     = color;
				part_fill_color        = m_colors.partFillColor;
				part_outline_thickness = m_colors.partOutlineThickness;
			}

			const bool copperBypassed = status == BoardState::COPPER_BYPASSED;
			if (copperBypassed) {
				part_outline_color = masked_color(IM_COL32(197, 120, 64, 255));
			}

			const bool round = TestPadPackageOutline(*part) == BoardState::kTestPadOutlineCircle;
			const bool fill = config.fillParts && !config.slowCPU;
			const ImU32 hatch = fill && copperBypassed ? masked_color(IM_COL32(197, 120, 64, 155)) : 0;
			DrawPackageOutline(draw, outline, round, fill ? part_fill_color : 0,
			                   part_outline_color, part_outline_thickness, highlighted ? 0 : hatch);
			if (part_is_empty) {
				// End the DNP cross at the curved edge when the outline is rounded.
				const ImVec2 outlineCenter((a.x + c.x) * 0.5f, (a.y + c.y) * 0.5f);
				const float scale = round ? 0.70710678f : 1.f;
				auto crossEnd = [&](ImVec2 corner) {
					return ImVec2(outlineCenter.x + (corner.x - outlineCenter.x) * scale,
					              outlineCenter.y + (corner.y - outlineCenter.y) * scale);
				};
				draw->AddLine(crossEnd(a), crossEnd(c), m_colors.partEmptyColor, m_colors.partEmptyThickness);
				draw->AddLine(crossEnd(b), crossEnd(d), m_colors.partEmptyColor, m_colors.partEmptyThickness);
			}
			if (highlighted)
				DrawPackageOutline(draw, outline, round, fill ? m_colors.partHighlightedFillColor : 0,
				                   m_colors.partHighlightedColor, part_outline_thickness, hatch);

			/*
			 * Draw the convex hull of the part if it has one
			 */
			if (!part->hull.empty() && DefaultTestPadOutlineSize(*part) <= 0.f) {
				draw->PathClear();
				for (size_t i = 0; i < part->hull.size(); i++) {
					ImVec2 p = CoordToScreen(part->hull[i].x, part->hull[i].y);
					draw->PathLineTo(p);
				}
				draw->PathStroke(m_colors.partHullColor, true, part_outline_thickness);
			}

			/*
			 * Draw any icon/mark featuers to illustrate the part better
			 */
			if (part_is_capacitor) {
				if (part->expanse > 90) {
					int segments = trunc(part->expanse);
					if (segments < 8) segments = 8;
					if (segments > 36) segments = 36;
					draw->AddCircle(CoordToScreen(part->centerpoint.x, part->centerpoint.y),
					                (part->expanse / 3) * m_scale,
					                m_colors.partCapacitorColor & 0x8fffffff,
					                segments);
				}
			}

			if (part->component_type == kComponentTypeFerriteBead) {
				DrawFerriteBeadMark(draw, outline, highlighted ? m_colors.partHighlightedColor : part_outline_color);
			}

			if (anodeIndex >= 0 && part->pins.size() == 2) {
				const auto &anode = part->pins[anodeIndex]->position;
				const auto &cathode = part->pins[1 - anodeIndex]->position;
				ImVec2 p0 = CoordToScreen(anode.x, anode.y);
				ImVec2 p1 = CoordToScreen(cathode.x, cathode.y);
				float dx  = p1.x - p0.x, dy = p1.y - p0.y;
				float len = sqrtf(dx * dx + dy * dy);
				if (len > 0.f && std::isfinite(len)) {
					float dnx = dx / len, dny = dy / len; // unit vec toward cathode
					float pnx = -dny,     pny = dnx;       // perpendicular
					float mx  = (p0.x + p1.x) * 0.5f, my = (p0.y + p1.y) * 0.5f;
					float sym_r = std::min(len * 0.22f, 18.0f);
					uint32_t d_c = masked_color(m_colors.partDiodeColor);
					float th     = std::min(1.5f, sym_r);
					// Anode base (flat side) and cathode apex
					ImVec2 base_a = { mx - sym_r * dnx + sym_r * pnx, my - sym_r * dny + sym_r * pny };
					ImVec2 base_b = { mx - sym_r * dnx - sym_r * pnx, my - sym_r * dny - sym_r * pny };
					ImVec2 apex   = { mx + sym_r * dnx, my + sym_r * dny };
					float bar_w   = sym_r * 0.75f;
					ImVec2 bar_a  = { apex.x + bar_w * pnx, apex.y + bar_w * pny };
					ImVec2 bar_b  = { apex.x - bar_w * pnx, apex.y - bar_w * pny };
					// Connecting line through the symbol (pin to pin)
					draw->AddLine(p0, p1, d_c, th);
					// Keep polarity visible over the DNP cross, pads and component labels.
					draw->ChannelsSetCurrent(kChannelAnnotations);
					// Filled arrowhead triangle
					draw->AddTriangleFilled(base_a, base_b, apex, d_c);
					// Cathode bar (vertical line crossing the connecting line at the apex)
					draw->AddLine(bar_a, bar_b, d_c, th);
					draw->ChannelsSetCurrent(kChannelPolylines);
				}
			}

			if (!part->is_dummy() && !part->name.empty()) {
				std::string text  = part->name;

				const char *transistorLabel = "";
				if (part->component_type == kComponentTypeTransistor) {
					auto details = m_boardState.transistorDetails.find(part->original_name);
					if (details != m_boardState.transistorDetails.end()) transistorLabel = details->second.SubtypeLabel();
				}

				// Fit the REFDES, saved subtype, and measurement into separate rows.
				if (config.showPartName || *transistorLabel) {
					ImFont *font = ImGui::GetIO().Fonts->Fonts[0];
					std::string measurement;
					if (config.showPartName && SupportsComponentValue(part->component_type) && !componentValue.empty())
						measurement = FormatMeasurement(componentValue);

					float maxwidth = (maxx - minx) * 0.7f;
					float maxheight = (maxy - miny) * 0.7f;
					ImVec2 center = CoordToScreen(part->centerpoint.x, part->centerpoint.y);

					struct TextLine {
						const char *label;
						bool badge;
						float fontSize;
						ImVec2 size;
					};
					TextLine lines[] = {
					    {config.showPartName ? text.c_str() : "", false, 0.f, {}},
					    {transistorLabel, true, 0.f, {}},
					    {measurement.c_str(), true, 0.f, {}},
					};
					int lineCount = 0;
					for (const auto &line : lines) lineCount += *line.label != '\0';
					const float lineHeight = maxheight / lineCount;
					float totalHeight = 0.f;
					for (auto &line : lines) {
						if (!*line.label) continue;
						ImVec2 unit = font->CalcTextSizeA(1.f, FLT_MAX, 0.f, line.label);
						if (unit.x <= 0.f || unit.y <= 0.f) continue;
						const float styleScale = line.badge ? m_colors.annotationPopupTextSize : m_colors.partTextSize;
						const float fontLimit = static_cast<float>(Fonts::MAX_FONT_SIZE);
						float fit = std::min({maxwidth / unit.x, lineHeight / unit.y, fontLimit});
						line.fontSize = std::min(fit * styleScale, fontLimit);
						line.size = {unit.x * line.fontSize, unit.y * line.fontSize};
						totalHeight += line.size.y;
					}
					float y = center.y - totalHeight * 0.5f;
					for (const auto &line : lines) {
						if (line.fontSize <= 0.f) continue;
						float x = center.x - line.size.x * 0.5f;
						if (line.badge) {
							draw->ChannelsSetCurrent(kChannelPolylines);
							draw->AddRectFilled(ImVec2(x - DPIF(2.f), y - DPIF(1.f)),
							                    ImVec2(x + line.size.x + DPIF(2.f), y + line.size.y + DPIF(1.f)),
							                    m_colors.annotationPopupBackgroundColor, DPIF(2.f));
						}
						draw->ChannelsSetCurrent(kChannelText);
						draw->AddText(font, line.fontSize, {x, y},
						              line.badge ? m_colors.annotationPopupTextColor : m_colors.partTextColor, line.label);
						y += line.size.y;
					}
					if (config.showPartName && !part->top_mark.empty() && highlighted) {
						ImVec2 markUnit = font->CalcTextSizeA(1.f, FLT_MAX, 0.f, part->top_mark.c_str());
						float markSize = std::min({ImGui::GetFontSize() * 0.6f,
						                          maxwidth / std::max(markUnit.x, 1.f),
						                          maxheight * 0.24f / std::max(markUnit.y, 1.f)});
						if (markSize >= DPIF(4.f)) {
							ImVec2 markText = font->CalcTextSizeA(markSize, FLT_MAX, 0.f, part->top_mark.c_str());
							ImVec2 markPos(center.x - markText.x * 0.5f,
							               center.y + maxheight * 0.27f - markText.y * 0.5f);
							draw->ChannelsSetCurrent(kChannelText);
							draw->AddRectFilled(ImVec2(markPos.x - DPIF(2.f), markPos.y - DPIF(1.f)),
							                    ImVec2(markPos.x + markText.x + DPIF(2.f), markPos.y + markText.y + DPIF(1.f)),
							                    m_colors.annotationPopupBackgroundColor, DPIF(2.f));
							draw->AddText(font, markSize, markPos, m_colors.annotationPopupTextColor, part->top_mark.c_str());
						}
					}
					draw->ChannelsSetCurrent(kChannelPolylines);
				}

				// Show the diode subtype in the body, aligned with its longer edge.
				// Offset it toward one long edge to leave the center available for REFDES.
				if (IsDiodeType(part->component_type)) {
					const char *typeLabel = DiodeTypeLabel(part->component_type);
					if (typeLabel) {
						float abx = b.x - a.x, aby = b.y - a.y;
						float bcx = c.x - b.x, bcy = c.y - b.y;
						float abLen = sqrtf(abx * abx + aby * aby);
						float bcLen = sqrtf(bcx * bcx + bcy * bcy);
						float axisX = abLen >= bcLen ? abx / std::max(abLen, 1.f) : bcx / std::max(bcLen, 1.f);
						float axisY = abLen >= bcLen ? aby / std::max(abLen, 1.f) : bcy / std::max(bcLen, 1.f);
						float longSide = std::max(abLen, bcLen);
						float shortSide = std::min(abLen, bcLen);
						float angle = atan2f(axisY, axisX);
						if (axisX < 0.f) angle += (angle > 0.f ? -3.14159265f : 3.14159265f);
						ImFont *font = ImGui::GetIO().Fonts->Fonts[0];
						ImVec2 labelUnit = font->CalcTextSizeA(1.f, FLT_MAX, 0.f, typeLabel);
						float labelSize = std::min({ImGui::GetFontSize() * 0.65f,
						                            longSide * 0.82f / std::max(labelUnit.x, 1.f),
						                            shortSide * 0.32f / std::max(labelUnit.y, 1.f)});
						if (labelSize >= DPIF(3.5f)) {
							ImVec2 center = CoordToScreen(part->centerpoint.x, part->centerpoint.y);
							float perpX = -axisY, perpY = axisX;
							center.x += perpX * shortSide * 0.24f;
							center.y += perpY * shortSide * 0.24f;
							draw->ChannelsSetCurrent(kChannelText);
						ImVec2 labelSizePx = font->CalcTextSizeA(labelSize, FLT_MAX, 0.f, typeLabel);
						float c = cosf(angle), s = sinf(angle);
						float halfW = labelSizePx.x * 0.5f + DPIF(2.f);
						float halfH = labelSizePx.y * 0.5f + DPIF(1.f);
						auto rotateOffset = [&](float x, float y) {
							return ImVec2(center.x + x * c - y * s, center.y + x * s + y * c);
						};
						draw->AddQuadFilled(rotateOffset(-halfW, -halfH), rotateOffset(halfW, -halfH),
						                    rotateOffset(halfW, halfH), rotateOffset(-halfW, halfH),
						                    m_colors.annotationPopupBackgroundColor);
						AddCenteredRotatedText(draw, font, labelSize, center, m_colors.annotationPopupTextColor,
							                      typeLabel, angle);
						}
					}
				}

				/*
				 * Draw the highlighted text for selected part
				 */
				if (highlighted) {
					std::string mcode = part->PartNumber();

					ImFont *hlFont  = ImGui::GetIO().Fonts->Fonts[0];
					float hl_fs     = ImGui::GetFontSize() * m_colors.partHighlightedTextSize;
					float ann_fs    = ImGui::GetFontSize() * m_colors.annotationPopupTextSize;

					ImVec2 text_size    = hlFont->CalcTextSizeA(hl_fs, FLT_MAX, 0.0f, text.c_str());
					ImVec2 mfgcode_size = hlFont->CalcTextSizeA(ann_fs, FLT_MAX, 0.0f, mcode.c_str());

					if ((!config.showInfoPanel) && (mfgcode_size.x > text_size.x)) text_size.x = mfgcode_size.x;

					float top_y = a.y;

					if (c.y < top_y) top_y = c.y;
					ImVec2 pos = ImVec2((a.x + c.x) * 0.5f, top_y);

					pos.y -= text_size.y * 2;
					if (mcode.size()) pos.y -= mfgcode_size.y;

					pos.x -= text_size.x * 0.5f;
					draw->ChannelsSetCurrent(kChannelText);

					// This is the background of the part text.
					draw->AddRectFilled(ImVec2(pos.x - DPIF(2.0f), pos.y - DPIF(2.0f)),
										ImVec2(pos.x + text_size.x + DPIF(2.0f), pos.y + text_size.y + DPIF(2.0f)),
										m_colors.partHighlightedTextBackgroundColor,
										0.0f);
					draw->AddText(hlFont, hl_fs, pos, m_colors.partHighlightedTextColor, text.c_str());
					if ((!config.showInfoPanel) && (mcode.size())) {
						pos.y += text_size.y + DPIF(2.0f);
						draw->AddRectFilled(ImVec2(pos.x - DPIF(2.0f), pos.y - DPIF(2.0f)),
											ImVec2(pos.x + mfgcode_size.x + DPIF(2.0f), pos.y + mfgcode_size.y + DPIF(2.0f)),
											m_colors.annotationPopupBackgroundColor,
											0.0f);
						draw->AddText(hlFont, ann_fs, ImVec2(pos.x, pos.y), m_colors.annotationPopupTextColor, mcode.c_str());
					}
					draw->ChannelsSetCurrent(kChannelPolylines);
				}
			}
			if (m_boardState.IsComponentHidden(part->original_name)) {
				DimComponentVertices(draw, firstVertex);
			} else if (m_boardState.VisibleComponentIsRevisionOnly(part->original_name, part->revision)) {
				DrawRevisionAsterisk(draw, outline, round, highlighted ? m_colors.partHighlightedColor : part_outline_color);
			}
		}
	} // for each part
	m_firstFrame = false;
}

void BoardView::DrawPartTooltips(ImDrawList *draw) {
	ImVec2 spos = ImGui::GetMousePos();
	ImVec2 pos  = ScreenToCoord(spos.x, spos.y);

	currentlyHoveredPart.reset();
	currentlyHoveredPin.reset();
	if (!ImGui::IsWindowHovered()) return;

	/*
	 * I am loathing that I have to add this, but basically check every pin on the board so we can
	 * determine if we're hovering over a testpad
	 */
	for (auto &pin : m_board->Pins()) {

		if (pin->type == Pin::kPinTypeTestPad) {
			if (!BoardElementIsVisible(pin)) continue;
			const auto owner = pin->GetComponent();
			const float testPadSize = owner ? DefaultTestPadOutlineSize(*owner) : 0.f;
			const float radius = testPadSize > 0.f ? testPadSize * 0.5f : pin->diameter;
			float dx   = pin->position.x - pos.x;
			float dy   = pin->position.y - pos.y;
			float dist = dx * dx + dy * dy;
			if ((dist < (radius * radius))) {
				float pd = radius * m_scale;
				const int firstVertex = draw->VtxBuffer.Size;

				draw->AddCircle(CoordToScreen(pin->position.x, pin->position.y), pd, m_colors.pinHaloColor, 32, config.pinHaloThickness);
				if (owner && m_boardState.IsComponentHidden(owner->original_name)) DimComponentVertices(draw, firstVertex);
				ImGui::PushFont(nullptr, ImGui::GetFontSize() * m_colors.annotationPopupTextSize);
				ImGui::PushStyleColor(ImGuiCol_Text, m_colors.annotationPopupTextColor);
				ImGui::PushStyleColor(ImGuiCol_PopupBg, m_colors.annotationPopupBackgroundColor);
				ImGui::BeginTooltip();
				ImGui::Text("TP[%s]%s", pin->name.c_str(), pin->net ? pin->net->name.c_str() : "");
				ImGui::EndTooltip();
				ImGui::PopStyleColor(2);
				ImGui::PopFont();
				break;
			} // if in the required diameter
		}
	}

	for (auto &part : m_board->Components()) {
		if (!ComponentOutlineIsValid(*part)) continue;
		if (ComponentOutlineContains(*part, pos)) {
			float min_dist = FLT_MAX;
			std::shared_ptr<Pin> hoveredPin = nullptr;

			for (auto &pin : part->pins) {
				if (!BoardElementIsVisible(pin)) {
					continue;
				}
				float dx   = pin->position.x - pos.x;
				float dy   = pin->position.y - pos.y;
				float dist = dx * dx + dy * dy;

				if ((dist < (pin->diameter * pin->diameter)) && (dist < min_dist)) {
					hoveredPin = pin;
					min_dist = dist;
				} // if in the required diameter
			}     // for each pin in the part

			if (!BoardElementIsVisible(part) && (!hoveredPin || !BoardElementIsVisible(hoveredPin))) {
				continue;
			}
			currentlyHoveredPart = part;
			currentlyHoveredPin  = hoveredPin;

			const int firstVertex = draw->VtxBuffer.Size;
			if (part->outline_done) {
				auto outline = ComponentDisplayOutline(*part);
				for (auto &point : outline) point = CoordToScreen(point.x, point.y);
				const bool round = TestPadPackageOutline(*part) == BoardState::kTestPadOutlineCircle;
				DrawPackageOutline(draw, outline, round, 0, m_colors.partHighlightedColor, 2);
			}

			if (currentlyHoveredPin)
				draw->AddCircle(CoordToScreen(currentlyHoveredPin->position.x, currentlyHoveredPin->position.y),
				                currentlyHoveredPin->diameter * m_scale,
				                m_colors.pinHaloColor,
				                32,
				                config.pinHaloThickness);
			if (m_boardState.IsComponentHidden(part->original_name)) DimComponentVertices(draw, firstVertex);
			const std::string &owner = currentlyHoveredPin && currentlyHoveredPin->original_component_name.empty()
			                                ? currentlyHoveredPart->original_name
			                                : (currentlyHoveredPin ? currentlyHoveredPin->original_component_name : currentlyHoveredPart->original_name);
			auto description = currentlyHoveredPin
			                       ? m_boardState.datasheetPinDescriptions.find(owner + ":" + currentlyHoveredPin->original_number)
			                       : m_boardState.datasheetPinDescriptions.end();
			SetDatasheetTooltipWidth(description == m_boardState.datasheetPinDescriptions.end() ? nullptr : &description->second);
			ImGui::PushFont(nullptr, ImGui::GetFontSize() * m_colors.annotationPopupTextSize);
			ImGui::PushStyleColor(ImGuiCol_Text, m_colors.annotationPopupTextColor);
			ImGui::PushStyleColor(ImGuiCol_PopupBg, m_colors.annotationPopupBackgroundColor);
			ImGui::BeginTooltip();
			if (currentlyHoveredPin) {
				ImGui::Text("%s\n[%s]%s",
				            currentlyHoveredPart->name.c_str(),
				            (currentlyHoveredPin ? currentlyHoveredPin->name.c_str() : " "),
				            (currentlyHoveredPin && currentlyHoveredPin->net ? currentlyHoveredPin->net->name.c_str() : " "));
				const std::string &owner = currentlyHoveredPin->original_component_name.empty()
				                                ? currentlyHoveredPart->original_name
				                                : currentlyHoveredPin->original_component_name;
				auto description = m_boardState.datasheetPinDescriptions.find(owner + ":" + currentlyHoveredPin->original_number);
				if (description != m_boardState.datasheetPinDescriptions.end() && !description->second.empty())
					ImGui::TextWrapped("%s", description->second.c_str());
			} else {
				ImGui::Text("%s", currentlyHoveredPart->name.c_str());
			}
			if (SupportsComponentValue(currentlyHoveredPart->component_type)) {
				const auto &value = m_boardState.GetComponentMeasurement(currentlyHoveredPart->original_name);
				if (!value.empty()) ImGui::Text("%s", FormatMeasurement(value).c_str());
			}
			ImGui::EndTooltip();
			ImGui::PopStyleColor(2);
			ImGui::PopFont();
		}

	} // for each part on the board
}

inline void BoardView::DrawPinTooltips(ImDrawList *draw) {
	draw->ChannelsSetCurrent(kChannelAnnotations);

	if (HighlightedPinIsHovered()) {
		const std::string &owner = m_pinHighlightedHovered->original_component_name.empty()
		                                ? m_pinHighlightedHovered->GetComponent()->original_name
		                                : m_pinHighlightedHovered->original_component_name;
		auto description = m_boardState.datasheetPinDescriptions.find(owner + ":" + m_pinHighlightedHovered->original_number);
		SetDatasheetTooltipWidth(description == m_boardState.datasheetPinDescriptions.end() ? nullptr : &description->second);
		ImGui::PushFont(nullptr, ImGui::GetFontSize() * m_colors.annotationPopupTextSize);
		ImGui::PushStyleColor(ImGuiCol_Text, m_colors.annotationPopupTextColor);
		ImGui::PushStyleColor(ImGuiCol_PopupBg, m_colors.annotationPopupBackgroundColor);
		ImGui::BeginTooltip();
		ImGui::Text("%s[%s]\n%s",
		            m_pinHighlightedHovered->GetComponent()->name.c_str(),
		            m_pinHighlightedHovered->name.c_str(),
		            m_pinHighlightedHovered->net ? m_pinHighlightedHovered->net->name.c_str() : "");
		if (description != m_boardState.datasheetPinDescriptions.end() && !description->second.empty())
			ImGui::TextWrapped("%s", description->second.c_str());
		ImGui::EndTooltip();
		ImGui::PopStyleColor(2);
		ImGui::PopFont();
	}
}

// Returns the point on the boundary of [box_min,box_max] along the ray from
// box center toward 'target'. Used to find the arrow's attachment point on the label box.
static ImVec2 BoxEdgeToward(ImVec2 target, ImVec2 box_min, ImVec2 box_max) {
	ImVec2 c  = {(box_min.x + box_max.x) * 0.5f, (box_min.y + box_max.y) * 0.5f};
	float dx  = target.x - c.x;
	float dy  = target.y - c.y;
	float hw  = (box_max.x - box_min.x) * 0.5f;
	float hh  = (box_max.y - box_min.y) * 0.5f;
	if (fabsf(dx) < 0.5f && fabsf(dy) < 0.5f) return c;
	float tx  = (fabsf(dx) > 0.001f) ? hw / fabsf(dx) : FLT_MAX;
	float ty  = (fabsf(dy) > 0.001f) ? hh / fabsf(dy) : FLT_MAX;
	float t   = std::min(tx, ty);
	if (t >= 1.0f) return target;
	return {c.x + dx * t, c.y + dy * t};
}

inline void BoardView::DrawAnnotations(ImDrawList *draw) {
	if (!config.showAnnotations) return;

	ImFont  *font      = ImGui::GetIO().Fonts->Fonts[0];
	float    font_size = ImGui::GetFontSize() * m_colors.annotationPopupTextSize;
	float    line_h    = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, "A").y;
	float    pad       = DPIF(6.0f);
	float    th        = DPIF(1.5f);

	for (auto &ann : m_annotations.annotations) {
		if (ann.side != m_current_side) continue;

		ImVec2 pin_s   = CoordToScreen(ann.x,  ann.y);
		ImVec2 label_s = CoordToScreen(ann.lx, ann.ly);

		// Split note into lines and measure
		std::vector<std::pair<std::string, float>> lines; // {text, width}
		float text_w = 0.0f;
		{
			const std::string &note = ann.note;
			size_t start = 0;
			while (true) {
				size_t end = note.find('\n', start);
				std::string seg = (end == std::string::npos) ? note.substr(start) : note.substr(start, end - start);
				float w = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, seg.c_str()).x;
				lines.push_back({seg, w});
				if (w > text_w) text_w = w;
				if (end == std::string::npos) break;
				start = end + 1;
			}
		}
		float text_h = (float)lines.size() * line_h + ((float)lines.size() - 1) * DPIF(2.0f);

		// Label box
		float bw2 = text_w * 0.5f + pad;
		float bh2 = text_h * 0.5f + pad;
		ImVec2 box_min = {label_s.x - bw2, label_s.y - bh2};
		ImVec2 box_max = {label_s.x + bw2, label_s.y + bh2};

		// Cache for hit testing
		ann.box_x0 = box_min.x; ann.box_y0 = box_min.y;
		ann.box_x1 = box_max.x; ann.box_y1 = box_max.y;

		// Box fill + border
		draw->AddRectFilled(box_min, box_max, m_colors.annotationPopupBackgroundColor, DPIF(3.0f));
		draw->AddRect(box_min, box_max,
		              ann.hovered ? m_colors.annotationPartAliasColor : m_colors.annotationBoxColor,
		              DPIF(3.0f), 0, th);

		// Draw each line with alignment
		float y_cursor = box_min.y + pad;
		for (auto &[seg, lw] : lines) {
			float tx;
			if (ann.align == 0)      tx = box_min.x + pad;           // left
			else if (ann.align == 2) tx = box_max.x - pad - lw;      // right
			else                     tx = label_s.x - lw * 0.5f;     // center
			draw->AddText(font, font_size, ImVec2(tx, y_cursor), m_colors.annotationPopupTextColor, seg.c_str());
			y_cursor += line_h + DPIF(2.0f);
		}

		// Arrow from label box edge to pin anchor
		ImVec2 edge = BoxEdgeToward(pin_s, box_min, box_max);
		float  edx  = pin_s.x - edge.x;
		float  edy  = pin_s.y - edge.y;
		float  elen = sqrtf(edx * edx + edy * edy);
		if (elen > 1.0f) {
			draw->AddLine(edge, pin_s, m_colors.annotationStalkColor, th);
			// Arrowhead at pin
			float  dnx = edx / elen, dny = edy / elen;
			float  pnx = -dny,       pny =  dnx;
			float  ar  = DPIF(5.0f);
			ImVec2 ah_a = {pin_s.x - dnx * ar + pnx * ar * 0.45f,
			               pin_s.y - dny * ar + pny * ar * 0.45f};
			ImVec2 ah_b = {pin_s.x - dnx * ar - pnx * ar * 0.45f,
			               pin_s.y - dny * ar - pny * ar * 0.45f};
			draw->AddTriangleFilled(pin_s, ah_a, ah_b, m_colors.annotationStalkColor);
		}

		// Pin anchor dot
		draw->AddCircleFilled(pin_s, DPIF(3.0f), m_colors.annotationStalkColor, 8);
	}
}

bool BoardView::HighlightedPinIsHovered(void) {
	ImVec2 mp  = ImGui::GetMousePos();
	ImVec2 mpc = ScreenToCoord(mp.x, mp.y); // it's faster to compute this once than convert all pins

	m_pinHighlightedHovered = nullptr;

	auto pinHovered = [&](const std::shared_ptr<Pin> &p) {
		if (!p || !BoardElementIsVisible(p)) return false;
		const double dx = double(mpc.x) - p->position.x;
		const double dy = double(mpc.y) - p->position.y;
		const double r  = p->diameter;
		return dx * dx + dy * dy < r * r;
	};

	/*
	 * See if any of the pins listed in the m_pinHighlighted vector are hovered over
	 */
	for (auto &p : m_pinHighlighted) {
		if (pinHovered(p)) {
			m_pinHighlightedHovered = p;
			return true;
		}
	}

	/*
	 * See if any of the pins in the same network as the SELECTED pin (single) are hovered
	 */
	if (m_pinSelected && m_pinSelected->net) {
		for (auto &p : m_board->Pins()) {
			if (p->net == m_pinSelected->net && pinHovered(p)) {
				m_pinHighlightedHovered = p;
				return true;
			}
		}
	}

	/*
	 * See if any pins of a highlighted part are hovered
	 */
	for (auto &part : m_partHighlighted) {
		for (auto &p : part->pins) {
			if (pinHovered(p)) {
				m_pinHighlightedHovered = p;
				return true;
			}
		}
	}

	return false;
}

int BoardView::AnnotationIsHovered(void) {
	ImVec2 mp       = ImGui::GetMousePos();
	bool is_hovered = false;
	int i           = 0;

	const bool canvasHovered = ImGui::IsWindowHovered();
	m_annotation_last_hovered = 0;

	for (auto &ann : m_annotations.annotations) {
		// Use box bounds cached by DrawAnnotations; skip if not yet rendered
		bool hit = canvasHovered && ann.side == m_current_side && (ann.box_x0 != ann.box_x1)
		    && mp.x >= ann.box_x0 && mp.x <= ann.box_x1
		    && mp.y >= ann.box_y0 && mp.y <= ann.box_y1;
		if (hit) {
			ann.hovered               = true;
			is_hovered                = true;
			m_annotation_last_hovered = i;
		} else {
			ann.hovered = false;
		}
		i++;
	}

	return is_hovered;
}

/*
 * TODO
 * EXPERIMENTAL, draw an area around selected pins
 */
void BoardView::DrawSelectedPins(ImDrawList *draw) {
	std::vector<ImVec2> pl;
	if ((m_pinHighlighted.size()) < 3) return;
	for (auto &p : m_pinHighlighted) {
		pl.push_back(CoordToScreen(p->position.x, p->position.y));
	}
	std::vector<ImVec2> hull = VHConvexHull(pl);
	if (hull.size() > 3) {
		draw->AddConvexPolyFilled(hull.data(), hull.size(), 0x660000ff);
	}
}

static void AppendBoardGeometry(ImDrawList &target, const ImDrawList &source) {
	static_assert(sizeof(ImDrawIdx) == 4, "Board geometry uses 32-bit ImGui indices");
	if (source.IdxBuffer.empty()) return;
	const unsigned int firstIndex = target.IdxBuffer.Size;
	const unsigned int firstVertex = target.VtxBuffer.Size;

	// Reserve an independent draw command, then append the cached output with
	// indices relative to this frame's window background and image.
	if (target.CmdBuffer.back().ElemCount) target.AddDrawCmd();
	target.PrimReserve(source.IdxBuffer.Size, source.VtxBuffer.Size);
	memcpy(target._VtxWritePtr, source.VtxBuffer.Data, source.VtxBuffer.Size * sizeof(ImDrawVert));
	target._VtxWritePtr += source.VtxBuffer.Size;
	for (ImDrawIdx index : source.IdxBuffer) *target._IdxWritePtr++ = firstVertex + index;
	target._VtxCurrentIdx += source.VtxBuffer.Size;
	target.CmdBuffer.pop_back();
	for (auto command : source.CmdBuffer) {
		if (!command.ElemCount) continue;
		command.IdxOffset += firstIndex;
		target.CmdBuffer.push_back(command);
	}
	target.AddDrawCmd();
}

void BoardView::DrawBoard() {
	if (!m_file || !m_board) return;

	ImDrawList &window = *ImGui::GetWindowDrawList();
	if (!m_cachedDrawList) m_cachedDrawList.reset(new ImDrawList(nullptr));
	ImDrawList &geometry = *m_cachedDrawList;
	const auto texture = window._CmdHeader.TexRef;
	const auto clip = window._CmdHeader.ClipRect;
	const auto cachedClip = geometry._CmdHeader.ClipRect;
	const float fontSize = ImGui::GetFontSize();
	if (m_needsRedraw || fontSize != m_cachedFontSize || geometry._CmdHeader.TexRef != texture ||
	    clip.x != cachedClip.x || clip.y != cachedClip.y || clip.z != cachedClip.z || clip.w != cachedClip.w) {
		geometry._SetDrawListSharedData(ImGui::GetDrawListSharedData());
		geometry._ResetForNewFrame();
		geometry.PushClipRect(ImVec2(clip.x, clip.y), ImVec2(clip.z, clip.w));
		geometry.PushTexture(texture);
		geometry.ChannelsSplit(NUM_DRAW_CHANNELS);
		OutlineGenFillDraw(&geometry, config.boardFillSpacing, 1);
		DrawOutline(&geometry);
		DrawParts(&geometry);
		DrawPins(&geometry);
		DrawPadConnections(&geometry);
		geometry.ChannelsMerge();
		// Only geometry generation needs the ImGui context.
		geometry._SetDrawListSharedData(nullptr);
		m_cachedFontSize = fontSize;
		// If the font atlas grew mid-draw, earlier commands still use the old
		// texture and UVs. They are valid for this frame only.
		m_needsRedraw = geometry._CmdHeader.TexRef != texture;
	}

	AppendBoardGeometry(window, geometry);
	DrawPadConnectionPreview(&window);
	if (!m_drawingDaughterboardOutline && !m_transformingDaughterboardOutline) {
		DrawPartTooltips(&window);
		if (!m_showContextMenu && m_dragging_token != 2) AnnotationIsHovered();
	}
	DrawAnnotations(&window);
}
/** end of drawing region **/

int qsort_netstrings(const void *a, const void *b) {
	const char *sa = *(const char **)a;
	const char *sb = *(const char **)b;
	return strcmp(sa, sb);
}

ImVec2 BoardView::CoordToScreen(float x, float y, float w) {
	float side = m_current_side ? -1.0f : 1.0f;
	float tx   = side * m_scale * (x + w * (m_dx - m_mx));
	float ty   = -1.0f * m_scale * (y + w * (m_dy - m_my));
	// The sidebar moves the viewport center by half its width. Apply that
	// translation to absolute points so saved pan offsets still center correctly.
	const float offset = w * m_sidebar_width * 0.5f;
	switch (m_rotation) {
		case 0: return ImVec2(offset + tx, ty);
		case 1: return ImVec2(offset - ty, tx);
		case 2: return ImVec2(offset - tx, -ty);
		default: return ImVec2(offset + ty, -tx);
	}
}

ImVec2 BoardView::ScreenToCoord(float x, float y, float w) {
	x -= w * m_sidebar_width * 0.5f;
	float tx, ty;

	switch (m_rotation) {
		case 0:
			tx = x;
			ty = y;
			break;
		case 1:
			tx = y;
			ty = -x;
			break;
		case 2:
			tx = -x;
			ty = -y;
			break;
		default:
			tx = -y;
			ty = x;
			break;
	}
	float side     = m_current_side ? -1.0f : 1.0f;
	float invscale = 1.0f / m_scale;

	tx = tx * side * invscale + w * (m_mx - m_dx);
	ty = ty * -1.0f * invscale + w * (m_my - m_dy);

	return ImVec2(tx, ty);
}

bool BoardView::BoardElementIsVisible(const std::shared_ptr<Component> &comp) const {
	if (!comp) return true;
	if (comp->board_side != m_current_side && comp->board_side != kBoardSideBoth) return false;
	return ComponentIsPresentInActiveRevision(comp.get());
}

bool BoardView::BoardElementIsVisible(const std::shared_ptr<Pin> &pin) const {
	if (!pin) return true;
	if (pin->board_side != m_current_side && pin->board_side != kBoardSideBoth) return false;
	if (auto comp = pin->GetComponent()) {
		if (!ComponentIsPresentInActiveRevision(comp.get())) return false;
	}
	return true;
}

bool BoardView::BoardElementIsVisible(const std::shared_ptr<BoardElement> &be) const {
	if (!be) return true; // no element? => no board side info
	if (be->board_side != m_current_side && be->board_side != kBoardSideBoth) return false;
	if (auto *comp = dynamic_cast<const Component *>(be.get())) {
		return ComponentIsPresentInActiveRevision(comp);
	}
	if (auto *pin = dynamic_cast<const Pin *>(be.get())) {
		if (auto comp = pin->GetComponent()) {
			return ComponentIsPresentInActiveRevision(comp.get());
		}
	}
	return true;
}

inline bool BoardView::IsVisibleScreen(float x, float y, float radius) {
	return x + radius >= m_sidebar_width && x - radius <= m_sidebar_width + m_board_surface.x &&
	       y + radius >= m_menu_height && y - radius <= m_menu_height + m_board_surface.y;
}
