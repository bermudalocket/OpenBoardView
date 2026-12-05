#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "ComponentTypes.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

bool BoardView::ComponentIsEmpty(const std::string &original) const {
	return m_boardState.GetComponentState(original, m_boardState.activeRevision) == BoardState::kRevisionEmpty;
}

bool BoardView::ChangeComponentState(const Component &component, const std::string &revision, int state) {
	const std::string original = component.original_name;
	const int previous = revision.empty() ? m_boardState.GetComponentState(original, "")
	                                      : m_boardState.GetRevisionComponentState(revision, original);
	if (previous == state) return true;
	auto apply = [this, original, revision](int value) {
		bool saved;
		if (revision.empty()) saved = m_boardState.SetBoardComponentState(original, value);
		else if (value == BoardState::kRevisionDefault) saved = m_boardState.RemoveRevisionComponentState(revision, original);
		else saved = m_boardState.SetRevisionComponentState(revision, original, value);
		if (saved) m_needsRedraw = true;
		return saved;
	};
	if (!apply(state)) return false;
	std::string label = "Change " + component.name + " status";
	if (!revision.empty()) label += " for " + revision;
	PushUndo(label, [apply, previous]() { apply(previous); }, [apply, state]() { apply(state); });
	return true;
}

bool BoardView::ComponentIsPresentInActiveRevision(const Component *component) const {
	if (!component || m_boardState.activeRevision.empty()) return true;
	if (!component->revision.empty() && component->revision != m_boardState.activeRevision) return false;
	return m_boardState.GetRevisionComponentState(m_boardState.activeRevision, component->original_name) !=
	       BoardState::kRevisionAbsent;
}

bool BoardView::ChangeComponentValue(const Component &component, const std::string &revision,
                                    const std::string &value) {
	const std::string original = component.original_name;
	const std::string previous = m_boardState.GetAssignedComponentMeasurement(original, revision);
	if (previous == value) return true;
	auto apply = [this, original, revision](const std::string &next) {
		if (!m_boardState.SetComponentMeasurement(original, next, revision)) return false;
		m_needsRedraw = true;
		return true;
	};
	if (!apply(value)) return false;
	std::string label = (value.empty() ? "Clear value: " : "Set value: ") + component.name;
	if (!revision.empty()) label += " (" + revision + ")";
	PushCheckedUndo(label, [apply, previous]() { return apply(previous); }, [apply, value]() { return apply(value); });
	return true;
}

namespace {
	struct StickyTypeEntry { const char *label; const char *prefix; };
	constexpr StickyTypeEntry kStickyTypes[] = {
		{"R", "R"}, {"C", "C"}, {"L", "L"}, {"D", "D"}, {"IC", "U"},
		{"Q", "Q"}, {"Y", "Y"}, {"FL", "FL"}, {"TP", "TP"}, {"DNP", nullptr},
	};

	std::string OriginalPinKey(const Pin &pin) {
		const std::string &owner = pin.original_component_name.empty() ? pin.GetComponent()->original_name : pin.original_component_name;
		return owner + ":" + pin.original_number;
	}

	void AbsorbNet(Net &survivor, const Net &absorbed) {
		survivor.merged_original_names.push_back(absorbed.original_name);
		survivor.merged_original_names.insert(survivor.merged_original_names.end(),
		    absorbed.merged_original_names.begin(), absorbed.merged_original_names.end());
		for (const auto &pin : absorbed.pins) {
			pin->net = &survivor;
			survivor.pins.push_back(pin);
		}
	}

	std::array<std::string, 2> TwoTerminalPinKeys(const Component &comp) {
		std::array<std::string, 2> keys = {{OriginalPinKey(*comp.pins[0]), OriginalPinKey(*comp.pins[1])}};
		if (keys[0] == keys[1]) keys[1] += ":2";
		return keys;
	}

	Point EdgeMidpoint(const Component &comp, int edge) {
		const ImVec2 &a = comp.outline[edge];
		const ImVec2 &b = comp.outline[(edge + 1) % comp.outline.size()];
		return Point(a.x * 0.5f + b.x * 0.5f, a.y * 0.5f + b.y * 0.5f);
	}

	std::array<Point, 2> AlignedPinPositions(const Component &comp, const std::array<int, 2> &edges) {
		// Use the same inset at both ends and keep the existing pad sizes.
		const float radius = std::max({0.f, comp.pins[0]->diameter, comp.pins[1]->diameter});
		std::array<Point, 2> positions = {{comp.pins[0]->position, comp.pins[1]->position}};
		for (size_t i = 0; i < positions.size(); ++i) {
			if (edges[i] < 0) continue;
			const Point end = EdgeMidpoint(comp, edges[i]);
			const Point opposite = EdgeMidpoint(comp, (edges[i] + 2) % 4);
			const double dx = double(opposite.x) - end.x;
			const double dy = double(opposite.y) - end.y;
			const double length = std::hypot(dx, dy);
			const double inset = length > 0.0 ? std::min(double(radius) / length, 1.0 / 3.0) : 0.0;
			positions[i] = Point(float(end.x + dx * inset), float(end.y + dy * inset));
		}
		return positions;
	}
}

void BoardView::MoveComponentBy(std::shared_ptr<Component> comp, float dx, float dy, bool includePins) {
	if (includePins) {
		for (auto &pin : comp->pins) {
			pin->position.x += dx;
			pin->position.y += dy;
		}
	}
	comp->centerpoint.x += dx;
	comp->centerpoint.y += dy;
	for (auto &pt : comp->outline) { pt.x += dx; pt.y += dy; }
	for (auto &pt : comp->hull)    { pt.x += dx; pt.y += dy; }
	comp->omin.x += dx; comp->omin.y += dy;
	comp->omax.x += dx; comp->omax.y += dy;
	comp->p1.x += dx;   comp->p1.y += dy;
	comp->p2.x += dx;   comp->p2.y += dy;
}

void BoardView::RotateComponentBy(std::shared_ptr<Component> comp, float angle_deg, bool includePins) {
	float cx   = comp->centerpoint.x;
	float cy   = comp->centerpoint.y;
	float rad  = angle_deg * (float)M_PI / 180.0f;
	float cosA = cosf(rad);
	float sinA = sinf(rad);

	auto rot = [&](float &x, float &y) {
		float dx = x - cx, dy = y - cy;
		x = cx + dx * cosA - dy * sinA;
		y = cy + dx * sinA + dy * cosA;
	};

	if (includePins)
		for (auto &pin : comp->pins) rot(pin->position.x, pin->position.y);
	for (auto &pt  : comp->outline) rot(pt.x, pt.y);
	for (auto &pt  : comp->hull)    rot(pt.x, pt.y);
	rot(comp->p1.x, comp->p1.y);
	rot(comp->p2.x, comp->p2.y);

	// Recalculate axis-aligned bounding box from rotated outline
	comp->omin = comp->omax = {comp->outline[0].x, comp->outline[0].y};
	for (auto &pt : comp->outline) {
		comp->omin.x = std::min(comp->omin.x, pt.x);
		comp->omin.y = std::min(comp->omin.y, pt.y);
		comp->omax.x = std::max(comp->omax.x, pt.x);
		comp->omax.y = std::max(comp->omax.y, pt.y);
	}
}

