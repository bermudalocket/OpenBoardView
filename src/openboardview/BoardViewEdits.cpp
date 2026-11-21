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
	if (!m_boardState.activeRevision.empty()) {
		int state = m_boardState.GetRevisionComponentState(m_boardState.activeRevision, original);
		if (state == BoardState::kRevisionPopulated) return false;
		if (state == BoardState::kRevisionEmpty) return true;
	}
	return m_boardState.componentEmpty.count(original) > 0;
}

bool BoardView::ComponentIsPresentInActiveRevision(const Component *component) const {
	if (!component || m_boardState.activeRevision.empty()) return true;
	if (!component->revision.empty() && component->revision != m_boardState.activeRevision) return false;
	return m_boardState.GetRevisionComponentState(m_boardState.activeRevision, component->original_name) !=
	       BoardState::kRevisionAbsent;
}

namespace {
	struct StickyTypeEntry { const char *label; const char *prefix; };
	constexpr StickyTypeEntry kStickyTypes[] = {
		{"R", "R"}, {"C", "C"}, {"L", "L"}, {"D", "D"}, {"IC", "U"},
		{"Q", "Q"}, {"Y", "Y"}, {"FL", "FL"}, {"TP", "TP"}, {"DNP", nullptr},
	};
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

void BoardView::ResizeComponentTo(std::shared_ptr<Component> comp, float target_w, float target_h) {
	if (!comp || target_w <= 0.f || target_h <= 0.f) return;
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
	if (axis_len < 0.01f) return;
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
	if (cur_w < 0.01f || cur_h < 0.01f) return;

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
	// Pin diameters are radii in board coordinates. Scale circular pads with
	// the tighter axis so a non-uniform resize cannot leave them oversized.
	float pad_scale = std::min(sx, sy);
	for (auto &pin : comp->pins) pin->diameter *= pad_scale;
	if (comp->pins.size() == 2 &&
	    (comp->component_type == kComponentTypeResistor || comp->component_type == kComponentTypeCapacitor ||
	     comp->component_type == kComponentTypeInductor)) {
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
}

void BoardView::DoRenamePin(const std::string &comp_original, const std::string &pin_original, const std::string &alias) {
	if (!m_board) return;
	for (auto &pin : m_board->Pins()) {
		if (!pin->component) continue;
		if (pin->component->original_name == comp_original && pin->original_number == pin_original) {
			std::string effective = (alias.empty() || alias == pin_original) ? pin_original : alias;
			if (pin->name == pin->number) pin->name = effective;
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

	// Create the net on the fly
	auto target_net            = std::make_shared<Net>();
	target_net->name           = net_original_name;
	target_net->original_name  = net_original_name;
	target_net->board_side     = kBoardSideBoth;
	ClassifyNetPowerGround(*target_net);
	m_board->Nets().push_back(target_net);
	return target_net;
}

void BoardView::DoSetPinNet(const std::string &comp_original, const std::string &pin_original, const std::string &net_original_name) {
	if (!m_board) return;

	std::shared_ptr<Net> target_net = FindOrCreateNetByOriginalName(net_original_name);

	for (auto &pin : m_board->Pins()) {
		if (!pin->component || pin->component->original_name != comp_original) continue;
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
		if (!pin->component || pin->component->original_name != comp_original) continue;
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
			    if (!pin->component || pin->component->original_name != comp_original) continue;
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
	std::shared_ptr<Component> comp = m_componentMoving;
	std::string original = comp->original_name;
	auto it    = m_boardState.componentOffsets.find(original);
	float edx  = (it != m_boardState.componentOffsets.end()) ? it->second.dx    : 0.f;
	float edy  = (it != m_boardState.componentOffsets.end()) ? it->second.dy    : 0.f;
	float eang = (it != m_boardState.componentOffsets.end()) ? it->second.angle : 0.f;
	ImVec2 accum = m_componentMoveAccum;
	float rotAccum = m_componentMoveRotation;
	m_boardState.SetComponentOffset(original,
	    edx + accum.x, edy + accum.y,
	    eang + rotAccum);
	if (accum.x != 0.f || accum.y != 0.f || rotAccum != 0.f) {
		PushUndo("Move " + comp->name,
		    [this, comp, original, accum, rotAccum]() {
			    MoveComponentBy(comp, -accum.x, -accum.y);
			    if (rotAccum != 0.f) RotateComponentBy(comp, -rotAccum);
			    auto it2 = m_boardState.componentOffsets.find(original);
			    BoardState::ComponentOffset cur = (it2 != m_boardState.componentOffsets.end()) ? it2->second : BoardState::ComponentOffset{};
			    m_boardState.SetComponentOffset(original, cur.dx - accum.x, cur.dy - accum.y, cur.angle - rotAccum);
			    m_needsRedraw = true;
		    },
		    [this, comp, original, accum, rotAccum]() {
			    MoveComponentBy(comp, accum.x, accum.y);
			    if (rotAccum != 0.f) RotateComponentBy(comp, rotAccum);
			    auto it2 = m_boardState.componentOffsets.find(original);
			    BoardState::ComponentOffset cur = (it2 != m_boardState.componentOffsets.end()) ? it2->second : BoardState::ComponentOffset{};
			    m_boardState.SetComponentOffset(original, cur.dx + accum.x, cur.dy + accum.y, cur.angle + rotAccum);
			    m_needsRedraw = true;
		    });
	}
	m_componentMoveAccum    = {0.f, 0.f};
	m_componentMoveRotation = 0.f;
	m_componentMoveAxis     = 0;
	m_componentMoveSnapTarget.reset();
	m_componentMoveNeighbors.clear();
	m_componentMoveSpacingCandidates.clear();
	m_componentMoveSpacingSnap = false;
	m_componentMoveSpacingFirst.reset();
	m_componentMoveSpacingSecond.reset();
	m_componentMoveActive   = false;
	m_dragging_token        = 0;
	m_draggingLastFrame     = false;
	m_componentMoving.reset();
	m_needsRedraw           = true;
}

void BoardView::DoRotateComponent(std::shared_ptr<Component> comp, float angle_deg) {
	if (!m_board || !comp) return;
	RotateComponentBy(comp, angle_deg);
	auto it       = m_boardState.componentOffsets.find(comp->original_name);
	float ex_dx   = (it != m_boardState.componentOffsets.end()) ? it->second.dx    : 0.f;
	float ex_dy   = (it != m_boardState.componentOffsets.end()) ? it->second.dy    : 0.f;
	float ex_ang  = (it != m_boardState.componentOffsets.end()) ? it->second.angle : 0.f;
	m_boardState.SetComponentOffset(comp->original_name, ex_dx, ex_dy, ex_ang + angle_deg);
	m_needsRedraw = true;
}

void BoardView::PushUndo(const std::string &label, std::function<void()> undo, std::function<void()> redo) {
	if (m_undoRedoInProgress) return;
	m_undoStack.push_back({label, std::move(undo), std::move(redo)});
	if (m_undoStack.size() > kUndoStackCap) m_undoStack.pop_front();
	m_redoStack.clear();
}

void BoardView::Undo() {
	if (m_undoStack.empty()) return;
	UndoAction action = std::move(m_undoStack.back());
	m_undoStack.pop_back();
	m_undoRedoInProgress = true;
	action.undo();
	m_undoRedoInProgress = false;
	m_redoStack.push_back(std::move(action));
	m_needsRedraw = true;
}

void BoardView::Redo() {
	if (m_redoStack.empty()) return;
	UndoAction action = std::move(m_redoStack.back());
	m_redoStack.pop_back();
	m_undoRedoInProgress = true;
	action.redo();
	m_undoRedoInProgress = false;
	m_undoStack.push_back(std::move(action));
	m_needsRedraw = true;
}

void BoardView::ApplyRenames() {
	if (!m_board) return;
	for (auto &net : m_board->Nets()) {
		auto it = m_boardState.netRenames.find(net->original_name);
		if (it != m_boardState.netRenames.end()) {
			net->name = it->second;
			ClassifyNetPowerGround(*net); // reclassify against the persisted alias, not the raw board name
		}
	}
	// A persisted rename can make two originally-distinct nets share a display name (same as
	// the live-rename case in DoRenameNet); merge any such group here too, so ratsnest -- which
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
			for (auto &p : (*it)->pins) {
				p->net = survivor.get();
				survivor->pins.push_back(p);
			}
			it = nets.erase(it);
		}
	}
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
		if (!pin->component || pin->original_number.empty()) continue;
		std::string key = pin->component->original_name + ":" + pin->original_number;
		auto it = m_boardState.pinRenames.find(key);
		if (it != m_boardState.pinRenames.end()) {
			if (pin->name == pin->original_number) pin->name = it->second;
			pin->number = it->second;
		}
	}
	for (auto &comp : m_board->Components()) {
		auto it = m_boardState.componentOffsets.find(comp->original_name);
		if (it != m_boardState.componentOffsets.end()) {
			MoveComponentBy(comp, it->second.dx, it->second.dy);
			if (it->second.angle != 0.f) RotateComponentBy(comp, it->second.angle);
		}
	}
	// Apply pin net overrides (must come after BGAs are reconstituted)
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
				auto pin             = std::make_shared<Pin>();
				pin->type            = Pin::kPinTypeComponent;
				pin->number          = ucp.number;
				pin->original_number = ucp.number;
				pin->name            = ucp.number;
				pin->position.x      = ucp.x;
				pin->position.y      = ucp.y;
				pin->diameter        = ucp.diameter;
				pin->net             = nullptr;
				pin->component       = comp;
				comp->pins.push_back(pin);
				m_board->Pins().push_back(pin);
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

	for (auto &pin : m_board->Pins()) {
		if (!pin->component || pin->original_number.empty()) continue;
		std::string key = pin->component->original_name + ":" + pin->original_number;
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
			if (!pin->component || pin->original_number.empty()) continue;
			std::string key = pin->component->original_name + ":" + pin->original_number;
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
			    if (!pin->component || pin->original_number.empty()) return false;
			    std::string key = pin->component->original_name + ":" + pin->original_number;
			    if (!m_boardState.pinDeleted.count(key)) return false;
			    if (pin->net) {
				    auto &npins = pin->net->pins;
				    npins.erase(std::remove(npins.begin(), npins.end(), pin), npins.end());
			    }
			    auto &cpins = pin->component->pins;
			    cpins.erase(std::remove(cpins.begin(), cpins.end(), pin), cpins.end());
			    return true;
		    }), boardPins.end());
	}

	searcher.setNets(m_board->Nets());
	searcher.setParts(m_board->Components());
	std::vector<std::string> netnames;
	for (auto &n : m_board->Nets()) netnames.push_back(n->name);
	scnets.setDictionary(netnames);
	std::vector<std::string> partnames;
	for (auto &p : m_board->Components()) partnames.push_back(p->name);
	scparts.setDictionary(partnames);
}

