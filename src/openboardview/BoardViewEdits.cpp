#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "BoardViewStickyTypes.h"
#include "Board.h"
#include "BoardState.h"
#include "ComponentTypes.h"
#include "utils.h"
#include "vectorhulls.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

bool BoardView::ComponentIsEmpty(const std::string &original) const {
	return m_boardState.GetComponentState(original, m_boardState.activeRevision) == BoardState::kRevisionEmpty;
}

bool BoardView::ChangeComponentVisibility(const Component &component, ComponentVisibilityAction action) {
	const auto &current = m_boardState.activeRevision;
	if (current.empty()) return false;
	const std::string original = component.original_name;
	std::map<std::string, bool> before, after;
	std::string label;
	if (action == ComponentVisibilityAction::ToggleCurrent) {
		const bool hidden = m_boardState.IsComponentHidden(original);
		before[current] = hidden;
		after[current] = !hidden;
		label = (hidden ? "Show " : "Hide ") + component.name + " on " + current;
	} else {
		if (!ComponentIsPresentInActiveRevision(&component)) return false;
		for (const auto &revision : m_boardState.revisions) {
			const bool hide = revision != current;
			if (m_boardState.IsComponentHidden(original, revision) == hide) continue;
			before[revision] = !hide;
			after[revision] = hide;
		}
		if (after.empty()) return true;
		label = "Hide " + component.name + " on all except " + current;
	}
	auto apply = [this, original](const std::map<std::string, bool> &changes) {
		if (!m_boardState.SetComponentHidden(original, changes)) return false;
		m_needsRedraw = true;
		return true;
	};
	if (!apply(after)) {
		m_undoRedoError = "Could not save visibility for " + component.name + ".";
		return false;
	}
	PushCheckedUndo(label, [apply, before]() { return apply(before); }, [apply, after]() { return apply(after); });
	return true;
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
	PushCheckedUndo(label, [apply, previous]() { return apply(previous); }, [apply, state]() { return apply(state); });
	return true;
}

bool BoardView::ComponentIsPresentInActiveRevision(const Component *component) const {
	return !component || m_boardState.IsComponentPresentInActiveRevision(component->original_name, component->revision);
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
	if (IsDiodeType(component.component_type)) label = "Set diode polarity: " + component.name;
	if (!revision.empty()) label += " (" + revision + ")";
	PushCheckedUndo(label, [apply, previous]() { return apply(previous); }, [apply, value]() { return apply(value); });
	return true;
}