bool BoardView::ResizeComponentTo(const std::shared_ptr<Component> &comp, float target_w, float target_h) {
	if (!comp->outline_done || !std::isfinite(target_w) || !std::isfinite(target_h) ||
	    target_w <= 0.f || target_h <= 0.f) return false;
	// Use the longer outline edge as the package width axis. Some outline builders
	// start with a short edge (notably two-pad passives), so edge 0->1 is not reliable.
	float axis_x = 0.f, axis_y = 0.f, axis_len = 0.f;
	for (size_t i = 0; i < comp->outline.size(); ++i) {
		const ImVec2 &a = comp->outline[i];
		const ImVec2 &b = comp->outline[(i + 1) % comp->outline.size()];
		float dx = b.x - a.x, dy = b.y - a.y;
		float len = sqrtf(dx * dx + dy * dy);
		if (len > axis_len) { axis_x = dx; axis_y = dy; axis_len = len; }
	}
	if (axis_len < 0.01f) return false;
	axis_x /= axis_len;
	axis_y /= axis_len;
	float perp_x = -axis_y, perp_y = axis_x;
	float min_w = FLT_MAX, max_w = -FLT_MAX, min_h = FLT_MAX, max_h = -FLT_MAX;
	for (const auto &pt : comp->outline) {
		float w = pt.x * axis_x + pt.y * axis_y;
		float h = pt.x * perp_x + pt.y * perp_y;
		min_w = std::min(min_w, w); max_w = std::max(max_w, w);
		min_h = std::min(min_h, h); max_h = std::max(max_h, h);
	}
	float cur_w = max_w - min_w;
	float cur_h = max_h - min_h;
	if (cur_w < 0.01f || cur_h < 0.01f) return false;

	float sx = target_w / cur_w;
	float sy = target_h / cur_h;

	auto sc = [&](float &x, float &y) {
		float w = x * axis_x + y * axis_y;
		float h = x * perp_x + y * perp_y;
		float center_w = (min_w + max_w) * 0.5f;
		float center_h = (min_h + max_h) * 0.5f;
		w = center_w + (w - center_w) * sx;
		h = center_h + (h - center_h) * sy;
		x = w * axis_x + h * perp_x;
		y = w * axis_y + h * perp_y;
	};

	for (auto &pt : comp->outline) sc(pt.x, pt.y);
	for (auto &pt : comp->hull)    sc(pt.x, pt.y);
	for (auto &pin : comp->pins) sc(pin->position.x, pin->position.y);
	// Use the shorter side of the footprint so the pad radius depends on the
	// final package size even after a series of aspect ratio changes.
	const float pad_scale = std::min(target_w, target_h) / std::min(cur_w, cur_h);
	for (auto &pin : comp->pins) pin->diameter *= pad_scale;
	if (comp->pins.size() == 2 &&
	    (comp->component_type == kComponentTypeResistor || comp->component_type == kComponentTypeCapacitor ||
	     IsInductorType(comp->component_type))) {
		// Pin::diameter is rendered and hit-tested as a radius. Keep each pad circle
		// fully inside the package body, with its outer edge tangent to the short end.
		float pad_radius = std::min(target_h * 0.5f, target_w / 6.f);
		float center_w = (min_w + max_w) * 0.5f;
		float center_h = (min_h + max_h) * 0.5f;
		float end_offset = std::max(0.f, target_w * 0.5f - pad_radius);
		for (auto &pin : comp->pins) {
			float w = pin->position.x * axis_x + pin->position.y * axis_y;
			float side = (w < center_w) ? -1.f : 1.f;
			pin->position.x = (center_w + side * end_offset) * axis_x + center_h * perp_x;
			pin->position.y = (center_w + side * end_offset) * axis_y + center_h * perp_y;
			pin->diameter = pad_radius;
		}
	}
	sc(comp->p1.x, comp->p1.y);
	sc(comp->p2.x, comp->p2.y);
	comp->centerpoint = {
	    ((min_w + max_w) * 0.5f) * axis_x + ((min_h + max_h) * 0.5f) * perp_x,
	    ((min_w + max_w) * 0.5f) * axis_y + ((min_h + max_h) * 0.5f) * perp_y};

	comp->omin = comp->omax = {comp->outline[0].x, comp->outline[0].y};
	for (auto &pt : comp->outline) {
		comp->omin.x = std::min(comp->omin.x, pt.x);
		comp->omin.y = std::min(comp->omin.y, pt.y);
		comp->omax.x = std::max(comp->omax.x, pt.x);
		comp->omax.y = std::max(comp->omax.y, pt.y);
	}
	comp->outline_done = true;
	comp->saved_size_applied = true;
	m_sizeBucketsDirty = true;
	RestoreAlignedPins(*comp);
	return true;
}

bool BoardView::AlignTwoTerminalPins(const std::shared_ptr<Component> &comp) {
	if (!comp || comp->pins.size() != 2 || !ComponentOutlineIsValid(*comp)) return false;
	const std::array<Point, 2> oldPositions = {{comp->pins[0]->position, comp->pins[1]->position}};
	const double pinDx = double(oldPositions[1].x) - oldPositions[0].x;
	const double pinDy = double(oldPositions[1].y) - oldPositions[0].y;

	// Pick the long axis. On a square footprint, use the direction of the existing pin pair.
	double length[2], direction[2];
	for (int edge = 0; edge < 2; ++edge) {
		const Point a = EdgeMidpoint(*comp, edge), b = EdgeMidpoint(*comp, edge + 2);
		const double dx = double(b.x) - a.x, dy = double(b.y) - a.y;
		length[edge] = std::hypot(dx, dy);
		if (!(length[edge] > 0.0)) return false;
		direction[edge] = (pinDx * dx + pinDy * dy) / length[edge];
	}
	int axis = length[1] > length[0] ? 1 : 0;
	if (std::abs(length[0] - length[1]) < 0.001 * length[axis])
		axis = std::abs(direction[1]) > std::abs(direction[0]) ? 1 : 0;
	const int firstEdge = direction[axis] < 0.0 ? axis + 2 : axis;
	const std::array<int, 2> edges = {{firstEdge, (firstEdge + 2) % 4}};
	const auto positions = AlignedPinPositions(*comp, edges);
	const std::array<std::shared_ptr<Pin>, 2> pins = {{comp->pins[0], comp->pins[1]}};
	const auto keys = TwoTerminalPinKeys(*comp);
	const auto saved = m_boardState.alignedPinEdges.find(comp->original_name);
	std::array<int, 2> oldEdges = {{-1, -1}};
	if (saved != m_boardState.alignedPinEdges.end()) {
		for (size_t i = 0; i < keys.size(); ++i) {
			auto edge = saved->second.find(keys[i]);
			if (edge != saved->second.end()) oldEdges[i] = edge->second;
		}
	}
	if (oldEdges == edges &&
	    positions[0].x == oldPositions[0].x && positions[0].y == oldPositions[0].y &&
	    positions[1].x == oldPositions[1].x && positions[1].y == oldPositions[1].y) return true;

	const std::string original = comp->original_name;
	auto apply = [this, original, keys, pins](const std::array<int, 2> &edgeValues,
	                                        const std::array<Point, 2> &pinPositions) {
		if (!m_boardState.SetAlignedPinEdges(original, keys, edgeValues)) return false;
		for (size_t i = 0; i < pins.size(); ++i) pins[i]->position = pinPositions[i];
		m_needsRedraw = true;
		return true;
	};
	if (!apply(edges, positions)) return false;
	PushUndo("Align pins: " + comp->name,
	    [apply, oldEdges, oldPositions]() { apply(oldEdges, oldPositions); },
	    [apply, edges, positions]() { apply(edges, positions); });
	return true;
}

