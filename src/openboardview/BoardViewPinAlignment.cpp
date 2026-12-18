#include "platform.h"
#include "BoardView.h"
#include "vectorhulls.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace {
using Alignment = BoardState::PinAlignment;

struct FootprintAxes {
	ImVec2 origin, x, y;
	float w, h;

	explicit FootprintAxes(const Component &part) : origin(part.outline[0]) {
		x = {part.outline[1].x - origin.x, part.outline[1].y - origin.y};
		y = {part.outline[3].x - origin.x, part.outline[3].y - origin.y};
		w = std::hypot(x.x, x.y);
		h = std::hypot(y.x, y.y);
	}

	ImVec2 local(Point p) const {
		const double dx = double(p.x) - origin.x, dy = double(p.y) - origin.y;
		const double det = double(x.x) * y.y - double(y.x) * x.y;
		return {float((dx * y.y - dy * y.x) / det), float((dy * x.x - dx * x.y) / det)};
	}

	Point position(float u, float v) const {
		return {origin.x + u * x.x + v * y.x, origin.y + u * x.y + v * y.y};
	}
};

std::vector<std::string> PinKeys(const Component &part) {
	std::vector<std::string> keys;
	std::unordered_set<std::string> used;
	for (const auto &pin : part.pins) {
		const auto &owner = pin->original_component_name.empty() ? part.original_name : pin->original_component_name;
		const std::string base = owner + ":" + pin->original_number;
		std::string key = base;
		for (size_t n = 2; !used.insert(key).second; ++n) key = base + ":" + std::to_string(n);
		keys.push_back(key);
	}
	return keys;
}

// Zero means the board has no terminal annotation for this pad.
int TransistorTerminal(const std::string &label) {
	static const char *const names[][2] = {
	    {"G", "Gate"}, {"S", "Source"}, {"D", "Drain"},
	    {"B", "Base"}, {"C", "Collector"}, {"E", "Emitter"}
	};
	for (int i = 0; i < 6; ++i)
		if (!SDL_strcasecmp(label.c_str(), names[i][0]) || !SDL_strcasecmp(label.c_str(), names[i][1])) return i + 1;
	return 0;
}

using TerminalNumbers = std::array<int, 3>;

bool GetGsdTerminals(const Component &part, const BoardState &state, const std::vector<std::string> &keys,
                     TerminalNumbers &terminals) {
	if (part.pins.size() != 3 || part.component_type != kComponentTypeTransistor) return false;
	const auto details = state.GetTransistorDetails(part.original_name);
	if (details.IsPreBiasedBJT() || !SDL_strcasecmp(details.subtype.c_str(), "NPN") ||
	    !SDL_strcasecmp(details.subtype.c_str(), "PNP")) return false;
	for (size_t i = 0; i < terminals.size(); ++i) {
		const auto &pin = *part.pins[i];
		const auto function = state.pinFunctions.find(keys[i]);
		int role = function == state.pinFunctions.end() ? 0 : TransistorTerminal(function->second);
		if (!role) role = TransistorTerminal(pin.name);
		if (!role) role = TransistorTerminal(pin.number);
		if (!role) role = TransistorTerminal(pin.original_name);
		if (!role) role = TransistorTerminal(pin.original_number);
		if (role > 3 || (role && std::find(terminals.begin(), terminals.begin() + i, role) != terminals.begin() + i))
			return false;
		terminals[i] = role;
	}
	return true;
}

// Try each side for the lone pad. Select the closest placement consistent
// with any known terminals. Slots are gate, source, then the lone drain.
std::vector<ImVec2> Triangle(const FootprintAxes &body, const std::vector<ImVec2> &old,
                             bool bottom, TerminalNumbers *terminals) {
	std::vector<ImVec2> best(3);
	double bestCost = std::numeric_limits<double>::infinity();
	std::array<ImVec2, 3> slots = {{{0,0}, {1,0}, {.5f,1}}};
	if (body.h > body.w) for (auto &p : slots) std::swap(p.x, p.y);
	const bool reversed = (body.x.x * body.y.y - body.x.y * body.y.x < 0) != (body.h > body.w);
	if (terminals && reversed != bottom) std::swap(slots[0], slots[1]);
	TerminalNumbers bestNumbers{};
	for (int side = 0; side < 4; ++side) {
		std::array<int, 3> order = {{0,1,2}};
		do {
			double cost = 0;
			for (size_t i = 0; i < old.size(); ++i) {
				if (terminals && (*terminals)[i] && (*terminals)[i] != order[i] + 1) {
					cost = std::numeric_limits<double>::infinity();
					break;
				}
				const auto &p = slots[order[i]];
				const double inset = .2 * std::min(body.w, body.h);
				const double dx = inset + p.x * (body.w - 2 * inset) - old[i].x * body.w;
				const double dy = inset + p.y * (body.h - 2 * inset) - old[i].y * body.h;
				cost += dx * dx + dy * dy;
			}
			if (cost < bestCost) {
				bestCost = cost;
				for (size_t i = 0; i < best.size(); ++i) {
					best[i] = slots[order[i]];
					bestNumbers[i] = order[i] + 1;
				}
			}
		} while (std::next_permutation(order.begin(), order.end()));
		for (auto &p : slots) p = {1.f - p.y, p.x};
	}
	if (terminals) *terminals = bestNumbers;
	return best;
}