void BoardView::SaveViewState() {
	if (!m_board || !m_validBoard) return;

	std::unordered_set<std::string> selected;
	for (auto &c : m_partHighlighted) selected.insert(c->original_name);

	std::string pinKey;
	if (m_pinSelected && m_pinSelected->component && !m_pinSelected->original_number.empty())
		pinKey = m_pinSelected->component->original_name + ":" + m_pinSelected->original_number;

	m_boardState.SetViewState(m_scale, m_dx, m_dy, m_rotation);
	m_boardState.SetSelection(selected, pinKey);
}

void BoardView::RestoreViewState() {
	if (!m_board) return;

	if (m_boardState.viewState.valid) {
		m_scale    = m_boardState.viewState.scale;
		m_dx       = m_boardState.viewState.dx;
		m_dy       = m_boardState.viewState.dy;
		m_rotation = m_boardState.viewState.rotation & 3;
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
			if (!pin->component || pin->original_number.empty()) continue;
			if (pin->component->original_name + ":" + pin->original_number == m_boardState.selectedPin) {
				m_pinSelected = pin;
				break;
			}
		}
	}
	m_needsRedraw = true;
}

BoardView::NetMergeSnapshot BoardView::DoRenameNet(const std::string &original, const std::string &alias) {
	NetMergeSnapshot absorbed;
	if (!m_board) return absorbed;
	std::shared_ptr<Net> net;
	for (auto &n : m_board->Nets()) {
		if (n->original_name == original) { net = n; break; }
	}
	if (!net) return absorbed;

	net->name = (alias.empty() || alias == original) ? original : alias;
	ClassifyNetPowerGround(*net); // renamed nets (e.g. "1V8") must reclassify, not keep the original name's flags
	if (alias.empty() || alias == original) {
		m_boardState.RemoveNetRename(original);
	} else {
		m_boardState.SetNetRename(original, alias);
	}

	// Ratsnest and pin-highlighting group pins strictly by Net* pointer (see p->net ==
	// m_pinSelected->net elsewhere), not by display name. If this rename makes another,
	// still-distinct net share our new name, absorb its pins into ours -- otherwise the two
	// would look merged in the UI but never trace as connected. Snapshot what's absorbed
	// (identity + its own pins list, captured before we touch it) so UndoRenameNet can split
	// it back out untouched.
	auto &nets = m_board->Nets();
	for (auto it = nets.begin(); it != nets.end(); ) {
		if (*it == net || (*it)->name != net->name) { ++it; continue; }
		for (auto &p : (*it)->pins) {
			p->net = net.get();
			net->pins.push_back(p);
		}
		absorbed.push_back(*it);
		it = nets.erase(it);
	}

	searcher.setNets(m_board->Nets());
	std::vector<std::string> netnames;
	for (auto &n : m_board->Nets()) netnames.push_back(n->name);
	scnets.setDictionary(netnames);
	return absorbed;
}