void BoardView::RestoreAlignedPins(Component &comp) {
	if (comp.pins.size() != 2) return;
	const auto saved = m_boardState.alignedPinEdges.find(comp.original_name);
	if (saved == m_boardState.alignedPinEdges.end() || !ComponentOutlineIsValid(comp)) return;
	const auto keys = TwoTerminalPinKeys(comp);
	std::array<int, 2> edges = {{-1, -1}};
	for (size_t i = 0; i < edges.size(); ++i) {
		auto edge = saved->second.find(keys[i]);
		if (edge != saved->second.end()) edges[i] = edge->second;
	}
	const auto positions = AlignedPinPositions(comp, edges);
	for (size_t i = 0; i < positions.size(); ++i) comp.pins[i]->position = positions[i];
}

void BoardView::DoRenamePin(const std::string &comp_original, const std::string &pin_original, const std::string &alias) {
	if (!m_board) return;
	for (auto &pin : m_board->Pins()) {
		if (!pin->GetComponent()) continue;
		const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
		if (owner == comp_original && pin->original_number == pin_original) {
			std::string effective = (alias.empty() || alias == pin_original) ? pin_original : alias;
			const bool nameFollowsNumber = pin->original_name.empty() ? pin->name == pin->number :
			    pin->original_name == pin->original_number;
			if (nameFollowsNumber) pin->name = effective;
			pin->number = effective;
			break;
		}
	}
	if (alias.empty() || alias == pin_original) {
		m_boardState.RemovePinRename(comp_original, pin_original);
	} else {
		m_boardState.SetPinRename(comp_original, pin_original, alias);
	}
}

void BoardView::DoSetPinFunction(const std::string &comp_original, const std::string &pin_original, const std::string &function) {
	if (function.empty()) {
		m_boardState.RemovePinFunction(comp_original, pin_original);
	} else {
		m_boardState.SetPinFunction(comp_original, pin_original, function);
	}
	m_needsRedraw = true;
}

std::shared_ptr<Net> BoardView::FindOrCreateNetByOriginalName(const std::string &net_original_name) {
	if (!m_board) return nullptr;

	for (auto &net : m_board->Nets()) {
		if (net->original_name == net_original_name) return net;
	}
	for (auto &net : m_board->Nets()) {
		const auto &names = net->merged_original_names;
		if (std::find(names.begin(), names.end(), net_original_name) != names.end()) return net;
	}

	// Create the net on the fly
	auto target_net            = std::make_shared<Net>();
	auto rename = m_boardState.netRenames.find(net_original_name);
	target_net->name           = rename == m_boardState.netRenames.end() ? net_original_name : rename->second;
	target_net->original_name  = net_original_name;
	target_net->board_side     = kBoardSideBoth;
	for (const auto &net : m_board->Nets()) {
		if (net->name != target_net->name) continue;
		AbsorbNet(*net, *target_net);
		return net;
	}
	ClassifyNetPowerGround(*target_net);
	m_board->Nets().push_back(target_net);
	return target_net;
}

void BoardView::DoSetPinNet(const std::string &comp_original, const std::string &pin_original, const std::string &net_original_name) {
	if (!m_board) return;

	const auto previousCount = m_board->Nets().size();
	std::shared_ptr<Net> target_net = FindOrCreateNetByOriginalName(net_original_name);
	if (m_board->Nets().size() != previousCount) RefreshNetSearch();

	for (auto &pin : m_board->Pins()) {
		if (!pin->GetComponent()) continue;
		const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
		if (owner != comp_original) continue;
		if (pin->original_number != pin_original) continue;

		if (pin->net) {
			auto &old_pins = pin->net->pins;
			old_pins.erase(std::remove(old_pins.begin(), old_pins.end(), pin), old_pins.end());
		}
		if (std::find(target_net->pins.begin(), target_net->pins.end(), pin) == target_net->pins.end())
			target_net->pins.push_back(pin);
		pin->net = target_net.get();

		m_boardState.SetPinNet(comp_original, pin_original, net_original_name);
		m_needsRedraw = true;
		break;
	}

	// NC pins carry no functional identity -- clear any custom rename that was
	// previously assigned so a stale label doesn't linger on a now-unconnected ball.
	std::string up; up.reserve(net_original_name.size());
	for (char c : net_original_name) up += (char)toupper((unsigned char)c);
	if (up == "NC") DoRenamePin(comp_original, pin_original, "");
}

void BoardView::PushPinNetUndo(const std::string &comp_original, const std::string &pin_original, const std::string &new_net_original) {
	if (!m_board) return;
	std::string oldNetOriginal;
	bool hadNet = false;
	for (auto &pin : m_board->Pins()) {
		if (!pin->GetComponent()) continue;
		const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
		if (owner != comp_original) continue;
		if (pin->original_number != pin_original) continue;
		if (pin->net) { hadNet = true; oldNetOriginal = pin->net->original_name; }
		break;
	}
	PushUndo("Set net for pin " + pin_original,
	    [this, comp_original, pin_original, hadNet, oldNetOriginal]() {
		    if (hadNet) {
			    DoSetPinNet(comp_original, pin_original, oldNetOriginal);
			    return;
		    }
		    // No previous net to restore via DoSetPinNet (it has no "detach" path) --
		    // replicate the detach steps inline instead.
		    for (auto &pin : m_board->Pins()) {
			    if (!pin->GetComponent()) continue;
			    const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
			    if (owner != comp_original) continue;
			    if (pin->original_number != pin_original) continue;
			    if (pin->net) {
				    auto &npins = pin->net->pins;
				    npins.erase(std::remove(npins.begin(), npins.end(), pin), npins.end());
			    }
			    pin->net = nullptr;
			    break;
		    }
		    m_boardState.RemovePinNet(comp_original, pin_original);
		    m_needsRedraw = true;
	    },
	    [this, comp_original, pin_original, new_net_original]() {
		    DoSetPinNet(comp_original, pin_original, new_net_original);
	    });
}

void BoardView::CommitComponentMove() {
	if (!m_componentMoving) return;
	const auto comp = m_componentMoving;
	const ImVec2 delta = m_componentMoveAccum;
	const float angle = m_componentMoveRotation;
	if (delta.x != 0.f || delta.y != 0.f || angle != 0.f) {
		const ImVec2 pivot(comp->centerpoint.x - delta.x, comp->centerpoint.y - delta.y);
		if (!SaveComponentTransform(*comp, delta.x, delta.y, angle, pivot)) {
			m_dragging_token = 0;
			m_undoRedoError = "Could not save the move. You can retry.";
			return;
		}
		PushComponentTransformUndo(comp, delta.x, delta.y, angle, "Move " + comp->name);
	}
	m_componentMoveAccum    = {0.f, 0.f};
	m_componentMoveRotation = 0.f;
	m_componentMoveAxis     = 0;
	m_componentMoveSnapTarget.reset();
	m_componentMoveNeighbors.clear();
	m_componentMoveEdgeSnaps.clear();
	m_componentMoveSpacingCandidates.clear();
	m_componentMoveSpacingSnap = false;
	m_componentMoveSpacingFirst.reset();
	m_componentMoveSpacingSecond.reset();
	m_componentMoveEdgeSnap = false;
	m_componentMoveActive   = false;
	m_dragging_token        = 0;
	m_draggingLastFrame     = false;
	m_componentMoving.reset();
	m_needsRedraw           = true;
}