std::vector<Alignment> FitPads(const Component &part, const FootprintAxes &body, TerminalNumbers *terminals) {
	std::vector<ImVec2> uv;
	ImVec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
	for (const auto &pin : part.pins) {
		auto p = body.local(pin->position);
		if (!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
		uv.push_back(p);
		lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
		hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
	}
	const size_t count = uv.size();
	std::vector<Alignment> result(count);
	if (count == 2) {
		// Original edge numbering counts from corner 0 towards corner 1.
		const float dx = (uv[1].x - uv[0].x) * body.w, dy = (uv[1].y - uv[0].y) * body.h;
		const bool alongX = std::abs(body.w - body.h) < 0.001f * std::max(body.w, body.h)
		    ? std::abs(dx) > std::abs(dy) : body.w > body.h;
		result[0].edge = alongX ? (dx > 0 ? 3 : 1) : (dy < 0 ? 2 : 0);
		result[1].edge = (result[0].edge + 2) % 4;
		return result;
	}

	const float shortSide = std::min(body.w, body.h);
	const bool triangle = count == 3 && part.component_type == kComponentTypeTransistor;
	const float inset = std::min(0.20f * shortSide, 0.5f * std::sqrt(body.w * body.h / count));
	if (triangle) {
		uv = Triangle(body, uv, part.board_side == kBoardSideBottom, terminals);
	} else {
		// Retain the package's rows, perimeter, or ball grid; center a single row.
		for (auto &p : uv) {
			p.x = hi.x - lo.x > 1e-5f ? (p.x - lo.x) / (hi.x - lo.x) : .5f;
			p.y = hi.y - lo.y > 1e-5f ? (p.y - lo.y) / (hi.y - lo.y) : .5f;
		}
		std::vector<ImVec2> centers;
		for (const auto &p : uv) centers.push_back({p.x * body.w, p.y * body.h});
		if (MinimumPadPitch(centers, inset) < inset * .1f) {
			// Collapsed pad centers have no usable layout. Distribute them in pin order.
			const size_t columns = size_t(std::max(1.f, std::min(float(count),
			    std::round(std::sqrt(float(count) * body.w / body.h)))));
			const size_t rows = (count + columns - 1) / columns;
			for (size_t i = 0; i < count; ++i) {
				const size_t row = i / columns, inRow = std::min(columns, count - row * columns);
				uv[i] = {inRow == 1 ? .5f : float(i % columns) / (inRow - 1),
				         rows == 1 ? .5f : float(row) / (rows - 1)};
			}
		}
	}
	std::vector<ImVec2> centers;
	for (size_t i = 0; i < count; ++i) {
		auto &pad = result[i];
		pad.edge = Alignment::Fitted;
		pad.u = (inset + uv[i].x * (body.w - 2 * inset)) / body.w;
		pad.v = (inset + uv[i].y * (body.h - 2 * inset)) / body.h;
		centers.push_back({pad.u * body.w, pad.v * body.h});
	}
	const float radius = std::min(inset * .72f, MinimumPadPitch(centers, shortSide * 2) * .38f);
	for (auto &pad : result) pad.radius = radius / shortSide;
	return result;
}
struct ConnectorOrders {
	std::vector<size_t> interleaved, clockwise;
};

const std::string &ConnectorPinNumber(const Pin &pin, bool original = false) {
	if (pin.use_board_pad_name && !pin.original_name.empty()) return original ? pin.original_name : pin.name;
	return original ? pin.original_number : pin.number;
}

ConnectorOrders OrderConnectorPins(const Component &part, bool mirrored) {
	std::vector<size_t> contacts;
	size_t anchor = part.pins.size();
	for (size_t i = 0; i < part.pins.size(); ++i) {
		const auto &pin = *part.pins[i];
		const auto &number = ConnectorPinNumber(pin);
		const size_t firstDigit = number.find_first_not_of('0');
		if (firstDigit == std::string::npos || number.find_first_not_of("0123456789") != std::string::npos) continue;
		if (!std::isfinite(pin.position.x) || !std::isfinite(pin.position.y)) return {};
		if (number.compare(firstDigit, std::string::npos, "1") == 0) {
			if (anchor != part.pins.size()) return {};
			anchor = i;
		}
		contacts.push_back(i);
	}
	if (contacts.size() < 4 || anchor == part.pins.size()) return {};

	struct ProjectedPin { size_t index; double along, across; };
	const Point origin = part.pins[anchor]->position;
	ConnectorOrders best;
	double bestError = std::numeric_limits<double>::infinity(), bestSpan = 0;
	size_t bestMatches = 0;
	bool bestAlongClockwise = false;
	for (size_t candidate : contacts) {
		const Point point = part.pins[candidate]->position;
		const double dx = double(point.x) - origin.x, dy = double(point.y) - origin.y;
		const double length = std::hypot(dx, dy);
		if (length == 0) continue;
		const double ux = dx / length, uy = dy / length;

		// The farthest perpendicular projection identifies the opposite row.
		std::vector<ProjectedPin> projected;
		double separation = 0;
		for (size_t index : contacts) {
			const Point pad = part.pins[index]->position;
			const double x = double(pad.x) - origin.x, y = double(pad.y) - origin.y;
			projected.push_back({index, ux * x + uy * y, ux * y - uy * x});
			if (std::abs(projected.back().across) > std::abs(separation)) separation = projected.back().across;
		}
		if (separation == 0) continue;

		std::vector<ProjectedPin> rows[2];
		double error = 0;
		for (const auto &pad : projected) {
			const double across = pad.across / separation;
			const bool opposite = across > .5;
			rows[opposite].push_back(pad);
			error = std::max(error, std::abs(across - (opposite ? 1. : 0.)));
		}
		if (error > .10 || rows[0].size() < 2 || rows[1].size() < 2) continue;
		bool distinct = true;
		for (auto &row : rows) {
			std::sort(row.begin(), row.end(), [](const ProjectedPin &a, const ProjectedPin &b) {
				return a.along < b.along;
			});
			for (size_t i = 1; i < row.size(); ++i)
				distinct = distinct && row[i].along - row[i - 1].along > 1e-5 * std::abs(separation);
		}
		if (!distinct || rows[0].front().index != anchor) continue;
		if (rows[0].back().along < rows[1].front().along || rows[1].back().along < 0) continue;

		ConnectorOrders order;
		for (size_t i = 0; i < std::max(rows[0].size(), rows[1].size()); ++i)
			for (const auto &row : rows)
				if (i < row.size()) order.interleaved.push_back(row[i].index);
		for (const auto &pad : rows[0]) order.clockwise.push_back(pad.index);
		for (auto it = rows[1].rbegin(); it != rows[1].rend(); ++it) order.clockwise.push_back(it->index);

		const bool reverseWinding = (part.board_side == kBoardSideBottom) != mirrored;
		const bool alongClockwise = (separation < 0) != reverseWinding;
		if (!alongClockwise) std::reverse(order.clockwise.begin() + 1, order.clockwise.end());
		auto matches = [&](const std::vector<size_t> &sequence) {
			size_t count = 0;
			for (size_t i = 0; i < sequence.size(); ++i)
				if (ConnectorPinNumber(*part.pins[sequence[i]], true) == std::to_string(i + 1)) ++count;
			return count;
		};
		const size_t agreement = std::max(matches(order.interleaved), matches(order.clockwise));
		const double span = std::max(rows[0].back().along, rows[1].back().along) - std::min(0., rows[1].front().along);
		// A 2×2 connector can fit either axis. Use original numbering, then row length.
		const bool sameFit = std::abs(error - bestError) <= .01;
		if ((!sameFit && error < bestError) ||
		    (sameFit && (agreement > bestMatches ||
		        (agreement == bestMatches && (span > bestSpan + 1e-5 ||
		            (std::abs(span - bestSpan) <= 1e-5 && alongClockwise && !bestAlongClockwise)))))) {
			best = std::move(order);
			bestError = error;
			bestMatches = agreement;
			bestSpan = span;
			bestAlongClockwise = alongClockwise;
		}
	}
	return best;
}

}