void BoardView::UndoRenameNet(const std::string &original, const std::string &priorAlias, const NetMergeSnapshot &absorbed) {
	DoRenameNet(original, priorAlias);
	if (absorbed.empty() || !m_board) return;

	std::shared_ptr<Net> survivor;
	for (auto &n : m_board->Nets()) {
		if (n->original_name == original) { survivor = n; break; }
	}
	if (!survivor) return;

	for (auto &restored : absorbed) {
		for (auto &p : restored->pins) {
			p->net = restored.get();
			survivor->pins.erase(std::remove(survivor->pins.begin(), survivor->pins.end(), p), survivor->pins.end());
		}
		m_board->Nets().push_back(restored);
	}

	searcher.setNets(m_board->Nets());
	std::vector<std::string> netnames;
	for (auto &n : m_board->Nets()) netnames.push_back(n->name);
	scnets.setDictionary(netnames);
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
	searcher.setParts(m_board->Components());
	std::vector<std::string> partnames;
	for (auto &p : m_board->Components()) partnames.push_back(p->name);
	scparts.setDictionary(partnames);
}

void BoardView::DoSetComponentType(const std::string &original, EComponentType type) {
	if (!m_board) return;
	for (auto &comp : m_board->Components()) {
		if (comp->original_name == original) {
			comp->component_type = type;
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
		bool wasEmpty = m_boardState.componentEmpty.count(original) > 0;
		if (wasEmpty) return; // already empty -- nothing to undo
		m_boardState.SetComponentEmpty(original);
		PushUndo("Mark empty: " + comp->name,
		    [this, original]() { m_boardState.RemoveComponentEmpty(original); },
		    [this, original]() { m_boardState.SetComponentEmpty(original); });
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