bool BoardView::SaveComponentTransform(const Component &comp, float dx, float dy, float angle, ImVec2 pivot) {
	const auto saved = m_boardState.componentOffsets.find(comp.original_name);
	auto next = saved != m_boardState.componentOffsets.end() ? saved->second : BoardState::ComponentOffset{};
	next.dx += dx;
	next.dy += dy;
	next.angle += angle;
	return m_boardState.SetComponentOffset(comp.original_name, next, pivot.x, pivot.y);
}

bool BoardView::DoTransformComponent(const std::shared_ptr<Component> &comp, float dx, float dy, float angle) {
	if (!SaveComponentTransform(*comp, dx, dy, angle, comp->centerpoint)) return false;
	if (dx != 0.f || dy != 0.f) MoveComponentBy(comp, dx, dy);
	if (angle != 0.f) RotateComponentBy(comp, angle);
	m_needsRedraw = true;
	return true;
}

void BoardView::PushComponentTransformUndo(const std::shared_ptr<Component> &comp, float dx, float dy,
                                          float angle, const std::string &label) {
	PushCheckedUndo(label,
	    [this, comp, dx, dy, angle]() { return DoTransformComponent(comp, -dx, -dy, -angle); },
	    [this, comp, dx, dy, angle]() { return DoTransformComponent(comp, dx, dy, angle); });
}

void BoardView::TransformComponentWithUndo(const std::shared_ptr<Component> &comp, float dx, float dy,
                                          float angle, const std::string &label) {
	if (DoTransformComponent(comp, dx, dy, angle)) {
		PushComponentTransformUndo(comp, dx, dy, angle, label);
	} else {
		m_undoRedoError = "Could not save the component transform. You can retry.";
	}
}

void BoardView::PushUndo(const std::string &label, std::function<void()> undo, std::function<void()> redo) {
	PushCheckedUndo(label, [undo]() { undo(); return true; }, [redo]() { redo(); return true; });
}

void BoardView::PushCheckedUndo(const std::string &label, std::function<bool()> undo, std::function<bool()> redo) {
	if (m_undoRedoInProgress) return;
	m_undoStack.push_back({label, std::move(undo), std::move(redo)});
	++m_searchDetailsVersion;
	if (m_undoStack.size() > kUndoStackCap) m_undoStack.pop_front();
	m_redoStack.clear();
	m_undoRedoError.clear();
}

void BoardView::Undo() {
	if (m_undoStack.empty()) return;
	UndoAction action = std::move(m_undoStack.back());
	m_undoStack.pop_back();
	m_undoRedoInProgress = true;
	const bool success = action.undo();
	m_undoRedoInProgress = false;
	m_undoRedoError = success ? std::string() : "Could not undo " + action.label + ". You can retry.";
	(success ? m_redoStack : m_undoStack).push_back(std::move(action));
	if (success) {
		m_sizeBucketsDirty = true;
		++m_searchDetailsVersion;
	}
	m_needsRedraw = true;
}

void BoardView::Redo() {
	if (m_redoStack.empty()) return;
	UndoAction action = std::move(m_redoStack.back());
	m_redoStack.pop_back();
	m_undoRedoInProgress = true;
	const bool success = action.redo();
	m_undoRedoInProgress = false;
	m_undoRedoError = success ? std::string() : "Could not redo " + action.label + ". You can retry.";
	(success ? m_undoStack : m_redoStack).push_back(std::move(action));
	if (success) {
		m_sizeBucketsDirty = true;
		++m_searchDetailsVersion;
	}
	m_needsRedraw = true;
}

