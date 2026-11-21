#include "platform.h" // Should be kept first
#include "BoardView.h"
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

static void DrawDashedLine(ImDrawList *draw, ImVec2 a, ImVec2 b, ImU32 col, float thickness, float dash_len = 8.0f, float gap_len = 6.0f) {
	float dx = b.x - a.x, dy = b.y - a.y;
	float total = sqrtf(dx * dx + dy * dy);
	if (total < 1.0f) return;
	float nx = dx / total, ny = dy / total;
	float t = 0.0f;
	bool drawing = true;
	while (t < total) {
		float seg = drawing ? dash_len : gap_len;
		float t2 = std::min(t + seg, total);
		if (drawing)
			draw->AddLine({a.x + nx * t, a.y + ny * t}, {a.x + nx * t2, a.y + ny * t2}, col, thickness);
		t = t2;
		drawing = !drawing;
	}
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

	for (auto &p : m_board->Pins()) {
		if (p->component && !ComponentIsPresentInActiveRevision(p->component.get())) continue;

		if (p->net == m_pinSelected->net) {
			uint32_t col = m_colors.pinNetWebColor;
			if (!BoardElementIsVisible(p->component)) {
				col = m_colors.pinNetWebOSColor;
				draw->AddCircle(CoordToScreen(p->position.x, p->position.y), p->diameter * m_scale, col, 16);
			}

			ImVec2 dst = CoordToScreen(p->position.x, p->position.y);

			// Test pad: either the pin itself is a probe/test-pad contact, or the whole
			// part is a TP-prefixed test-pad component (ClassifyByRefdes -> kComponentTypeTestPad).
			bool is_test_pad = (p->type == Pin::kPinTypeTestPad) ||
			                   (p->component && p->component->component_type == kComponentTypeTestPad);
			// DNP: marked at the whole-component level, or just this one pin.
			bool is_dnp = p->component && ComponentIsEmpty(p->component->original_name);
			if (!is_dnp && !m_boardState.pinEmpty.empty()) {
				std::string pin_key = p->component->original_name + ":" + p->original_number;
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
	}

	return;
}

inline void BoardView::DrawPins(ImDrawList *draw) {

	uint32_t cmask  = 0xFFFFFFFF;
	uint32_t omask  = 0x00000000;
	float threshold = 0;
	auto io         = ImGui::GetIO();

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
		threshold      = 2.0f;
	}
	if (config.pinSizeThresholdLow > threshold) threshold = config.pinSizeThresholdLow;

	draw->ChannelsSetCurrent(kChannelPins);

	if (m_pinSelected) DrawNetWeb(draw);

	for (auto &pin : m_board->Pins()) {
		float psz           = pin->diameter * m_scale;
		uint32_t fill_color = 0xFFFF8888; // fallback fill colour
		uint32_t text_color = m_colors.pinDefaultTextColor;
		float text_size_mult = m_colors.pinDefaultTextSize;
		uint32_t color      = (m_colors.pinDefaultColor & cmask) | omask;
		bool fill_pin       = false;
		bool show_text      = false;
		bool draw_ring      = true;

		// continue if pin is not visible anyway
		if (!BoardElementIsVisible(pin)) continue;

		ImVec2 pos = CoordToScreen(pin->position.x, pin->position.y);
		{
			if (!IsVisibleScreen(pos.x, pos.y, psz)) continue;
		}

		if ((!m_pinSelected) && (psz < threshold)) continue;

		// color & text depending on app state & pin type

		{
			/*
			 * Pins resulting from a net search
			 */
			if (contains(pin, m_pinHighlighted)) {
				text_size_mult = m_colors.pinSelectedTextSize;
				if (psz < config.fontSize / 2 * text_size_mult) psz = config.fontSize / 2 * text_size_mult;
				text_color = m_colors.pinSelectedTextColor;
				fill_color = m_colors.pinSelectedFillColor;
				color      = m_colors.pinSelectedColor;
				// text_color = color = m_colors.pinSameNetColor;
				fill_pin  = true;
				show_text = true;
				draw_ring = true;
				threshold = 0;
				//				draw->AddCircle(ImVec2(pos.x, pos.y), psz * pinHaloDiameter, ImColor(0xff0000ff), 32);
			}

			/*
			 * If the part is selected, as part of search or otherwise
			 */
			if (PartIsHighlighted(pin->component)) {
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
			if (pin->component->visualmode == pin->component->CVMSelected) {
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
			} else {
				if (pin->net->is_ground) {
					color      = (m_colors.pinGroundColor & cmask) | omask;
					fill_color = m_colors.pinGroundFillColor;
					fill_pin   = true;
				} else if (pin->net->is_power) {
					color      = (m_colors.pinPowerColor & cmask) | omask;
					fill_color = m_colors.pinPowerFillColor;
					fill_pin   = true;
				}
			}

			// Color by component type (lower priority than net-based coloring)
			if (!pin->net || (!pin->net->is_ground && !pin->net->is_power)) {
				if (m_colors.GetPinColors(pin->component->component_type, cmask, omask, color, fill_color))
					fill_pin = true;
			}

			// Test pad overrides all passive coloring (ground/power/type) but yields to selection highlights
			if (pin->type == Pin::kPinTypeTestPad) {
				color      = (m_colors.pinTestPadColor & cmask) | omask;
				fill_color = (m_colors.pinTestPadFillColor & cmask) | omask;
				show_text  = false;
			}

			// pin is on the same net as selected pin: highlight > rest
			if (m_pinSelected && pin->net == m_pinSelected->net) {
				text_size_mult = m_colors.pinSameNetTextSize;
				if (psz < config.fontSize / 2 * text_size_mult) psz = config.fontSize / 2 * text_size_mult;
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
				if (psz < config.fontSize / 2 * text_size_mult) psz = config.fontSize / 2 * text_size_mult;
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
				if (pin->component->pins.size() >= static_cast<unsigned int>(config.pinA1threshold)) { // config.pinA1threshold is never negative
					color = fill_color = m_colors.pinA1PadColor;
					fill_pin           = m_colors.pinA1PadColor;
					draw_ring          = false;
				}
			}

			// don't show text if it doesn't make sense
			if (pin->component->pins.size() <= 1) show_text = false;
			if (pin->type == Pin::kPinTypeTestPad) show_text = false;

		}

		// Track component type for DNP and test-pad symbol drawing
		bool pin_is_test_pad = (pin->type == Pin::kPinTypeTestPad);

		// DNP override: gray fill + no ring so the pin looks absent
		bool pin_is_dnp = false;
		if (!m_boardState.pinEmpty.empty()) {
			std::string pin_key = pin->component->original_name + ":" + pin->original_number;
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

			/*
			 * if we're going to be showing the text of a pin, then we really
			 * should make sure that the drawn pin is at least as big as a single
			 * character so it doesn't look messy
			 */
			if ((show_text) && (psz < config.fontSize / 2 * text_size_mult)) psz = config.fontSize / 2 * text_size_mult;

			switch (pin->type) {
				case Pin::kPinTypeTestPad:
					if ((psz > 3) && (!config.slowCPU)) {
						draw->AddCircleFilled(ImVec2(pos.x, pos.y), psz, fill_color, segments);
						draw->AddCircle(ImVec2(pos.x, pos.y), psz, color, segments);
					} else if (psz > threshold) {
						draw->AddRectFilled(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), fill_color);
					}
					break;
				default:
					if ((psz > 3) && (psz > threshold)) {
						if (config.pinShapeSquare || config.slowCPU) {
							if (fill_pin)
								draw->AddRectFilled(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), fill_color);
							if (draw_ring) draw->AddRect(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), color);
						} else {
							if (fill_pin) draw->AddCircleFilled(ImVec2(pos.x, pos.y), psz, fill_color, segments);
							if (draw_ring) draw->AddCircle(ImVec2(pos.x, pos.y), psz, color, segments);
						}
					} else if (psz > threshold) {
						if (fill_pin) draw->AddRectFilled(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), fill_color);
						if (draw_ring) draw->AddRect(ImVec2(pos.x - h, pos.y - h), ImVec2(pos.x + h, pos.y + h), color);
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

			// Test pad crosshair symbol below the pin
			if (pin_is_test_pad && !pin_is_dnp && psz > 5.0f) {
				uint32_t tp_c = (m_colors.pinTestPadColor & cmask) | omask;
				float arm     = psz * 0.5f;
				float sym_y   = pos.y + psz + 1.5f + arm;
				draw->AddLine(ImVec2(pos.x - arm, sym_y),        ImVec2(pos.x + arm, sym_y),        tp_c, 1.5f);
				draw->AddLine(ImVec2(pos.x,        sym_y - arm), ImVec2(pos.x,        sym_y + arm), tp_c, 1.5f);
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
				const char *net_name_str = pin->net ? pin->net->name.c_str() : "";

				// Ball/pin function label (e.g. "EN", "MODE") -- only surfaced while the owning
				// IC (or one of its own pins) is actually selected, so boards aren't cluttered
				// with annotations except when a rail like 3V3 fans out to several named balls.
				std::string func_str;
				if (pin->component && !pin->original_number.empty() &&
				    (pin->component->visualmode == pin->component->CVMSelected || PartIsHighlighted(pin->component))) {
					auto fit = m_boardState.pinFunctions.find(pin->component->original_name + ":" + pin->original_number);
					if (fit != m_boardState.pinFunctions.end()) func_str = fit->second;
				}
				bool show_function = !func_str.empty();

				std::string text = (show_function ? func_str + "\n" : std::string()) + pin->name + "\n" + net_name_str;
				ImFont *font = ImGui::GetIO().Fonts->Fonts[0]; // Default font
				ImVec2 text_size_normalized = font->CalcTextSizeA(1.0f, FLT_MAX, 0.0f, text.c_str());

				float maxfontwidth = psz * 2.125/ text_size_normalized.x; // Fit horizontally with 6.75% overflow (should still avoid colliding with neighbours)
				maxfontwidth = std::min(Fonts::MAX_FONT_SIZE, maxfontwidth); // Clamp to try not to overflow texture size
				float line_count = show_function ? 3.0f : 2.0f;
				float maxfontheight = psz * (0.75f * line_count) / text_size_normalized.y; // same per-line height ratio as the 2-line case, extended to 3 lines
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
	}
}

inline void BoardView::DrawParts(ImDrawList *draw) {
	// float psz = (float)m_pinDiameter * 0.5f * m_scale;
	double angle;
	double distance = 0;
	uint32_t color = m_colors.partOutlineColor;
	//	int rendered   = 0;

	draw->ChannelsSetCurrent(kChannelPolylines);
	/*
	 * If a pin has been selected, we mask out the colour to
	 * enhance (relatively) the appearance of the pin(s)
	 */
	if (config.pinSelectMasks && ((m_pinSelected) || m_pinHighlighted.size())) {
		color = (m_colors.partOutlineColor & m_colors.selectedMaskParts) | m_colors.orMaskParts;
	}

	for (auto &part : m_board->Components()) {
		int pincount = 0;
		double min_x = 0.0, min_y = 0.0, max_x = 0.0, max_y = 0.0, aspect;
		std::vector<ImVec2> pva;
		std::array<ImVec2, 4> dbox; // default box, if there's nothing else claiming to render the part different.

		if (part->is_dummy()) continue;

		/*
		 *
		 * When we first load the board, the outline of each part isn't (yet) rendered
		 * or determined/calculated.  So, the first time we display the board we
		 * compute the outline and store it for later.
		 *
		 * This also sets the pin diameters too.
		 *
		 */
		if (!part->outline_done) { // should only need to do this once for most parts
			if (part->pins.size() == 0) {
				if (debug) fprintf(stderr, "WARNING: Drawing empty part %s\n", part->name.c_str());
				draw->AddRect(CoordToScreen(part->p1.x + DPIF(10), part->p1.y + DPIF(10)),
				              CoordToScreen(part->p2.x - DPIF(10), part->p2.y - DPIF(10)),
				              0xff0000ff);
				draw->AddText(
				    CoordToScreen(part->p1.x + DPIF(10), part->p1.y - DPIF(50)), m_colors.partTextColor, part->name.c_str());
				continue;
			}

			for (auto &pin : part->pins) {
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

			part->omin        = ImVec2(min_x, min_y);
			part->omax        = ImVec2(max_x, max_y);
			part->centerpoint = ImVec2((max_x - min_x) / 2 + min_x, (max_y - min_y) / 2 + min_y);

			distance = sqrt((max_x - min_x) * (max_x - min_x) + (max_y - min_y) * (max_y - min_y));

			float pin_radius = m_pinDiameter / 2.0f;

			/*
			 *
			 * Determine the size of our part's pin radius based on the distance
			 * between the extremes of the pin coordinates.
			 *
			 * All the figures below are determined empirically rather than any
			 * specific formula.
			 *
			 */
			if ((pincount < 4) && part->component_type != kComponentTypeIC && part->component_type != kComponentTypeTransistor) {

				if ((distance > 52) && (distance < 57)) {
					// 0603
					pin_radius = 15;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}

				} else if ((distance > 247) && (distance < 253)) {
					// SMC diode?
					pin_radius = 50;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}

				} else if ((distance > 195) && (distance < 199)) {
					// Inductor?
					pin_radius = 50;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}

				} else if ((distance > 165) && (distance < 169)) {
					// SMB diode?
					pin_radius = 35;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}

				} else if ((distance > 101) && (distance < 109)) {
					// SMA diode / tant cap
					pin_radius = 30;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}

				} else if ((distance > 108) && (distance < 112)) {
					// 1206
					pin_radius = 30;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}

				} else if ((distance > 64) && (distance < 68)) {
					// 0805
					pin_radius = 25;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}

				} else if ((distance > 18) && (distance < 22)) {
					// 0201 cap/resistor?
					pin_radius = 5;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}
				} else if ((distance > 28) && (distance < 32)) {
					// 0402 cap/resistor
					pin_radius = 10;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}
				}
			}

			// TODO: pin radius is stored in Pin object
			//
			//
			//
			min_x -= pin_radius;
			max_x += pin_radius;
			min_y -= pin_radius;
			max_y += pin_radius;

			if ((max_y - min_y) < 0.01)
				aspect = 0;
			else
				aspect = (max_x - min_x) / (max_y - min_y);

			dbox[0].x = dbox[3].x = min_x;
			dbox[1].x = dbox[2].x = max_x;
			dbox[0].y = dbox[1].y = min_y;
			dbox[3].y = dbox[2].y = max_y;

			/*
			 * Draw all 2~3 pin devices as if they're not orthagonal.  It's a bit more
			 * CPU
			 * overhead but it keeps the code simpler and saves us replicating things.
			 */

			if ((pincount == 3) && (abs(aspect > 0.5)) &&
			    (part->component_type == kComponentTypeDiode || part->component_type == kComponentTypeTransistor)) {

				part->outline = dbox;
				part->outline_done = true;

				part->hull.clear();
				for (auto &pin : part->pins) {
					part->hull.push_back({pin->position.x, pin->position.y});
				}

				/*
				 * handle all other devices not specifically handled above
				 */
			} else if ((pincount > 1) && (pincount < 4) &&
			           (part->component_type == kComponentTypeCapacitor ||
			            part->component_type == kComponentTypeResistor  ||
			            part->component_type == kComponentTypeInductor  ||
			            part->component_type == kComponentTypeDiode)) {
				double dx, dy;
				double tx, ty;
				double armx, army;

				dx    = part->pins[1]->position.x - part->pins[0]->position.x;
				dy    = part->pins[1]->position.y - part->pins[0]->position.y;
				angle = atan2(dy, dx);

				if ((part->component_type == kComponentTypeInductor) && (distance > 50)) {
					pin_radius = 15;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}
					army = distance / 2;
					armx = pin_radius;
				} else if ((part->component_type == kComponentTypeCapacitor) && (distance > 90)) {
					double mpx, mpy;

					pin_radius = 15;
					for (auto &pin : part->pins) {
						pin->diameter = pin_radius; // * 0.05;
					}
					army = distance / 2 - distance / 4;
					armx = pin_radius;

					mpx = dx / 2 + part->pins[0]->position.x;
					mpy = dy / 2 + part->pins[0]->position.y;
					VHRotateV(&mpx, &mpy, dx / 2 + part->pins[0]->position.x, dy / 2 + part->pins[0]->position.y, angle);

					part->expanse        = distance;
					part->centerpoint.x  = mpx;
					part->centerpoint.y  = mpy;

				} else {
					armx = army = pin_radius;
				}

				// TODO: Compact this bit of code, maybe. It works at least.
				tx = part->pins[0]->position.x - armx;
				ty = part->pins[0]->position.y - army;
				VHRotateV(&tx, &ty, part->pins[0]->position.x, part->pins[0]->position.y, angle);
				// a = CoordToScreen(tx, ty);
				part->outline[0].x = tx;
				part->outline[0].y = ty;

				tx = part->pins[0]->position.x - armx;
				ty = part->pins[0]->position.y + army;
				VHRotateV(&tx, &ty, part->pins[0]->position.x, part->pins[0]->position.y, angle);
				// b = CoordToScreen(tx, ty);
				part->outline[1].x = tx;
				part->outline[1].y = ty;

				tx = part->pins[1]->position.x + armx;
				ty = part->pins[1]->position.y + army;
				VHRotateV(&tx, &ty, part->pins[1]->position.x, part->pins[1]->position.y, angle);
				// c = CoordToScreen(tx, ty);
				part->outline[2].x = tx;
				part->outline[2].y = ty;

				tx = part->pins[1]->position.x + armx;
				ty = part->pins[1]->position.y - army;
				VHRotateV(&tx, &ty, part->pins[1]->position.x, part->pins[1]->position.y, angle);
				// d = CoordToScreen(tx, ty);
				part->outline[3].x = tx;
				part->outline[3].y = ty;

				part->outline_done = true;

				// rendered = 1;

			} else {

				/*
				 * If we have (typically) a connector with a non uniform pin distribution
				 * then we can try use the minimal bounding box algorithm
				 * to give it a more sane outline
				 */
				if ((pincount >= 4) &&
			    (part->component_type == kComponentTypeIC ||
			     part->component_type == kComponentTypeConnector ||
			     part->component_type == kComponentTypeInductor)) {
					// Find our hull
					std::vector<ImVec2> hull = VHConvexHull(pva);

					// If we had a valid hull, then find the MBB for it
					if (hull.size() > 0) {
						part->hull = hull;

						std::array<ImVec2, 4> bbox = VHMBBCalculate(hull, pin_radius);
						part->outline = bbox;
						part->outline_done = true;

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
					part->outline = dbox;
					part->outline_done = true;
				}
			}

			//			if (rendered == 0) {
			//				fprintf(stderr, "Part wasn't rendered (%s)\n", part->name.c_str());
			//			}

		} // if !outline_done

		// Saved sizes must wait until the normal outline builder has produced valid geometry.
		auto size_it = m_boardState.componentSizes.find(part->original_name);
		if (size_it != m_boardState.componentSizes.end() && !part->saved_size_applied)
			ResizeComponentTo(part, size_it->second.w, size_it->second.h);

		if (!ComponentIsPresentInActiveRevision(part.get())) continue;
		if (!BoardElementIsVisible(part) && !PartIsHighlighted(part)) continue;

		if (part->outline_done) {

			/*
			 * Draw the bounding box for the part
			 */
			ImVec2 a, b, c, d;

			a = ImVec2(CoordToScreen(part->outline[0].x, part->outline[0].y));
			b = ImVec2(CoordToScreen(part->outline[1].x, part->outline[1].y));
			c = ImVec2(CoordToScreen(part->outline[2].x, part->outline[2].y));
			d = ImVec2(CoordToScreen(part->outline[3].x, part->outline[3].y));

			bool part_is_empty = ComponentIsEmpty(part->original_name);
			bool masked        = config.pinSelectMasks && (m_pinSelected || m_pinHighlighted.size());
			auto masked_color  = [&](uint32_t c) -> uint32_t {
				return masked ? (c & m_colors.selectedMaskParts) | m_colors.orMaskParts : c;
			};

			bool part_is_capacitor      = (part->component_type == kComponentTypeCapacitor);
			bool part_is_diode          = (part->component_type == kComponentTypeDiode);
			bool part_is_diode_reversed = false;
			if (part_is_diode) {
				auto mt_it = m_boardState.componentMeasurements.find(part->original_name);
				if (mt_it != m_boardState.componentMeasurements.end()) {
					std::string mval = mt_it->second;
					for (auto &ch : mval) ch = (char)tolower((unsigned char)ch);
					part_is_diode_reversed = (mval == "diode");
				}
			}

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

			// if (config.fillParts) draw->AddQuadFilled(a, b, c, d, color & 0xffeeeeee);
			if (config.fillParts && !config.slowCPU) draw->AddQuadFilled(a, b, c, d, part_fill_color);
			draw->AddQuad(a, b, c, d, part_outline_color, part_outline_thickness);
			if (part_is_empty) {
				// Draw X through empty/unpopulated components
				draw->AddLine(a, c, m_colors.partEmptyColor, m_colors.partEmptyThickness);
				draw->AddLine(b, d, m_colors.partEmptyColor, m_colors.partEmptyThickness);
			}
			if (PartIsHighlighted(part)) {
				if (config.fillParts && !config.slowCPU) draw->AddQuadFilled(a, b, c, d, m_colors.partHighlightedFillColor);
				draw->AddQuad(a, b, c, d, m_colors.partHighlightedColor, part_outline_thickness);
			}

			/*
			 * Draw the convex hull of the part if it has one
			 */
			if (!part->hull.empty()) {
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

			if (part_is_diode && !part_is_empty && part->pins.size() == 2) {
				ImVec2 p0 = CoordToScreen(part->pins[0]->position.x, part->pins[0]->position.y);
				ImVec2 p1 = CoordToScreen(part->pins[1]->position.x, part->pins[1]->position.y);
				if (part_is_diode_reversed) std::swap(p0, p1);
				float dx  = p1.x - p0.x, dy = p1.y - p0.y;
				float len = sqrtf(dx * dx + dy * dy);
				if (len >= 20.0f) {
					float dnx = dx / len, dny = dy / len; // unit vec toward cathode
					float pnx = -dny,     pny = dnx;       // perpendicular
					float mx  = (p0.x + p1.x) * 0.5f, my = (p0.y + p1.y) * 0.5f;
					float sym_r = std::min(len * 0.22f, 18.0f);
					uint32_t d_c = IM_COL32(0, 0, 0, 200);
					float th     = 1.5f;
					// Anode base (flat side) and cathode apex
					ImVec2 base_a = { mx - sym_r * dnx + sym_r * pnx, my - sym_r * dny + sym_r * pny };
					ImVec2 base_b = { mx - sym_r * dnx - sym_r * pnx, my - sym_r * dny - sym_r * pny };
					ImVec2 apex   = { mx + sym_r * dnx, my + sym_r * dny };
					float bar_w   = sym_r * 0.75f;
					ImVec2 bar_a  = { apex.x + bar_w * pnx, apex.y + bar_w * pny };
					ImVec2 bar_b  = { apex.x - bar_w * pnx, apex.y - bar_w * pny };
					// Connecting line through the symbol (pin to pin)
					draw->AddLine(p0, p1, d_c, th);
					// Filled arrowhead triangle
					draw->AddTriangleFilled(base_a, base_b, apex, d_c);
					// Cathode bar (vertical line crossing the connecting line at the apex)
					draw->AddLine(bar_a, bar_b, d_c, th);
				}
			}

			if (!part->is_dummy() && !part->name.empty()) {
				std::string text  = part->name;

				/*
				 * Draw part name (and measurement if set) inside part bounding box
				 */
				if (config.showPartName) {
					ImFont *font = ImGui::GetIO().Fonts->Fonts[0]; // Default font

					// Look up measurement value for this component
					std::string measurement;
					auto meas_it = m_boardState.componentMeasurements.find(part->original_name);
					if (meas_it != m_boardState.componentMeasurements.end() && !meas_it->second.empty()
					    && !part_is_diode_reversed) {
						measurement = FormatMeasurement(meas_it->second);
					}

					// Find max width and height of bounding box, not perfect for non-straight bounding box but good enough
					float minx = std::min({a.x, b.x, c.x, d.x});
					float miny = std::min({a.y, b.y, c.y, d.y});
					float maxx = std::max({a.x, b.x, c.x, d.x});
					float maxy = std::max({a.y, b.y, c.y, d.y});
					float maxwidth  = abs(maxx - minx) * 0.7f; // Bounding box width with 30% padding
					float maxheight = abs(maxy - miny) * 0.7f; // Bounding box height with 30% padding

					ImVec2 center = CoordToScreen(part->centerpoint.x, part->centerpoint.y);

					if (!measurement.empty()) {
						float half_height = maxheight * 0.5f;

						ImVec2 name_norm = font->CalcTextSizeA(1.0f, FLT_MAX, 0.0f, text.c_str());
						float name_fs    = std::min({maxwidth / name_norm.x, half_height / name_norm.y, (float)Fonts::MAX_FONT_SIZE});
						name_fs          = std::min(name_fs * m_colors.partTextSize, (float)Fonts::MAX_FONT_SIZE);
						ImVec2 name_size{name_norm.x * name_fs, name_norm.y * name_fs};

						ImVec2 meas_norm = font->CalcTextSizeA(1.0f, FLT_MAX, 0.0f, measurement.c_str());
						float meas_fs    = std::min({maxwidth / meas_norm.x, half_height / meas_norm.y, (float)Fonts::MAX_FONT_SIZE});
						meas_fs          = std::min(meas_fs * m_colors.annotationPopupTextSize, (float)Fonts::MAX_FONT_SIZE);
						ImVec2 meas_size{meas_norm.x * meas_fs, meas_norm.y * meas_fs};

						float top_y  = center.y - (name_size.y + meas_size.y) * 0.5f;
						float meas_y = top_y + name_size.y;
						float meas_x = center.x - meas_size.x * 0.5f;

						draw->ChannelsSetCurrent(kChannelPolylines);
						draw->AddRectFilled(
							ImVec2(meas_x - DPIF(2.0f), meas_y - DPIF(1.0f)),
							ImVec2(meas_x + meas_size.x + DPIF(2.0f), meas_y + meas_size.y + DPIF(1.0f)),
							m_colors.annotationPopupBackgroundColor,
							DPIF(2.0f));

						draw->ChannelsSetCurrent(kChannelText);
						if (name_fs > 0.f)
							draw->AddText(font, name_fs, {center.x - name_size.x * 0.5f, top_y}, m_colors.partTextColor, text.c_str());
						if (meas_fs > 0.f)
							draw->AddText(font, meas_fs, {meas_x, meas_y}, m_colors.annotationPopupTextColor, measurement.c_str());
					} else {
						// Find max font size to fit text inside bounding box
						ImVec2 text_size_normalized = font->CalcTextSizeA(1.0f, FLT_MAX, 0.0f, text.c_str());
						float maxfontwidth  = text_size_normalized.x > 0.f ? maxwidth  / text_size_normalized.x : 0.f;
						float maxfontheight = text_size_normalized.y > 0.f ? maxheight / text_size_normalized.y : 0.f;
						float maxfontsize   = std::min(maxfontwidth, maxfontheight);
						maxfontsize = std::min(Fonts::MAX_FONT_SIZE, maxfontsize); // Clamp to try not to overflow texture size
						maxfontsize = std::min(maxfontsize * m_colors.partTextSize, (float)Fonts::MAX_FONT_SIZE);

						if (maxfontsize > 0.f) {
							ImVec2 text_size{text_size_normalized.x * maxfontsize, text_size_normalized.y * maxfontsize};
							ImVec2 pos = center;
							pos.x -= text_size.x * 0.5f;
							pos.y -= text_size.y * 0.5f;
							draw->ChannelsSetCurrent(kChannelText);
							draw->AddText(font, maxfontsize, pos, m_colors.partTextColor, part->name.c_str());
						}
					}
					draw->ChannelsSetCurrent(kChannelPolylines);
				}

				/*
				 * Draw the highlighted text for selected part
				 */
				if (PartIsHighlighted(part)) {
					std::string mcode = part->mfgcode;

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
		}
	} // for each part
}

void BoardView::DrawPartTooltips(ImDrawList *draw) {
	ImVec2 spos = ImGui::GetMousePos();
	ImVec2 pos  = ScreenToCoord(spos.x, spos.y);

	if (!ImGui::IsWindowHovered()) return;

	/*
	 * I am loathing that I have to add this, but basically check every pin on the board so we can
	 * determine if we're hovering over a testpad
	 */
	for (auto &pin : m_board->Pins()) {

		if (pin->type == Pin::kPinTypeTestPad) {
			float dx   = pin->position.x - pos.x;
			float dy   = pin->position.y - pos.y;
			float dist = dx * dx + dy * dy;
			if ((dist < (pin->diameter * pin->diameter))) {
				float pd = pin->diameter * m_scale;

				draw->AddCircle(CoordToScreen(pin->position.x, pin->position.y), pd, m_colors.pinHaloColor, 32, config.pinHaloThickness);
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

	currentlyHoveredPart = nullptr;
	for (auto &part : m_board->Components()) {
		int hit = 0;
		//		auto p_part = part.get();


		// Work out if the point is inside the hull
		{
			auto poly = part->outline;

			for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
				if (((poly[i].y > pos.y) != (poly[j].y > pos.y)) &&
				    (pos.x < (poly[j].x - poly[i].x) * (pos.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x))
					hit ^= 1;
			}
		}

		// If we're inside a part
		if (hit) {
			currentlyHoveredPart = part;
			//			fprintf(stderr,"InPart: %s\n", currentlyHoveredPart->name.c_str());

			float min_dist = m_pinDiameter / 2.0f;
			min_dist *= min_dist; // all distance squared
			currentlyHoveredPin = nullptr;

			for (auto &pin : currentlyHoveredPart->pins) {
				// auto p     = pin;
				float dx   = pin->position.x - pos.x;
				float dy   = pin->position.y - pos.y;
				float dist = dx * dx + dy * dy;

				if (!BoardElementIsVisible(pin)) {
					continue;
				}

				if ((dist < (pin->diameter * pin->diameter)) && (dist < min_dist)) {
					currentlyHoveredPin = pin;
					//					fprintf(stderr,"Pinhit: %s\n",pin->number.c_str());
					min_dist = dist;
				} // if in the required diameter
			}     // for each pin in the part

			if (!BoardElementIsVisible(part) && (!currentlyHoveredPin || !BoardElementIsVisible(currentlyHoveredPin))) {
				continue;
			}

			if (part->outline_done) {

				/*
				 * Draw the bounding box for the part
				 */
				ImVec2 a, b, c, d;

				a = ImVec2(CoordToScreen(part->outline[0].x, part->outline[0].y));
				b = ImVec2(CoordToScreen(part->outline[1].x, part->outline[1].y));
				c = ImVec2(CoordToScreen(part->outline[2].x, part->outline[2].y));
				d = ImVec2(CoordToScreen(part->outline[3].x, part->outline[3].y));
				draw->AddQuad(a, b, c, d, m_colors.partHighlightedColor, 2);
			}

			draw->ChannelsSetCurrent(kChannelAnnotations);

			if (currentlyHoveredPin)
				draw->AddCircle(CoordToScreen(currentlyHoveredPin->position.x, currentlyHoveredPin->position.y),
				                currentlyHoveredPin->diameter * m_scale,
				                m_colors.pinHaloColor,
				                32,
				                config.pinHaloThickness);
			ImGui::PushFont(nullptr, ImGui::GetFontSize() * m_colors.annotationPopupTextSize);
			ImGui::PushStyleColor(ImGuiCol_Text, m_colors.annotationPopupTextColor);
			ImGui::PushStyleColor(ImGuiCol_PopupBg, m_colors.annotationPopupBackgroundColor);
			ImGui::BeginTooltip();
			if (currentlyHoveredPin) {
				ImGui::Text("%s\n[%s]%s",
				            currentlyHoveredPart->name.c_str(),
				            (currentlyHoveredPin ? currentlyHoveredPin->name.c_str() : " "),
				            (currentlyHoveredPin && currentlyHoveredPin->net ? currentlyHoveredPin->net->name.c_str() : " "));
			} else {
				ImGui::Text("%s", currentlyHoveredPart->name.c_str());
			}
			{
				auto it = m_boardState.componentMeasurements.find(currentlyHoveredPart->original_name);
				if (it != m_boardState.componentMeasurements.end() && !it->second.empty()) {
					ImGui::Text("%s", FormatMeasurement(it->second).c_str());
				}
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
		ImGui::PushFont(nullptr, ImGui::GetFontSize() * m_colors.annotationPopupTextSize);
		ImGui::PushStyleColor(ImGuiCol_Text, m_colors.annotationPopupTextColor);
		ImGui::PushStyleColor(ImGuiCol_PopupBg, m_colors.annotationPopupBackgroundColor);
		ImGui::BeginTooltip();
		ImGui::Text("%s[%s]\n%s",
		            m_pinHighlightedHovered->component->name.c_str(),
		            m_pinHighlightedHovered->name.c_str(),
		            m_pinHighlightedHovered->net ? m_pinHighlightedHovered->net->name.c_str() : "");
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
	return {c.x + dx * t, c.y + dy * t};
}

inline void BoardView::DrawAnnotations(ImDrawList *draw) {
	if (!config.showAnnotations) return;
	draw->ChannelsSetCurrent(kChannelAnnotations);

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

	/*
	 * See if any of the pins listed in the m_pinHighlighted vector are hovered over
	 */
	for (auto &p : m_pinHighlighted) {
		ImVec2 a = ImVec2(p->position.x, p->position.y);
		double r = p->diameter / 2.0f;
		if ((mpc.x > a.x - r) && (mpc.x < a.x + r) && (mpc.y > a.y - r) && (mpc.y < a.y + r)) {
			m_pinHighlightedHovered = p;
			return true;
		}
	}

	/*
	 * See if any of the pins in the same network as the SELECTED pin (single) are hovered
	 */
	for (auto &p : m_board->Pins()) {
		//	auto p   = pin.get();
		double r = p->diameter / 2.0f * m_scale;
		if (m_pinSelected && p->net == m_pinSelected->net) {
			ImVec2 a = ImVec2(p->position.x, p->position.y);
			if ((mpc.x > a.x - r) && (mpc.x < a.x + r) && (mpc.y > a.y - r) && (mpc.y < a.y + r)) {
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
			double r = p->diameter / 2.0f * m_scale;
			ImVec2 a = ImVec2(p->position.x, p->position.y);
			if ((mpc.x > a.x - r) && (mpc.x < a.x + r) && (mpc.y > a.y - r) && (mpc.y < a.y + r)) {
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

	if (!ImGui::IsWindowHovered()) return false;
	m_annotation_last_hovered = 0;

	for (auto &ann : m_annotations.annotations) {
		// Use box bounds cached by DrawAnnotations; skip if not yet rendered
		bool hit = (ann.box_x0 != ann.box_x1)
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

	if (!is_hovered) m_annotation_clicked_id = -1;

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

void BoardView::DrawBoard() {
	if (!m_file || !m_board) return;

	ImDrawList *draw = ImGui::GetWindowDrawList();
	if (!m_needsRedraw) {
		// ImDrawList owns internal buffers; restore its cached header, then restore
		// the command buffer separately below. Keep the raw copy explicit here.
		memcpy(static_cast<void *>(draw), m_cachedDrawList, sizeof(ImDrawList));
		memcpy(draw->CmdBuffer.Data, m_cachedDrawCommands.Data, m_cachedDrawCommands.Size);
		return;
	}

	// Splitting channels, drawing onto those and merging back.
	draw->ChannelsSplit(NUM_DRAW_CHANNELS);

	// We draw the Parts before the Pins so that we can ascertain the needed pin
	// size for the parts based on the part/pad geometry and spacing. -Inflex
	// OutlineGenerateFill();
	//	DrawFill(draw);
	OutlineGenFillDraw(draw, config.boardFillSpacing, 1);
	DrawOutline(draw);
	DrawParts(draw);
	//	DrawSelectedPins(draw);
	DrawPins(draw);
	// DrawPinTooltips(draw);
	DrawPartTooltips(draw);
	DrawAnnotations(draw);

	draw->ChannelsMerge();

	// Copy the new draw list and cmd buffer:
	memcpy(m_cachedDrawList, static_cast<const void *>(draw), sizeof(ImDrawList));
	int cmds_size = draw->CmdBuffer.size() * sizeof(ImDrawCmd);
	m_cachedDrawCommands.resize(cmds_size);
	memcpy(m_cachedDrawCommands.Data, draw->CmdBuffer.Data, cmds_size);
	m_needsRedraw = false;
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
	switch (m_rotation) {
		case 0: return ImVec2(tx, ty);
		case 1: return ImVec2(-ty, tx);
		case 2: return ImVec2(-tx, -ty);
		default: return ImVec2(ty, -tx);
	}
}

ImVec2 BoardView::ScreenToCoord(float x, float y, float w) {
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

bool BoardView::BoardElementIsVisible(const std::shared_ptr<BoardElement> be) {
	if (!be) return true; // no element? => no board side info

	std::shared_ptr<Component> comp = std::dynamic_pointer_cast<Component>(be);
	if (!comp) {
		auto pin = std::dynamic_pointer_cast<Pin>(be);
		if (pin) comp = pin->component;
	}
	if (comp && !ComponentIsPresentInActiveRevision(comp.get())) return false;

	if (be->board_side == m_current_side) return true;

	if (be->board_side == kBoardSideBoth) return true;

	return false;
}

inline bool BoardView::IsVisibleScreen(float x, float y, float radius) {
	if (x < -radius || y < -radius || x - radius > m_board_surface.x || y - radius > m_board_surface.y) return false;
	return true;
}