void BoardView::RenumberConnector(const std::shared_ptr<Component> &part, bool interleaved) {
	// Mirror reflects the live pin coordinates, so use the board mirror parity.
	const auto orders = OrderConnectorPins(*part, m_daughterboardMirrored);
	const auto &order = interleaved ? orders.interleaved : orders.clockwise;
	if (order.empty()) {
		m_undoRedoError = "Renumbering needs two rows of numbered contacts with a unique pin 1 at the end of a row.";
		return;
	}

	using Aliases = std::unordered_map<std::string, std::string>;
	std::vector<std::pair<std::shared_ptr<Pin>, std::string>> changedPins;
	Aliases before, after;
	const auto keys = PinKeys(*part);
	// Keep the anchor's current label, including any leading zeroes.
	for (size_t i = 1; i < order.size(); ++i) {
		const auto &pin = part->pins[order[i]];
		const auto number = std::to_string(i + 1);
		if (ConnectorPinNumber(*pin) == number) continue;
		const auto &key = keys[order[i]];
		const auto old = m_boardState.pinRenames.find(key);
		before[key] = old == m_boardState.pinRenames.end() ? "" : old->second;
		after[key] = number == ConnectorPinNumber(*pin, true) ? "" : number;
		changedPins.emplace_back(pin, key);
	}
	m_undoRedoError.clear();
	if (after.empty()) return;

	auto save = [this, changedPins](const Aliases &aliases) {
		if (!m_boardState.SetPinRenames(aliases)) return false;
		for (const auto &entry : changedPins) entry.first->SetDisplayNumber(aliases.at(entry.second));
		m_needsRedraw = true;
		return true;
	};
	if (!save(after)) {
		m_undoRedoError = "Could not save the connector pin numbers. You can retry.";
		return;
	}
	PushCheckedUndo("Renumber " + part->name + (interleaved ? " interleaved" : " clockwise"),
	                [save, before]() { return save(before); }, [save, after]() { return save(after); });
}