void BoardView::ApplyRenames() {
	if (!m_board) return;
	m_absorbedComponents.clear();
	for (auto &net : m_board->Nets()) {
		auto it = m_boardState.netRenames.find(net->original_name);
		if (it != m_boardState.netRenames.end()) {
			net->name = it->second;
			ClassifyNetPowerGround(*net); // reclassify against the persisted alias, not the raw board name
		}
	}
	std::unordered_set<std::string> savedSurvivors;
	// Restore explicit groups before resolving legacy aliases.
	if (!m_boardState.netMergeSurvivors.empty()) {
		auto &nets = m_board->Nets();
		std::unordered_map<std::string, std::shared_ptr<Net>> originals;
		for (const auto &net : nets) originals.emplace(net->original_name, net);
		for (const auto &entry : m_boardState.netMergeSurvivors) {
			savedSurvivors.insert(entry.second);
			auto survivor = originals.find(entry.second);
			if (survivor == originals.end()) {
				auto net = std::make_shared<Net>();
				net->original_name = entry.second;
				const auto alias = m_boardState.netRenames.find(entry.second);
				net->name = alias == m_boardState.netRenames.end() ? entry.second : alias->second;
				net->board_side = kBoardSideBoth;
				ClassifyNetPowerGround(*net);
				nets.push_back(net);
				survivor = originals.emplace(entry.second, net).first;
			}
			const auto member = originals.find(entry.first);
			if (member != originals.end() && member->second != survivor->second)
				AbsorbNet(*survivor->second, *member->second);
			else if (member == originals.end())
				survivor->second->merged_original_names.push_back(entry.first);
		}
		nets.erase(std::remove_if(nets.begin(), nets.end(), [&](const std::shared_ptr<Net> &net) {
			return m_boardState.netMergeSurvivors.count(net->original_name) != 0;
		}), nets.end());
	}
	// A persisted rename can make two originally-distinct nets share a display name (same as
	// older live renames); merge any such group here too, so ratsnest -- which
	// groups by Net* pointer, not name -- still treats them as connected after a reload.
	{
		std::map<std::string, std::shared_ptr<Net>> byName;
		auto &nets = m_board->Nets();
		for (auto it = nets.begin(); it != nets.end(); ) {
			auto found = byName.find((*it)->name);
			if (found == byName.end()) {
				byName[(*it)->name] = *it;
				++it;
				continue;
			}
			auto &survivor = found->second;
			if (savedSurvivors.count((*it)->original_name) && !savedSurvivors.count(survivor->original_name)) {
				auto previous = std::find(nets.begin(), it, survivor);
				AbsorbNet(**it, *survivor);
				std::swap(*previous, *it);
				survivor = *previous;
			} else {
				AbsorbNet(*survivor, **it);
			}
			it = nets.erase(it);
		}
	}
	const size_t nativeComponentCount = m_board->Components().size();
	// Start file-native pads at the default radius; custom pads already store their radius.
	for (auto &pin : m_board->Pins()) pin->diameter = 7;

	// Reconstitute user-added components (skip any already present to avoid duplicates)
	for (auto &uc : m_boardState.userComponents) {
		bool found = false;
		for (auto &comp : m_board->Components()) {
			if (comp->original_name == uc.name) { found = true; break; }
		}
		if (!found) {
			auto comp = MakeUserComponent(uc);
			for (auto &ucp : m_boardState.userComponentPins) {
				if (ucp.comp_name != uc.name) continue;
				m_board->Pins().push_back(MakeUserComponentPin(comp, ucp));
			}
			m_board->Components().push_back(comp);
			// Apply saved offset — user components are added after the main offset
			// loop runs, so they must be handled here to avoid being skipped. Pins here
			// always come from userComponentPins, i.e. already-final absolute positions
			// (there is no "base frame" pin set for plain user components), so the offset
			// must only move the outline, not shift the pins a second time.
			auto oit = m_boardState.componentOffsets.find(uc.name);
			if (oit != m_boardState.componentOffsets.end()) {
				MoveComponentBy(comp, oit->second.dx, oit->second.dy, /*includePins=*/false);
				if (oit->second.angle != 0.f) RotateComponentBy(comp, oit->second.angle, /*includePins=*/false);
			}
		}
	}

	// Reconstitute user-added BGAs
	for (auto &bga : m_boardState.userBGAs) {
		bool found = false;
		for (auto &comp : m_board->Components()) {
			if (comp->original_name == bga.name) { found = true; break; }
		}
		if (!found) {
			auto [comp, pins] = MakeBGAComponent(bga);
			m_board->Components().push_back(comp);
			for (auto &pin : pins) m_board->Pins().push_back(pin);
			// Same ordering fix for user BGAs. If Fine-Tune overrides exist for this BGA,
			// MakeBGAComponent returned pins at already-final absolute positions (see its
			// comment); the saved offset must then move the outline only, or the pins get
			// shifted a second time on top of the position they were saved at.
			bool pinsAreAbsolute = std::any_of(m_boardState.userComponentPins.begin(), m_boardState.userComponentPins.end(),
			    [&](const BoardState::UserComponentPin &p) { return p.comp_name == bga.name; });
			auto oit = m_boardState.componentOffsets.find(bga.name);
			if (oit != m_boardState.componentOffsets.end()) {
				MoveComponentBy(comp, oit->second.dx, oit->second.dy, !pinsAreAbsolute);
				if (oit->second.angle != 0.f) RotateComponentBy(comp, oit->second.angle, !pinsAreAbsolute);
			}
		}
	}

	// Apply metadata after both board-file and user-added parts exist.
	for (auto &comp : m_board->Components()) {
		auto it = m_boardState.componentRenames.find(comp->original_name);
		if (it != m_boardState.componentRenames.end()) {
			comp->name = it->second;
		}
	}
	for (auto &comp : m_board->Components()) {
		auto it = m_boardState.componentTypes.find(comp->original_name);
		if (it != m_boardState.componentTypes.end()) {
			comp->component_type = it->second;
		}
	}
	for (auto &comp : m_board->Components()) {
		auto it = m_boardState.componentICDetails.find(comp->original_name);
		if (it != m_boardState.componentICDetails.end()) {
			comp->ic_name = it->second.name;
			comp->top_mark = it->second.topMark;
		}
		auto source = m_boardState.componentSources.find(comp->original_name);
		if (source != m_boardState.componentSources.end()) {
			comp->manufacturer = source->second.manufacturer;
			comp->part_number = source->second.partNumber;
		}
	}
	// Migration: boards renamed under the pre-consolidation code path kept their original
	// component_type even after their REFDES prefix changed (renaming never used to touch
	// component_type). Self-heal any component with no explicit type override by reclassifying
	// from its current, possibly-renamed REFDES — explicit overrides above always win.
	for (auto &comp : m_board->Components()) {
		if (m_boardState.componentTypes.count(comp->original_name)) continue;
		EComponentType classified = ClassifyByRefdes(comp->name);
		if (classified != kComponentTypeUnknown && classified != comp->component_type)
			comp->component_type = classified;
	}
	for (auto &pin : m_board->Pins()) {
		if (!pin->GetComponent() || pin->original_number.empty()) continue;
		std::string key = pin->GetComponent()->original_name + ":" + pin->original_number;
		auto it = m_boardState.pinRenames.find(key);
		if (it != m_boardState.pinRenames.end()) {
			if (pin->name == pin->original_number) pin->name = it->second;
			pin->number = it->second;
		}
	}

	for (auto &pin : m_board->Pins()) {
		if (!pin->GetComponent() || pin->original_number.empty()) continue;
		std::string key = pin->GetComponent()->original_name + ":" + pin->original_number;
		auto it = m_boardState.pinNets.find(key);
		if (it == m_boardState.pinNets.end()) continue;
		// The assigned net may not exist in the board file at all (e.g. "NC", or any other
		// name typed in via the pin context menu that isn't part of the original netlist) --
		// recreate it on the fly rather than silently dropping the pin's net assignment.
		auto net = FindOrCreateNetByOriginalName(it->second);
		if (pin->net) {
			auto &old_pins = pin->net->pins;
			old_pins.erase(std::remove(old_pins.begin(), old_pins.end(), pin), old_pins.end());
		}
		if (std::find(net->pins.begin(), net->pins.end(), pin) == net->pins.end())
			net->pins.push_back(pin);
		pin->net = net.get();
	}

	// DNP/empty pins carry no functional connection -- detach them from whatever net the
	// reconstruction above assigned (file-native netlist or a pinNets override), so a pin
	// marked empty doesn't come back connected after a reload.
	if (!m_boardState.pinEmpty.empty()) {
		for (auto &pin : m_board->Pins()) {
			if (!pin->GetComponent() || pin->original_number.empty()) continue;
			std::string key = pin->GetComponent()->original_name + ":" + pin->original_number;
			if (!m_boardState.pinEmpty.count(key)) continue;
			if (pin->net) {
				auto &npins = pin->net->pins;
				npins.erase(std::remove(npins.begin(), npins.end(), pin), npins.end());
				pin->net = nullptr;
			}
		}
	}

	// Strip pins the user has permanently deleted (any component, board-file or user-added).
	// Runs last so it applies regardless of which reconstruction path produced the pin.
	if (!m_boardState.pinDeleted.empty()) {
		auto &boardPins = m_board->Pins();
		boardPins.erase(std::remove_if(boardPins.begin(), boardPins.end(),
		    [&](const std::shared_ptr<Pin> &pin) {
			    if (!pin->GetComponent() || pin->original_number.empty()) return false;
			    std::string key = pin->GetComponent()->original_name + ":" + pin->original_number;
			    if (!m_boardState.pinDeleted.count(key)) return false;
			    if (pin->net) {
				    auto &npins = pin->net->pins;
				    npins.erase(std::remove(npins.begin(), npins.end(), pin), npins.end());
			    }
			    auto &cpins = pin->GetComponent()->pins;
			    cpins.erase(std::remove(cpins.begin(), cpins.end(), pin), cpins.end());
			    return true;
		    }), boardPins.end());
	}

	for (size_t i = 0; i < nativeComponentCount; ++i) {
		const auto &comp = m_board->Components()[i];
		if (comp->is_dummy()) continue;
		auto offset = m_boardState.componentOffsets.find(comp->original_name);
		// The live rotate tool pivots about the footprint center. Reconstruct it
		// from board-file coordinates before replaying a saved transform.
		if (comp->pins.empty() || offset != m_boardState.componentOffsets.end())
			BuildComponentOutline(*comp);
		if (offset != m_boardState.componentOffsets.end()) {
			const auto &saved = offset->second;
			MoveComponentBy(comp, saved.dx, saved.dy);
			if (saved.angle != 0.f) RotateComponentBy(comp, saved.angle);
		}
	}
	for (const auto &entry : m_boardState.testPadSplits) {
		const auto &split = entry.second;
		const auto &components = m_board->Components();
		auto it = std::find_if(components.begin(), components.end(),
		    [&](const std::shared_ptr<Component> &part) { return part->original_name == split.source; });
		if (it == components.end()) continue;
		const auto source = *it;
		const auto pin = std::find_if(source->pins.begin(), source->pins.end(),
		    [&](const std::shared_ptr<Pin> &pad) { return pad->original_number == split.pin; });
		if (pin == source->pins.end()) continue;
		auto detached = MakeDetachedTestPad(*source, split);
		ApplyTestPadSplit(source, detached, *pin, split);
	}
	// Reconstitute saved single-terminal merges after per-pin overrides have been applied
	// against each pin's original board-file owner.
	for (const auto &merge : m_boardState.componentMerges) {
		std::shared_ptr<Component> survivor, absorbed;
		for (auto &comp : m_board->Components()) {
			if (comp->original_name == merge.first) survivor = comp;
			if (comp->original_name == merge.second) absorbed = comp;
		}
		if (!survivor || !absorbed || absorbed->pins.empty()) continue;
		for (auto &pin : absorbed->pins) {
			if (pin->original_component_name.empty()) pin->original_component_name = absorbed->original_name;
			pin->component = survivor;
			survivor->pins.push_back(pin);
		}
		absorbed->pins.clear();
		survivor->outline_done = false;
		auto &components = m_board->Components();
		components.erase(std::remove(components.begin(), components.end(), absorbed), components.end());
		m_absorbedComponents[merge.second] = absorbed;
	}

	RefreshNetSearch();
	RefreshComponentSearch();
}