namespace {
	void AbsorbNet(Net &survivor, const Net &absorbed) {
		survivor.merged_original_names.push_back(absorbed.original_name);
		survivor.merged_original_names.insert(survivor.merged_original_names.end(),
		    absorbed.merged_original_names.begin(), absorbed.merged_original_names.end());
		for (const auto &pin : absorbed.pins) {
			pin->net = &survivor;
			survivor.pins.push_back(pin);
		}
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

void BoardView::OrientComponent(const std::shared_ptr<Component> &comp, float angle_deg, bool mirrored, bool includePins) {
	float cx   = comp->centerpoint.x;
	float cy   = comp->centerpoint.y;
	float rad  = angle_deg * (float)M_PI / 180.0f;
	float cosA = cosf(rad);
	float sinA = sinf(rad);

	auto orient = [&](float &x, float &y) {
		float dx = mirrored ? cx - x : x - cx, dy = y - cy;
		x = cx + dx * cosA - dy * sinA;
		y = cy + dx * sinA + dy * cosA;
	};

	if (includePins)
		for (auto &pin : comp->pins) orient(pin->position.x, pin->position.y);
	for (auto &pt  : comp->outline) orient(pt.x, pt.y);
	for (auto &pt  : comp->hull)    orient(pt.x, pt.y);
	orient(comp->p1.x, comp->p1.y);
	orient(comp->p2.x, comp->p2.y);

	if (mirrored) comp->resizeCenterOffset.x = -comp->resizeCenterOffset.x;
	comp->resizeCenterOffset = VHRotateV(comp->resizeCenterOffset, rad);

	// Recalculate axis-aligned bounding box from the transformed outline.
	comp->omin = comp->omax = {comp->outline[0].x, comp->outline[0].y};
	for (auto &pt : comp->outline) {
		comp->omin.x = std::min(comp->omin.x, pt.x);
		comp->omin.y = std::min(comp->omin.y, pt.y);
		comp->omax.x = std::max(comp->omax.x, pt.x);
		comp->omax.y = std::max(comp->omax.y, pt.y);
	}
}

bool BoardView::ResizeComponentTo(const std::shared_ptr<Component> &comp, float target_w, float target_h, bool resizePins) {
	if (!comp->outline_done || !std::isfinite(target_w) || !std::isfinite(target_h) ||
	    target_w <= 0.f || target_h <= 0.f) return false;
	// Use the longer outline edge as the package width axis. Some outline builders
	// start with a short edge (notably two-pad passives), so edge 0->1 is not reliable.
	const int edge = comp->ResizeWidthEdge();
	const auto &a = comp->outline[edge], &b = comp->outline[(edge + 1) % 4];
	float axis_x = b.x - a.x, axis_y = b.y - a.y;
	const float axis_len = std::hypot(axis_x, axis_y);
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
	if (resizePins) {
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
			const float w0 = comp->pins[0]->position.x * axis_x + comp->pins[0]->position.y * axis_y;
			const float w1 = comp->pins[1]->position.x * axis_x + comp->pins[1]->position.y * axis_y;
			const float sides[2] = {w0 <= w1 ? -1.f : 1.f, w0 <= w1 ? 1.f : -1.f};
			for (size_t i = 0; i < 2; ++i) {
				auto &pin = comp->pins[i];
				pin->position.x = (center_w + sides[i] * end_offset) * axis_x + center_h * perp_x;
				pin->position.y = (center_w + sides[i] * end_offset) * axis_y + center_h * perp_y;
				pin->diameter = pad_radius;
			}
		}
	}
	sc(comp->p1.x, comp->p1.y);
	sc(comp->p2.x, comp->p2.y);
	const auto previousCenter = comp->centerpoint;
	comp->centerpoint = {
	    ((min_w + max_w) * 0.5f) * axis_x + ((min_h + max_h) * 0.5f) * perp_x,
	    ((min_w + max_w) * 0.5f) * axis_y + ((min_h + max_h) * 0.5f) * perp_y};
	comp->resizeCenterOffset.x += comp->centerpoint.x - previousCenter.x;
	comp->resizeCenterOffset.y += comp->centerpoint.y - previousCenter.y;

	comp->omin = comp->omax = {comp->outline[0].x, comp->outline[0].y};
	for (auto &pt : comp->outline) {
		comp->omin.x = std::min(comp->omin.x, pt.x);
		comp->omin.y = std::min(comp->omin.y, pt.y);
		comp->omax.x = std::max(comp->omax.x, pt.x);
		comp->omax.y = std::max(comp->omax.y, pt.y);
	}
	comp->outline_done = true;
	comp->saved_size_applied = true;
	comp->resizeWidthEdge = edge;
	m_sizeBucketsDirty = true;
	if (resizePins) RestoreAlignedPins(*comp);
	return true;
}

void BoardView::DoRenamePin(const std::string &comp_original, const std::string &pin_original, const std::string &alias) {
	if (!m_board) return;
	for (auto &pin : m_board->Pins()) {
		if (!pin->GetComponent()) continue;
		const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
		if (owner == comp_original && pin->original_number == pin_original) {
			pin->SetDisplayNumber(alias);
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

std::string BoardView::NetOriginalNameForInput(const std::string &name) const {
	// The editor shows aliases, which may also be original IDs of other nets.
	for (const auto &net : m_board->Nets()) {
		if (net->name == name) return net->original_name;
	}
	// A user-created net may need to be recreated from its saved alias.
	for (const auto &rename : m_boardState.netRenames) {
		if (rename.second == name) return rename.first;
	}
	return name;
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

void BoardView::AssignPinNet(const std::shared_ptr<Pin> &pin, const std::string &netName) {
	const auto target = netName.empty() ? nullptr : FindOrCreateNetByOriginalName(netName);
	if (pin->net == target.get()) return;
	if (pin->net) {
		auto &pins = pin->net->pins;
		pins.erase(std::remove(pins.begin(), pins.end(), pin), pins.end());
	}
	pin->net = target.get();
	if (target) target->pins.push_back(pin);
}

void BoardView::RestoreBoardPinNet(const std::shared_ptr<Pin> &pin) {
	if (!pin->has_revision_net) return;
	AssignPinNet(pin, pin->board_net_before_revision);
	pin->has_revision_net = false;
	pin->board_net_before_revision.clear();
}

void BoardView::RefreshRevisionPinNets() {
	if (!m_board) return;
	const auto scope = m_boardState.revisionPinNets.find(m_boardState.activeRevision);
	for (const auto &pin : m_board->Pins()) {
		RestoreBoardPinNet(pin);
		const auto part = pin->GetComponent();
		if (scope == m_boardState.revisionPinNets.end() || !part || pin->original_number.empty()) continue;
		const auto &owner = pin->original_component_name.empty() ? part->original_name : pin->original_component_name;
		const auto key = owner + ":" + pin->original_number;
		const auto net = scope->second.find(key);
		if (net == scope->second.end() || m_boardState.pinEmpty.count(key)) continue;
		pin->board_net_before_revision = pin->net ? pin->net->original_name : std::string{};
		pin->has_revision_net = true;
		AssignPinNet(pin, net->second);
	}
	RefreshNetSearch();
}

void BoardView::SetActiveBoardRevision(const std::string &revision) {
	if (m_boardState.SetActiveRevision(revision)) RefreshRevisionPinNets();
}

bool BoardView::ChangeRevisionPinNet(const std::string &pinKey, const std::string &net) {
	const auto revision = m_boardState.activeRevision;
	const auto previous = m_boardState.GetRevisionPinNet(revision, pinKey);
	if (net == previous) return true;
	auto apply = [this, revision, pinKey](const std::string &value) {
		if (!m_boardState.SetRevisionPinNet(revision, pinKey, value)) return false;
		if (!value.empty()) FindOrCreateNetByOriginalName(value);
		RefreshRevisionPinNets();
		return true;
	};
	if (!apply(net)) return false;
	PushCheckedUndo("Change pin net for " + revision, [apply, previous]() { return apply(previous); },
	                [apply, net]() { return apply(net); });
	return true;
}

void BoardView::DoSetPinNet(const std::string &comp_original, const std::string &pin_original, const std::string &net_original_name) {
	if (!m_board) return;

	for (auto &pin : m_board->Pins()) {
		if (!pin->GetComponent()) continue;
		const std::string &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
		if (owner != comp_original || pin->original_number != pin_original) continue;

		if (!m_boardState.SetPinNet(comp_original, pin_original, net_original_name)) return;
		RestoreBoardPinNet(pin);
		AssignPinNet(pin, net_original_name);
		RefreshRevisionPinNets();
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
		if (pin->has_revision_net) oldNetOriginal = pin->board_net_before_revision;
		else if (pin->net) oldNetOriginal = pin->net->original_name;
		hadNet = !oldNetOriginal.empty();
		break;
	}
	PushUndo("Set net for pin " + pin_original,
	    [this, comp_original, pin_original, hadNet, oldNetOriginal]() {
		    if (hadNet) {
			    DoSetPinNet(comp_original, pin_original, oldNetOriginal);
			    return;
		    }
		    if (!m_boardState.RemovePinNet(comp_original, pin_original)) return;
		    for (auto &pin : m_board->Pins()) {
			    if (!pin->GetComponent()) continue;
			    const auto &owner = pin->original_component_name.empty() ? pin->GetComponent()->original_name : pin->original_component_name;
			    if (owner != comp_original || pin->original_number != pin_original) continue;
			    RestoreBoardPinNet(pin);
			    AssignPinNet(pin, "");
			    break;
		    }
		    RefreshRevisionPinNets();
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
		const auto initialShift = VHRotateV(comp->resizeCenterOffset, -angle * M_PI / 180.0);
		if (!SaveComponentTransform(*comp, delta.x, delta.y, angle, pivot, initialShift)) {
			m_dragging_token = 0;
			m_undoRedoError = "Could not save the move. You can retry.";
			return;
		}
		PushComponentTransformUndo(comp, delta.x, delta.y, angle, "Move " + comp->name);
	}
	m_componentMoveAccum    = {0.f, 0.f};
	m_componentMoveRotation = 0.f;
	m_componentMoveAxis     = 0;
	ClearComponentMoveSnapState();
	m_componentMoveActive   = false;
	m_dragging_token        = 0;
	m_draggingLastFrame     = false;
	m_componentMoving.reset();
	m_needsRedraw           = true;
}

void BoardView::RestoreComponentTransform(const std::shared_ptr<Component> &comp, const BoardState::ComponentOffset &offset, bool includePins) {
	MoveComponentBy(comp, offset.dx, offset.dy, includePins);
	if (offset.angle != 0.f || offset.mirrored) OrientComponent(comp, offset.angle, offset.mirrored, includePins);
}

bool BoardView::FlipComponentWithUndo(const std::shared_ptr<Component> &comp, bool leftRight) {
	if (!comp || !ComponentOutlineIsValid(*comp)) return false;
	// Quarter turns swap the screen axes. A top-bottom flip is a left-right flip followed by 180 degrees.
	const float angle = (leftRight != bool(m_rotation & 1)) ? 0.f : 180.f;
	auto flip = [this, comp, angle]() {
		auto next = m_boardState.GetFootprintOffset(comp->original_name);
		next.mirrored = !next.mirrored;
		next.angle = angle - next.angle;
		const ImVec2 pivot(comp->centerpoint.x - comp->resizeCenterOffset.x,
		                   comp->centerpoint.y - comp->resizeCenterOffset.y);
		const ImVec2 packageCenter((comp->outline[0].x + comp->outline[2].x) * 0.5f,
		                           (comp->outline[0].y + comp->outline[2].y) * 0.5f);
		// Replay starts before resizing. Reflect about the same package center in both frames.
		const bool flipX = angle == 0.f;
		if (flipX) next.dx += 2.f * (packageCenter.x - pivot.x);
		else next.dy += 2.f * (packageCenter.y - pivot.y);
		if (!m_boardState.SetComponentOffset(comp->original_name, next, pivot.x, pivot.y)) return false;
		const float dx = flipX ? 2.f * (packageCenter.x - comp->centerpoint.x) : 0.f;
		const float dy = flipX ? 0.f : 2.f * (packageCenter.y - comp->centerpoint.y);
		OrientComponent(comp, angle, true);
		if (dx != 0.f || dy != 0.f) MoveComponentBy(comp, dx, dy);
		m_needsRedraw = true;
		return true;
	};
	if (!flip()) {
		m_undoRedoError = "Could not save the component flip. You can retry.";
		return false;
	}
	PushCheckedUndo("Flip " + comp->name + (leftRight ? " left–right" : " top–bottom"), flip, flip);
	return true;
}

bool BoardView::SaveComponentTransform(const Component &comp, float dx, float dy, float angle, ImVec2 pivot, ImVec2 resizeShift) {
	auto next = m_boardState.GetFootprintOffset(comp.original_name);
	const ImVec2 rotatedShift = VHRotateV(resizeShift, angle * M_PI / 180.0);
	next.dx += dx + resizeShift.x - rotatedShift.x;
	next.dy += dy + resizeShift.y - rotatedShift.y;
	next.angle += angle;
	return m_boardState.SetComponentOffset(comp.original_name, next, pivot.x - resizeShift.x, pivot.y - resizeShift.y);
}

bool BoardView::DoTransformComponent(const std::shared_ptr<Component> &comp, float dx, float dy, float angle) {
	if (!SaveComponentTransform(*comp, dx, dy, angle, comp->centerpoint, comp->resizeCenterOffset)) return false;
	if (dx != 0.f || dy != 0.f) MoveComponentBy(comp, dx, dy);
	if (angle != 0.f) OrientComponent(comp, angle, false);
	m_needsRedraw = true;
	return true;
}

void BoardView::PushComponentTransformUndo(const std::shared_ptr<Component> &comp, float dx, float dy,
                                          float angle, const std::string &label) {
	PushCheckedUndo(label,
	    [this, comp, dx, dy, angle]() { return DoTransformComponent(comp, -dx, -dy, -angle); },
	    [this, comp, dx, dy, angle]() { return DoTransformComponent(comp, dx, dy, angle); });
}

bool BoardView::TransformComponentWithUndo(const std::shared_ptr<Component> &comp, float dx, float dy,
                                          float angle, const std::string &label) {
	if (!DoTransformComponent(comp, dx, dy, angle)) {
		m_undoRedoError = "Could not save the component transform. You can retry.";
		return false;
	}
	PushComponentTransformUndo(comp, dx, dy, angle, label);
	return true;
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
	m_undoRedoStatus.clear();
	m_undoRedoStatusUntil = 0.0;
}

void BoardView::Undo() {
	if (m_undoStack.empty()) return;
	UndoAction action = std::move(m_undoStack.back());
	m_undoStack.pop_back();
	m_undoRedoInProgress = true;
	const bool success = action.undo();
	m_undoRedoInProgress = false;
	m_undoRedoError = success ? std::string() : "Could not undo " + action.label + ". You can retry.";
	if (success) {
		m_undoRedoStatus = "Undid: " + action.label;
		m_undoRedoStatusUntil = ImGui::GetTime() + 4.0;
		m_sizeBucketsDirty = true;
		++m_searchDetailsVersion;
	} else {
		m_undoRedoStatus.clear();
		m_undoRedoStatusUntil = 0.0;
	}
	(success ? m_redoStack : m_undoStack).push_back(std::move(action));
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
	if (success) {
		m_undoRedoStatus = "Redid: " + action.label;
		m_undoRedoStatusUntil = ImGui::GetTime() + 4.0;
		m_sizeBucketsDirty = true;
		++m_searchDetailsVersion;
	} else {
		m_undoRedoStatus.clear();
		m_undoRedoStatusUntil = 0.0;
	}
	(success ? m_undoStack : m_redoStack).push_back(std::move(action));
	m_needsRedraw = true;
}

void BoardView::ApplyRenames() {
	if (!m_board) return;
	m_absorbedComponents.clear();
	m_mergedPinSnapshots.clear();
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
		auto resolveRoot = [&](std::string name) {
			std::unordered_set<std::string> visited;
			while (visited.insert(name).second) {
				const auto it = m_boardState.netMergeSurvivors.find(name);
				if (it == m_boardState.netMergeSurvivors.end()) break;
				name = it->second;
			}
			return name;
		};
		std::unordered_set<std::string> absorbedRoots;
		for (const auto &entry : m_boardState.netMergeSurvivors) {
			const std::string rootName = resolveRoot(entry.second);
			if (rootName == entry.first) continue;
			absorbedRoots.insert(entry.first);
			savedSurvivors.insert(rootName);
			auto survivor = originals.find(rootName);
			if (survivor == originals.end()) {
				auto net = std::make_shared<Net>();
				net->original_name = rootName;
				const auto alias = m_boardState.netRenames.find(rootName);
				net->name = alias == m_boardState.netRenames.end() ? rootName : alias->second;
				net->board_side = kBoardSideBoth;
				ClassifyNetPowerGround(*net);
				nets.push_back(net);
				survivor = originals.emplace(rootName, net).first;
			}
			const auto member = originals.find(entry.first);
			if (member != originals.end() && member->second != survivor->second)
				AbsorbNet(*survivor->second, *member->second);
			else if (member == originals.end())
				survivor->second->merged_original_names.push_back(entry.first);
		}
		nets.erase(std::remove_if(nets.begin(), nets.end(), [&](const std::shared_ptr<Net> &net) {
			return absorbedRoots.count(net->original_name) != 0;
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
	// BRDPin defaults to 0.5 when the reader has no radius. Use the viewer fallback in that case.
	for (auto &pin : m_board->Pins())
		if (!(pin->diameter > 0.f) || pin->diameter == BRDPin{}.radius || !std::isfinite(pin->diameter))
			pin->diameter = 7.f;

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
				RestoreComponentTransform(comp, oit->second, false);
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
				RestoreComponentTransform(comp, oit->second, !pinsAreAbsolute);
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
	if (!m_boardState.pinRenames.empty()) {
		for (const auto &part : m_board->Components()) RestorePinNumbers(*part);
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

	for (size_t i = 0; i < nativeComponentCount; ++i) {
		const auto &comp = m_board->Components()[i];
		if (comp->is_dummy()) continue;
		auto offset = m_boardState.componentOffsets.find(comp->original_name);
		// The live rotate tool pivots about the footprint center. Reconstruct it
		// from board-file coordinates before replaying a saved transform.
		if (comp->pins.empty() || offset != m_boardState.componentOffsets.end())
			BuildComponentOutline(*comp);
		if (offset != m_boardState.componentOffsets.end()) {
			RestoreComponentTransform(comp, offset->second, true);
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
		auto &snapshots = m_mergedPinSnapshots[survivor->original_name];
		snapshots.clear();
		for (const auto &pin : survivor->pins) snapshots.push_back({pin, pin->position, pin->diameter});
		for (const auto &pin : absorbed->pins) snapshots.push_back({pin, pin->position, pin->diameter});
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
		const auto pose = m_boardState.GetFootprintOffset(survivor->original_name);
		if (!pose.IsIdentity()) {
			BuildComponentOutline(*survivor);
			RestoreComponentTransform(survivor, pose, true);
		}
	}

	// Strip pins the user has permanently deleted (any component, board-file or user-added).
	// Replay splits and merges first so deleting one pin preserves its footprint.
	if (!m_boardState.pinDeleted.empty()) {
		auto &boardPins = m_board->Pins();
		boardPins.erase(std::remove_if(boardPins.begin(), boardPins.end(),
		    [&](const std::shared_ptr<Pin> &pin) {
			    const auto component = pin->GetComponent();
			    if (!component || pin->original_number.empty()) return false;
			    const auto &owner = pin->original_component_name.empty() ? component->original_name : pin->original_component_name;
			    const std::string key = owner + ":" + pin->original_number;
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

	// Splits and merges above establish which pins belong to the deleted footprint.
	if (!m_boardState.deletedComponents.empty()) {
		auto deleted = [&](const std::shared_ptr<Component> &part) {
			return part && m_boardState.deletedComponents.count(part->original_name);
		};
		auto removePins = [&](SharedVector<Pin> &pins) {
			pins.erase(std::remove_if(pins.begin(), pins.end(), [&](const std::shared_ptr<Pin> &pin) {
				return deleted(pin->GetComponent());
			}), pins.end());
		};
		for (auto &net : m_board->Nets()) removePins(net->pins);
		removePins(m_board->Pins());
		auto &parts = m_board->Components();
		parts.erase(std::remove_if(parts.begin(), parts.end(), deleted), parts.end());
	}
	for (const auto &revision : m_boardState.revisionPinNets)
		for (const auto &entry : revision.second) FindOrCreateNetByOriginalName(entry.second);
	RefreshRevisionPinNets();
	RefreshComponentSearch();
}

void BoardView::InsertFootprint(const std::shared_ptr<Component> &component) {
	m_board->Components().push_back(component);
	for (const auto &pin : component->pins) {
		m_board->Pins().push_back(pin);
		if (pin->net) pin->net->pins.push_back(pin);
	}
	if (!m_boardState.revisionPinNets.empty()) RefreshRevisionPinNets();
	RefreshComponentSearch();
}

BoardState::PadIdentity BoardView::PadIdentityFor(const Pin &pin, const Component &owner) {
	return {pin.original_component_name.empty() ? owner.original_name : pin.original_component_name,
	        pin.original_number};
}

bool BoardView::ChangePadConnection(BoardState::PadConnection connection, bool enabled) {
	if (connection.second < connection.first) std::swap(connection.first, connection.second);
	const auto resolved = m_boardState.resolvedPadConnections.find(connection);
	const std::string net = resolved == m_boardState.resolvedPadConnections.end() ? "" : resolved->second;
	if ((!net.empty() || m_boardState.padConnections.count(connection)) == enabled) {
		m_undoRedoError.clear();
		return true;
	}
	auto apply = [this, connection, net](bool present) {
		if (!m_boardState.SetPadConnection(connection, present, net)) return false;
		m_needsRedraw = true;
		return true;
	};
	if (!apply(enabled)) {
		m_undoRedoError = "Could not save the pad connection. You can retry.";
		return false;
	}
	PushCheckedUndo(enabled ? "add pad connection" : "remove pad connection",
	                [apply, enabled]() { return apply(!enabled); },
	                [apply, enabled]() { return apply(enabled); });
	return true;
}

bool BoardView::ResolvePadConnection(BoardState::PadConnection connection, std::string name, std::string &error) {
	error.clear();
	const auto start = name.find_first_not_of(" \t\r\n");
	if (start == std::string::npos) {
		error = "Enter a net name.";
		return false;
	}
	name = name.substr(start, name.find_last_not_of(" \t\r\n") - start + 1);
	name = NetOriginalNameForInput(name);
	if (connection.second < connection.first) std::swap(connection.first, connection.second);
	const auto findPads = [this, connection]() {
		std::array<std::shared_ptr<Pin>, 2> pads;
		for (const auto &pin : m_board->Pins()) {
			const auto owner = pin->GetComponent();
			if (!owner) continue;
			const auto id = PadIdentityFor(*pin, *owner);
			if (id != connection.first && id != connection.second) continue;
			auto &pad = pads[id == connection.first ? 0 : 1];
			if (pad) return std::array<std::shared_ptr<Pin>, 2>{}; // ambiguous identifier
			pad = pin;
		}
		return pads;
	};
	const auto pads = findPads();
	std::array<std::string, 2> previousNets, previousOverrides;
	for (size_t i = 0; i < pads.size(); ++i) {
		const auto &pin = pads[i];
		if (!pin || !ComponentIsPresentInActiveRevision(pin->GetComponent().get())) {
			error = "Both pads must be available on this revision.";
			return false;
		}
		const auto &id = i == 0 ? connection.first : connection.second;
		const auto key = id.first + ":" + id.second;
		if (m_boardState.pinEmpty.count(key)) {
			error = "Unmark empty pads before resolving the connection.";
			return false;
		}
		const auto saved = m_boardState.pinNets.find(key);
		if (saved != m_boardState.pinNets.end()) previousOverrides[i] = saved->second;
		previousNets[i] = pin->has_revision_net ? pin->board_net_before_revision :
		                  (pin->net ? pin->net->original_name : "");
	}
	const auto apply = [this, connection, findPads, previousNets, previousOverrides](
	    const std::string &net, const std::shared_ptr<Net> &created) {
		const auto targets = findPads();
		if (!targets[0] || !targets[1] || !m_boardState.SetPadResolution(connection, net, previousOverrides))
			return false;
		// Keep the same object on redo. Later edits such as a rename can retain this net.
		auto &nets = m_board->Nets();
		if (created && !net.empty() && !contains(created, nets)) nets.push_back(created);
		for (size_t i = 0; i < targets.size(); ++i) {
			RestoreBoardPinNet(targets[i]);
			AssignPinNet(targets[i], net.empty() ? previousNets[i] : net);
		}
		if (created && net.empty() && created->pins.empty())
			nets.erase(std::remove(nets.begin(), nets.end(), created), nets.end());
		RefreshRevisionPinNets();
		return true;
	};
	const auto &nets = m_board->Nets();
	const auto count = nets.size();
	if (!apply(name, nullptr)) {
		error = "Could not save the connection. You can retry.";
		return false;
	}
	const auto created = nets.size() > count ? nets.back() : nullptr;
	PushCheckedUndo("resolve pad connection", [apply, created]() { return apply("", created); },
	                [apply, name, created]() { return apply(name, created); });
	return true;
}

bool BoardView::CanQuickResolve(const Pin &pin) {
	const auto *net = pin.net;
	return net && !net->name.empty() && net->original_name != "UNCONNECTED" &&
	       SDL_strcasecmp(net->name.c_str(), "NC") != 0;
}

void BoardView::QuickResolvePadConnections(const std::shared_ptr<Pin> &pin) {
	m_undoRedoError.clear();
	if (!pin || !CanQuickResolve(*pin)) return;
	const auto owner = pin->GetComponent();
	if (!owner) return;
	const auto endpoint = PadIdentityFor(*pin, *owner);
	const std::string netName = pin->net->name;
	std::string firstError;
	auto &connections = m_boardState.padConnections;
	for (auto next = connections.begin(); next != connections.end();) {
		// Resolving a connection erases that entry from the set.
		const auto current = next++;
		if (current->first != endpoint && current->second != endpoint) continue;
		std::string error;
		if (!ResolvePadConnection(*current, netName, error) && firstError.empty())
			firstError = std::move(error);
	}
	m_undoRedoError = std::move(firstError);
}

void BoardView::FinishPadConnection(const std::shared_ptr<Pin> &target) {
	if (!target || target == m_padConnectionStart) return;
	const auto sourceOwner = m_padConnectionStart->GetComponent();
	const auto targetOwner = target->GetComponent();
	if (!sourceOwner || !ComponentIsPresentInActiveRevision(sourceOwner.get()) ||
	    !contains(m_padConnectionStart, m_board->Pins())) {
		m_padConnectionStart.reset();
		m_undoRedoError = "The starting pad is no longer available on this revision.";
		return;
	}
	if (!targetOwner || target->original_number.empty()) return;
	if (ChangePadConnection({PadIdentityFor(*m_padConnectionStart, *sourceOwner), PadIdentityFor(*target, *targetOwner)}, true))
		m_padConnectionStart.reset();
}

void BoardView::RemovePinFromNet(const std::shared_ptr<Pin> &pin) {
	RestoreBoardPinNet(pin);
	if (!pin->net) return;
	auto &pins = pin->net->pins;
	pins.erase(std::remove(pins.begin(), pins.end(), pin), pins.end());
}

bool BoardView::DeletePin(std::shared_ptr<Pin> pin) {
	if (!m_board || !pin || pin->original_number.empty() || !contains(pin, m_board->Pins())) return false;
	const auto owner = pin->GetComponent();
	if (!owner) return false;
	const size_t ownerIndex = std::find(owner->pins.begin(), owner->pins.end(), pin) - owner->pins.begin();
	const size_t boardIndex = std::find(m_board->Pins().begin(), m_board->Pins().end(), pin) - m_board->Pins().begin();
	const std::string originalOwner = pin->original_component_name.empty() ? owner->original_name : pin->original_component_name;
	const std::string originalNumber = pin->original_number;
	const std::string baseNet = pin->has_revision_net ? pin->board_net_before_revision :
	    (pin->net ? pin->net->original_name : std::string{});

	auto erase = [this, pin, owner, originalOwner, originalNumber]() {
		if (!m_boardState.SetPinDeleted(originalOwner, originalNumber)) return false;
		RemovePinFromNet(pin);
		pin->net = nullptr;
		auto &boardPins = m_board->Pins();
		boardPins.erase(std::remove(boardPins.begin(), boardPins.end(), pin), boardPins.end());
		owner->pins.erase(std::remove(owner->pins.begin(), owner->pins.end(), pin), owner->pins.end());
		m_pinHighlighted.erase(std::remove(m_pinHighlighted.begin(), m_pinHighlighted.end(), pin), m_pinHighlighted.end());
		if (m_pinSelected == pin) m_pinSelected.reset();
		if (currentlyHoveredPin == pin) currentlyHoveredPin.reset();
		if (m_pinHighlightedHovered == pin) m_pinHighlightedHovered.reset();
		m_sizeBucketsDirty = true;
		RefreshNetSearch();
		return true;
	};
	auto restore = [this, pin, owner, ownerIndex, boardIndex, originalOwner, originalNumber, baseNet]() {
		if (!m_boardState.RemovePinDeleted(originalOwner, originalNumber)) return false;
		owner->pins.insert(owner->pins.begin() + std::min(ownerIndex, owner->pins.size()), pin);
		auto &boardPins = m_board->Pins();
		boardPins.insert(boardPins.begin() + std::min(boardIndex, boardPins.size()), pin);
		AssignPinNet(pin, baseNet);
		m_sizeBucketsDirty = true;
		RefreshRevisionPinNets();
		return true;
	};
	if (!erase()) {
		m_undoRedoError = "Could not delete pin " + pin->number + " from " + owner->name + ". You can retry.";
		return false;
	}
	PushCheckedUndo("Delete pin " + originalNumber + " from " + owner->name, restore, erase);
	return true;
}

bool BoardView::DeleteComponent(const std::shared_ptr<Component> &component) {
	if (!m_board || !component || component->is_dummy() || !contains(component, m_board->Components())) return false;
	const auto &name = component->original_name;
	const auto &bodies = m_boardState.userComponents;
	const auto &bgas = m_boardState.userBGAs;
	const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const BoardState::UserComponent &c) { return c.name == name; });
	const auto bga = std::find_if(bgas.begin(), bgas.end(), [&](const BoardState::UserBGA &c) { return c.name == name; });
	const bool isBGA = bga != bgas.end();
	// Split and merged footprints need their original bodies during replay.
	const bool removeUserBody = (body != bodies.end() || isBGA) &&
	    m_boardState.testPadSplits.count(name) == 0 &&
	    std::none_of(m_boardState.componentMerges.begin(), m_boardState.componentMerges.end(),
	                 [&](const std::pair<std::string, std::string> &entry) { return entry.first == name; });

	std::function<bool()> restore;
	if (removeUserBody) {
		auto savedBody = isBGA ? BoardState::UserComponent{} : *body;
		auto savedBGA = isBGA ? *bga : BoardState::UserBGA{};
		std::vector<BoardState::UserComponentPin> pads;
		for (const auto &pin : m_boardState.userComponentPins)
			if (pin.comp_name == name) pads.push_back(pin);
		restore = [this, component, savedBody, savedBGA, pads, isBGA]() mutable {
			if (ComponentNameInUse(component->original_name)) return false;
			auto &revision = isBGA ? savedBGA.revision : savedBody.revision;
			const auto &revisions = m_boardState.revisions;
			if (std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) revision.clear();
			if (isBGA ? !m_boardState.CreateUserBGA(savedBGA, pads) : !m_boardState.CreateUserComponent(savedBody, pads)) return false;
			component->revision = revision;
			InsertFootprint(component);
			return true;
		};
	} else {
		restore = [this, component]() {
			if (!m_boardState.SetComponentDeleted(component->original_name, false)) return false;
			InsertFootprint(component);
			return true;
		};
	}
	auto remove = [this, component, isBGA, removeUserBody]() {
		const auto &name = component->original_name;
		if (removeUserBody ? !m_boardState.RemoveUserComponentWithPins(name, isBGA)
		                   : !m_boardState.SetComponentDeleted(name, true)) return false;
		RemoveFootprint(component);
		return true;
	};
	if (!remove()) {
		m_undoRedoError = "Could not delete " + component->name + ". You can retry.";
		return false;
	}
	PushCheckedUndo("Delete " + component->name, restore, remove);
	return true;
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
		RestoreComponentTransform(detached, offset->second, true);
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
		if (transform.angle != 0.f || transform.mirrored) OrientComponent(source, transform.angle, transform.mirrored, false);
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
		const auto pose = m_boardState.GetFootprintOffset(original);
		if (!DoMergeSingleTerminalComponents(original, absorbed, false)) return false;
		PushCheckedUndo("Split " + component.name,
		    [this, original, absorbed, pose]() { return DoMergeSingleTerminalComponents(original, absorbed, true, pose); },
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
		if (ComponentNameInUse(name)) continue;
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

bool BoardView::DoMergeSingleTerminalComponents(const std::string &survivorName, const std::string &absorbedName, bool merge,
                                                BoardState::ComponentOffset pose) {
	if (!m_board) return false;
	std::shared_ptr<Component> survivor, absorbed;
	for (auto &comp : m_board->Components()) {
		if (comp->original_name == survivorName) survivor = comp;
		if (comp->original_name == absorbedName) absorbed = comp;
	}
	if (merge) {
		if (!survivor || !absorbed || survivor->pins.size() != 1 || absorbed->pins.size() != 1) return false;
		if (!m_boardState.SetComponentMerge(survivorName, absorbedName, pose)) return false;
		auto &snapshots = m_mergedPinSnapshots[survivorName];
		snapshots.clear();
		for (const auto &p : survivor->pins) snapshots.push_back({p, p->position, p->diameter});
		for (const auto &p : absorbed->pins) snapshots.push_back({p, p->position, p->diameter});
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
		pose = m_boardState.GetFootprintOffset(survivorName);
		if (pinIt == survivor->pins.end() || !m_boardState.RemoveComponentMerge(survivorName, absorbedName)) return false;
		auto snapIt = m_mergedPinSnapshots.find(survivorName);
		if (snapIt != m_mergedPinSnapshots.end()) {
			for (const auto &snap : snapIt->second) {
				if (auto sp = snap.pin.lock()) {
					sp->position = snap.position;
					sp->diameter = snap.diameter;
				}
			}
			m_mergedPinSnapshots.erase(snapIt);
		} else if (!pose.IsIdentity()) {
			OrientComponent(survivor, pose.mirrored ? pose.angle : -pose.angle, pose.mirrored);
			MoveComponentBy(survivor, -pose.dx, -pose.dy);
		}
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
	if (merge && !pose.IsIdentity()) {
		BuildComponentOutline(*survivor);
		RestoreComponentTransform(survivor, pose, true);
	}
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
	const auto &entry = kStickyTypes[m_stickyTypeIdx];
	if (!entry.prefix) {
		if (!ChangeComponentState(*comp, "", entry.state))
			m_undoRedoError = "Could not save component status for " + comp->name + ". You can retry.";
		return;
	}
	std::string original = comp->original_name;
	const std::string &name = comp->name;
	std::string oldName = name;
	EComponentType oldType = comp->component_type;
	size_t j = 0;
	while (j < name.size() && !(name[j] >= '0' && name[j] <= '9')) ++j;
	std::string newName = std::string(entry.prefix) + name.substr(j);
	EComponentType newType = ClassifyByRefdes(entry.prefix);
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