void BoardView::RestorePinNumbers(Component &part) {
	const auto keys = PinKeys(part);
	for (size_t i = 0; i < keys.size(); ++i) {
		auto alias = m_boardState.pinRenames.find(keys[i]);
		if (alias != m_boardState.pinRenames.end()) part.pins[i]->SetDisplayNumber(alias->second);
	}
}

void BoardView::RestoreAlignedPins(Component &part) {
	const auto saved = m_boardState.pinAlignments.find(part.original_name);
	if (saved == m_boardState.pinAlignments.end() || !ComponentOutlineIsValid(part)) return;
	const FootprintAxes body(part);
	const auto keys = PinKeys(part);
	if (part.pins.size() == 2 && (part.component_type == kComponentTypeResistor ||
	    part.component_type == kComponentTypeCapacitor || IsInductorType(part.component_type) ||
	    IsDiodeType(part.component_type))) {
		const float length = std::max(body.w, body.h), width = std::min(body.w, body.h);
		const float nominal = std::min(width * .5f, length / 6.f);
		const float maximum = std::min(width * .5f, length * .225f);
		for (size_t i = 0; i < keys.size(); ++i) {
			if (!saved->second.count(keys[i])) continue;
			float &radius = part.pins[i]->diameter;
			if (!(radius >= nominal * .25f) || radius > maximum) radius = nominal;
		}
	}
	for (size_t i = 0; i < keys.size(); ++i) {
		auto it = saved->second.find(keys[i]);
		if (it == saved->second.end()) continue;
		const auto &pad = it->second;
		auto &pin = *part.pins[i];
		if (pad.edge == Alignment::Fitted) {
			pin.position = body.position(pad.u, pad.v);
			pin.diameter = pad.radius * std::min(body.w, body.h);
		} else if (part.pins.size() == 2 && pad.edge >= 0 && pad.edge < 4) {
			const float radius = std::max(part.pins[0]->diameter, part.pins[1]->diameter);
			const float inset = std::min(1.f / 3.f, radius / ((pad.edge % 2) ? body.w : body.h));
			const float u = pad.edge == 3 ? inset : pad.edge == 1 ? 1.f - inset : .5f;
			const float v = pad.edge == 0 ? inset : pad.edge == 2 ? 1.f - inset : .5f;
			pin.position = body.position(u, v);
		}
	}
	if (part.pins.size() >= 3) {
		std::vector<ImVec2> points;
		for (const auto &pin : part.pins) points.push_back({pin->position.x, pin->position.y});
		// A resize can change aspect ratio. Recheck the physical pitch and
		// edge clearance even though the stored layout is footprint-relative.
		const float pitch = MinimumPadPitch(points, std::max(body.w, body.h));
		for (size_t i = 0; i < keys.size(); ++i) {
			auto it = saved->second.find(keys[i]);
			if (it == saved->second.end() || it->second.edge != Alignment::Fitted) continue;
			const auto &pad = it->second;
			const float clearance = std::min(std::min(pad.u, 1.f - pad.u) * body.w,
			                                 std::min(pad.v, 1.f - pad.v) * body.h);
			auto &radius = part.pins[i]->diameter;
			radius = std::min(radius, clearance * .72f);
			if (pitch > 0.f) radius = std::min(radius, pitch * .38f);
		}
		if (!part.hull.empty()) part.hull = VHConvexHull(points);
	}
}