void BoardView::InsertFootprint(const std::shared_ptr<Component> &component) {
	m_board->Components().push_back(component);
	for (const auto &pin : component->pins) {
		m_board->Pins().push_back(pin);
		if (pin->net) pin->net->pins.push_back(pin);
	}
	RefreshComponentSearch();
}

void BoardView::RemovePinFromNet(const std::shared_ptr<Pin> &pin) {
	if (!pin->net) return;
	auto &pins = pin->net->pins;
	pins.erase(std::remove(pins.begin(), pins.end(), pin), pins.end());
}

void BoardView::RemoveFootprint(const std::shared_ptr<Component> &component) {
	ClearAllHighlights();
	for (const auto &pin : component->pins) RemovePinFromNet(pin);
	auto &pins = m_board->Pins();
	pins.erase(std::remove_if(pins.begin(), pins.end(), [&](const std::shared_ptr<Pin> &pin) {
		return pin->GetComponent() == component;
	}), pins.end());
	auto &parts = m_board->Components();
	parts.erase(std::remove(parts.begin(), parts.end(), component), parts.end());
	RefreshComponentSearch();
}

void BoardView::RefreshComponentSearch() {
	++m_partListVersion;
	m_sizeBucketsDirty = true;
	searcher.setParts(m_board->Components());
	std::vector<std::string> partnames;
	for (auto &part : m_board->Components()) partnames.push_back(part->name);
	scparts.setDictionary(partnames);
	m_needsRedraw = true;
}

std::shared_ptr<Component> BoardView::MakeDetachedTestPad(const Component &source, const BoardState::TestPadSplit &split) {
	auto detached = std::make_shared<Component>();
	detached->original_name = split.detached;
	auto rename = m_boardState.componentRenames.find(split.detached);
	detached->name = rename == m_boardState.componentRenames.end() ? split.detached : rename->second;
	auto type = m_boardState.componentTypes.find(split.detached);
	detached->component_type = type == m_boardState.componentTypes.end() ? kComponentTypeTestPad : type->second;
	detached->board_side = source.board_side;
	detached->mount_type = source.mount_type;
	detached->revision = source.revision;
	return detached;
}

void BoardView::ApplyTestPadSplit(const std::shared_ptr<Component> &source, const std::shared_ptr<Component> &detached,
                                  const std::shared_ptr<Pin> &pad, const BoardState::TestPadSplit &split) {
	const auto pin = pad;
	auto &pins = source->pins;
	pins.erase(std::find(pins.begin(), pins.end(), pin));
	pin->component = detached;
	pin->original_component_name = source->original_name;
	pin->position = Point(split.x, split.y);
	pin->diameter = split.radius;
	detached->pins.push_back(pin);
	BuildComponentOutline(*detached);
	detached->saved_size_applied = false;
	auto offset = m_boardState.componentOffsets.find(detached->original_name);
	if (offset != m_boardState.componentOffsets.end()) {
		MoveComponentBy(detached, offset->second.dx, offset->second.dy);
		if (offset->second.angle != 0.f) RotateComponentBy(detached, offset->second.angle);
	}

	if (pins.size() == 1) {
		const auto &retained = pins.front();
		const auto saved = m_boardState.componentOffsets.find(source->original_name);
		const auto transform = saved == m_boardState.componentOffsets.end() ? BoardState::ComponentOffset{} : saved->second;
		const auto explicitPad = std::any_of(m_boardState.userComponentPins.begin(), m_boardState.userComponentPins.end(),
		    [&](const BoardState::UserComponentPin &p) { return p.comp_name == split.source && p.number == retained->original_number; });
		if (!explicitPad) retained->position = Point(split.retainedX + transform.dx, split.retainedY + transform.dy);
		BuildComponentOutline(*source);
		source->saved_size_applied = false;
		if (transform.angle != 0.f) RotateComponentBy(source, transform.angle, false);
	}
	m_board->Components().push_back(detached);
}