bool BoardView::AlignComponentPins(const std::shared_ptr<Component> &part) {
	if (!part || part->pins.size() < 2 || !ComponentOutlineIsValid(*part)) return false;
	const auto keys = PinKeys(*part);
	TerminalNumbers terminals{};
	const bool numberPins = GetGsdTerminals(*part, m_boardState, keys, terminals);
	const auto fit = FitPads(*part, FootprintAxes(*part), numberPins ? &terminals : nullptr);
	if (fit.empty()) return false;
	BoardState::PinAlignments before, after;
	auto saved = m_boardState.pinAlignments.find(part->original_name);
	if (saved != m_boardState.pinAlignments.end()) before = saved->second;
	std::unordered_map<std::string, std::string> oldAliases, newAliases;
	std::vector<std::pair<Point,float>> original;
	bool same = before.size() == fit.size();
	for (size_t i = 0; i < keys.size(); ++i) {
		const auto &pin = *part->pins[i];
		if (numberPins && pin.number != std::to_string(terminals[i])) {
			const auto old = m_boardState.pinRenames.find(keys[i]);
			oldAliases[keys[i]] = old == m_boardState.pinRenames.end() ? "" : old->second;
			const auto number = std::to_string(terminals[i]);
			newAliases[keys[i]] = number == pin.original_number ? "" : number;
		}
		const auto &pad = fit[i];
		after[keys[i]] = pad;
		original.emplace_back(part->pins[i]->position, part->pins[i]->diameter);
		auto it = before.find(keys[i]);
		same = same && it != before.end() && it->second.edge == pad.edge &&
		    std::abs(it->second.u - pad.u) < 1e-6f && std::abs(it->second.v - pad.v) < 1e-6f &&
		    std::abs(it->second.radius - pad.radius) < 1e-6f;
	}
	if (same && newAliases.empty()) {
		RestoreAlignedPins(*part);
		m_needsRedraw = true;
		return true;
	}
	auto save = [this, part, keys](const BoardState::PinAlignments &geometry,
	                              const std::unordered_map<std::string, std::string> &aliases) {
		if (part->pins.size() != keys.size() || !m_boardState.SetPinAlignments(part->original_name, geometry, aliases))
			return false;
		for (size_t i = 0; i < keys.size(); ++i) {
			auto alias = aliases.find(keys[i]);
			if (alias != aliases.end()) part->pins[i]->SetDisplayNumber(alias->second);
		}
		return true;
	};
	auto apply = [this, part, save, after, newAliases]() {
		if (!save(after, newAliases)) return false;
		RestoreAlignedPins(*part);
		m_needsRedraw = true;
		return true;
	};
	const auto hull = part->hull;
	if (!apply()) return false;
	PushCheckedUndo("Align pins: " + part->name, [this, part, save, before, oldAliases, original, hull]() {
		if (!save(before, oldAliases)) return false;
		for (size_t i = 0; i < original.size(); ++i) {
			part->pins[i]->position = original[i].first;
			part->pins[i]->diameter = original[i].second;
		}
		part->hull = hull;
		m_needsRedraw = true;
		return true;
	}, apply);
	return true;
}