bool BoardView::SplitTestPad(Component &component, const Pin *preferredPin) {
	if (component.pins.size() != 2) return false;
	const auto original = component.original_name;
	const auto merge = std::find_if(m_boardState.componentMerges.begin(), m_boardState.componentMerges.end(),
	    [&](const std::pair<std::string, std::string> &entry) { return entry.first == original; });
	if (merge != m_boardState.componentMerges.end()) {
		const std::string absorbed = merge->second;
		if (!DoMergeSingleTerminalComponents(original, absorbed, false)) return false;
		PushCheckedUndo("Split " + component.name,
		    [this, original, absorbed]() { return DoMergeSingleTerminalComponents(original, absorbed, true); },
		    [this, original, absorbed]() { return DoMergeSingleTerminalComponents(original, absorbed, false); });
		return true;
	}

	const auto kept = component.pins[0].get() == preferredPin ? component.pins[1] : component.pins[0];
	const auto detachedPin = kept == component.pins[0] ? component.pins[1] : component.pins[0];
	if (detachedPin->original_number.empty() || detachedPin->original_number == kept->original_number) return false;
	const auto source = kept->GetComponent();
	std::string name;
	for (int suffix = 2; ; ++suffix) {
		name = original + "_" + std::to_string(suffix);
		auto matches = [&](const std::string &other) { return SDL_strcasecmp(name.c_str(), other.c_str()) == 0; };
		const auto &parts = m_board->Components();
		if (std::any_of(parts.begin(), parts.end(), [&](const auto &part) { return matches(part->name) || matches(part->original_name); })) continue;
		if (std::any_of(m_absorbedComponents.begin(), m_absorbedComponents.end(), [&](const auto &entry) { return matches(entry.first); })) continue;
		if (std::any_of(m_boardState.testPadSplits.begin(), m_boardState.testPadSplits.end(), [&](const auto &entry) { return matches(entry.second.detached); })) continue;
		break;
	}

	const auto saved = m_boardState.componentOffsets.find(original);
	const auto transform = saved == m_boardState.componentOffsets.end() ? BoardState::ComponentOffset{} : saved->second;
	const BoardState::TestPadSplit split{original, name, detachedPin->original_number,
	    detachedPin->position.x, detachedPin->position.y, detachedPin->diameter,
	    kept->position.x - transform.dx, kept->position.y - transform.dy};
	auto detached = MakeDetachedTestPad(*source, split);
	const Component before = *source;
	const Point keptPosition = kept->position, detachedPosition = detachedPin->position;
	const float keptRadius = kept->diameter;
	auto apply = [this, source, detached, detachedPin, split]() {
		if (!m_boardState.SetTestPadSplit(split, true)) return false;
		ApplyTestPadSplit(source, detached, detachedPin, split);
		RefreshComponentSearch();
		return true;
	};
	auto undo = [this, source, detached, kept, detachedPin, before, keptPosition, detachedPosition, keptRadius, split]() {
		if (!m_boardState.SetTestPadSplit(split, false)) return false;
		const auto visualMode = source->visualmode;
		*source = before;
		source->visualmode = visualMode;
		detachedPin->component = source;
		detachedPin->original_component_name.clear();
		kept->position = keptPosition;
		kept->diameter = keptRadius;
		detachedPin->position = detachedPosition;
		detachedPin->diameter = split.radius;
		detached->pins.clear();
		auto &components = m_board->Components();
		components.erase(std::remove(components.begin(), components.end(), detached), components.end());
		m_partHighlighted.erase(std::remove(m_partHighlighted.begin(), m_partHighlighted.end(), detached), m_partHighlighted.end());
		detached->visualmode = Component::CVMNormal;
		RefreshComponentSearch();
		return true;
	};
	if (!apply()) return false;
	PushCheckedUndo("Split " + component.name, undo, apply);
	return true;
}

bool BoardView::DoMergeSingleTerminalComponents(const std::string &survivorName, const std::string &absorbedName, bool merge) {
	if (!m_board) return false;
	std::shared_ptr<Component> survivor, absorbed;
	for (auto &comp : m_board->Components()) {
		if (comp->original_name == survivorName) survivor = comp;
		if (comp->original_name == absorbedName) absorbed = comp;
	}
	if (merge) {
		if (!survivor || !absorbed || survivor->pins.size() != 1 || absorbed->pins.size() != 1) return false;
		if (!m_boardState.SetComponentMerge(survivorName, absorbedName)) return false;
		auto pin = absorbed->pins.front();
		if (pin->original_component_name.empty()) pin->original_component_name = absorbedName;
		pin->component = survivor;
		survivor->pins.push_back(pin);
		absorbed->pins.clear();
		auto &components = m_board->Components();
		components.erase(std::remove(components.begin(), components.end(), absorbed), components.end());
		m_partHighlighted.erase(std::remove(m_partHighlighted.begin(), m_partHighlighted.end(), absorbed), m_partHighlighted.end());
		absorbed->visualmode = Component::CVMNormal;
		m_absorbedComponents[absorbedName] = absorbed;
	} else {
		if (!absorbed) {
			auto saved = m_absorbedComponents.find(absorbedName);
			if (saved != m_absorbedComponents.end()) absorbed = saved->second;
		}
		if (!survivor || survivor->pins.size() != 2 || !absorbed) return false;
		auto split = std::find_if(m_boardState.testPadSplits.begin(), m_boardState.testPadSplits.end(),
		    [&](const auto &entry) { return entry.second.detached == absorbedName; });
		auto pinIt = std::find_if(survivor->pins.begin(), survivor->pins.end(), [&](const std::shared_ptr<Pin> &pin) {
			if (split == m_boardState.testPadSplits.end()) return pin->original_component_name == absorbedName;
			return pin->original_component_name == split->first && pin->original_number == split->second.pin;
		});
		if (pinIt == survivor->pins.end() || !m_boardState.RemoveComponentMerge(survivorName, absorbedName)) return false;
		auto pin = *pinIt;
		survivor->pins.erase(pinIt);
		if (pin->original_component_name == absorbedName) pin->original_component_name.clear();
		pin->component = absorbed;
		absorbed->pins.push_back(pin);
		m_board->Components().push_back(absorbed);
		m_absorbedComponents.erase(absorbedName);
		absorbed->outline_done = false;
		absorbed->saved_size_applied = false;
	}
	survivor->outline_done = false;
	survivor->saved_size_applied = false;
	RefreshComponentSearch();
	return true;
}

void BoardView::SaveViewState() {
	if (!m_board || !m_validBoard) return;

	std::unordered_set<std::string> selected;
	for (auto &c : m_partHighlighted) selected.insert(c->original_name);

	std::string pinKey;
	if (m_pinSelected && m_pinSelected->GetComponent() && !m_pinSelected->original_number.empty())
		pinKey = (m_pinSelected->original_component_name.empty() ? m_pinSelected->GetComponent()->original_name : m_pinSelected->original_component_name) + ":" + m_pinSelected->original_number;

	m_boardState.SetViewState(m_scale, m_dx, m_dy, m_rotation, m_current_side);
	m_boardState.SetSelection(selected, pinKey);
}

void BoardView::RestoreViewState() {
	if (!m_board) return;

	if (m_boardState.viewState.valid) {
		m_scale    = m_boardState.viewState.scale;
		m_dx       = m_boardState.viewState.dx;
		m_dy       = m_boardState.viewState.dy;
		m_rotation = m_boardState.viewState.rotation & 3;
		m_current_side = m_boardState.viewState.side == kBoardSideBottom ? kBoardSideBottom : kBoardSideTop;
		m_needsRedraw = true;
	}

	if (m_boardState.selectedComponents.empty() && m_boardState.selectedPin.empty()) return;

	for (auto &comp : m_board->Components()) {
		if (m_boardState.selectedComponents.count(comp->original_name)) {
			comp->visualmode = comp->CVMSelected;
			m_partHighlighted.push_back(comp);
		}
	}
	if (!m_boardState.selectedPin.empty()) {
		for (auto &pin : m_board->Pins()) {
			if (!pin->GetComponent() || pin->original_number.empty()) continue;
			const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
			if (owner + ":" + pin->original_number == m_boardState.selectedPin) {
				m_pinSelected = pin;
				break;
			}
		}
	}
	m_needsRedraw = true;
}

bool BoardView::NetRenameWouldMerge(const std::string &original, const std::string &name) {
	const auto &nets = m_board->Nets();
	return std::any_of(nets.begin(), nets.end(), [&](const std::shared_ptr<Net> &net) {
		return net->original_name != original && net->name == name;
	});
}

bool BoardView::RenameNetWithUndo(const std::string &original, const std::string &name) {
	auto &nets = m_board->Nets();
	auto found = std::find_if(nets.begin(), nets.end(), [&](const std::shared_ptr<Net> &net) {
		return net->original_name == original;
	});
	if (found == nets.end()) return false;
	auto survivor = *found;
	if (name == survivor->name) return true;

	const std::string previous = survivor->name;
	const auto previousMembers = survivor->merged_original_names;
	std::vector<std::shared_ptr<Net>> absorbed;
	BoardState::NetMergeChanges forward, backward;
	auto rememberMember = [&](const std::string &member) {
		auto old = m_boardState.netMergeSurvivors.find(member);
		backward.emplace_back(member, old == m_boardState.netMergeSurvivors.end() ? "" : old->second);
		forward.emplace_back(member, original);
	};
	for (const auto &member : previousMembers) rememberMember(member);
	for (const auto &net : nets) {
		if (net == survivor || net->name != name) continue;
		absorbed.push_back(net);
		rememberMember(net->original_name);
		for (const auto &member : net->merged_original_names) rememberMember(member);
	}

	auto redo = [this, survivor, name, absorbed, forward]() {
		if (!m_boardState.SaveNetRename(survivor->original_name, name == survivor->original_name ? "" : name, forward))
			return false;
		ClearAllHighlights();
		survivor->name = name;
		ClassifyNetPowerGround(*survivor);
		auto &nets = m_board->Nets();
		for (const auto &net : absorbed) {
			AbsorbNet(*survivor, *net);
			nets.erase(std::remove(nets.begin(), nets.end(), net), nets.end());
		}
		RefreshNetSearch();
		return true;
	};
	auto undo = [this, survivor, previous, absorbed, backward, previousMembers]() {
		if (!m_boardState.SaveNetRename(survivor->original_name, previous == survivor->original_name ? "" : previous, backward))
			return false;
		ClearAllHighlights();
		survivor->name = previous;
		ClassifyNetPowerGround(*survivor);
		survivor->merged_original_names = previousMembers;
		for (const auto &net : absorbed) {
			for (const auto &pin : net->pins) pin->net = net.get();
			m_board->Nets().push_back(net);
		}
		auto &pins = survivor->pins;
		pins.erase(std::remove_if(pins.begin(), pins.end(), [&](const std::shared_ptr<Pin> &pin) {
			return pin->net != survivor.get();
		}), pins.end());
		RefreshNetSearch();
		return true;
	};
	if (!redo()) {
		m_undoRedoError = "Could not save the net rename. You can retry.";
		return false;
	}
	PushCheckedUndo("Rename net " + previous + " to " + name, undo, redo);
	return true;
}

void BoardView::RefreshNetSearch() {
	++m_netListVersion;
	searcher.setNets(m_board->Nets());
	std::vector<std::string> netnames;
	for (const auto &net : m_board->Nets()) netnames.push_back(net->name);
	scnets.setDictionary(netnames);
	m_needsRedraw = true;
}

void BoardView::DoRenameComponent(const std::string &original, const std::string &alias) {
	if (!m_board) return;
	for (auto &comp : m_board->Components()) {
		if (comp->original_name == original) {
			comp->name = (alias.empty() || alias == original) ? original : alias;
			break;
		}
	}
	if (alias.empty() || alias == original) {
		m_boardState.RemoveComponentRename(original);
	} else {
		m_boardState.SetComponentRename(original, alias);
	}
	RefreshComponentSearch();
}

bool BoardView::DoSetComponentICDetails(const std::string &original, const BoardState::ICDetails &details) {
	if (!m_board) return false;
	for (auto &comp : m_board->Components()) {
		if (comp->original_name != original) continue;
		if (!m_boardState.SetComponentICDetails(original, details.name, details.topMark)) return false;
		comp->ic_name = details.name;
		comp->top_mark = details.topMark;
		m_needsRedraw = true;
		return true;
	}
	return false;
}

bool BoardView::ChangeComponentICDetails(const std::string &original, const BoardState::ICDetails &details) {
	const auto found = m_boardState.componentICDetails.find(original);
	const auto previous = found == m_boardState.componentICDetails.end() ? BoardState::ICDetails{} : found->second;
	if (details.name == previous.name && details.topMark == previous.topMark) return true;
	if (!DoSetComponentICDetails(original, details)) return false;
	PushCheckedUndo("Set component identification: " + original,
	    [this, original, previous]() { return DoSetComponentICDetails(original, previous); },
	    [this, original, details]() { return DoSetComponentICDetails(original, details); });
	return true;
}

bool BoardView::ChangeComponentSource(const std::shared_ptr<Component> &component, const BoardState::ComponentSource &source) {
	const BoardState::ComponentSource previous{component->manufacturer, component->part_number};
	if (source.manufacturer == previous.manufacturer && source.partNumber == previous.partNumber) return true;
	auto apply = [this, component](const BoardState::ComponentSource &next) {
		if (!m_boardState.SetComponentSource(component->original_name, next)) return false;
		component->manufacturer = next.manufacturer;
		component->part_number = next.partNumber;
		m_needsRedraw = true;
		return true;
	};
	if (!apply(source)) return false;
	PushCheckedUndo("Set manufacturer or part number: " + component->name,
	    [apply, previous]() { return apply(previous); }, [apply, source]() { return apply(source); });
	return true;
}

void BoardView::DoSetComponentType(const std::string &original, EComponentType type) {
	if (!m_board) return;
	for (auto &comp : m_board->Components()) {
		if (comp->original_name == original) {
			comp->component_type = type;
			++m_partListVersion;
			m_sizeBucketsDirty = true;
			break;
		}
	}
	m_boardState.SetComponentType(original, type);
}

void BoardView::ApplyStickyType(std::shared_ptr<Component> comp) {
	if (m_stickyTypeIdx < 0 || !comp) return;
	const char *prefix = kStickyTypes[m_stickyTypeIdx].prefix;
	std::string original = comp->original_name;
	if (!prefix) {
		ChangeComponentState(*comp, "", BoardState::kRevisionEmpty);
		return;
	}
	const std::string &name = comp->name;
	std::string oldName = name;
	EComponentType oldType = comp->component_type;
	size_t j = 0;
	while (j < name.size() && !(name[j] >= '0' && name[j] <= '9')) ++j;
	std::string newName = std::string(prefix) + name.substr(j);
	EComponentType newType = ClassifyByRefdes(prefix);
	DoRenameComponent(original, newName);
	DoSetComponentType(original, newType);
	PushUndo("Rename " + oldName + " -> " + newName,
	    [this, original, oldName, oldType]() { DoRenameComponent(original, oldName); DoSetComponentType(original, oldType); },
	    [this, original, newName, newType]() { DoRenameComponent(original, newName); DoSetComponentType(original, newType); });
}

/** Overlay and Windows
 *
 *
 */
