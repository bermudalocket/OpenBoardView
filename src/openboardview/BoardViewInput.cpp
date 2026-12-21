#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "GUI/DPI.h"
#include "GUI/widgets.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#ifdef ENABLE_SDL2
#include <SDL.h>
#endif

void BoardView::Zoom(float osd_x, float osd_y, float zoom) {
	ImVec2 target;
	ImVec2 coord;
	ImGuiIO &io = ImGui::GetIO();

	if (io.KeyCtrl) zoom /= config.zoomModifier;

	target.x = osd_x;
	target.y = osd_y;
	coord    = ScreenToCoord(target.x, target.y);

	// Adjust the scale of the whole view, then get the new coordinates ( as
	// CoordToScreen utilises m_scale )
	const float nextScale = m_scale * powf(2.0f, zoom);
	if (std::isfinite(nextScale)) {
		m_scale = std::max(1e-4f, std::min(1e5f, nextScale));
	}
	ImVec2 dtarget = CoordToScreen(coord.x, coord.y);

	ImVec2 td = ScreenToCoord(target.x - dtarget.x, target.y - dtarget.y, 0);
	m_dx += td.x;
	m_dy += td.y;
	m_needsRedraw = true;
}

void BoardView::Pan(int direction, int amount) {
	ImGuiIO &io = ImGui::GetIO();
#define DIR_UP 1
#define DIR_DOWN 2
#define DIR_LEFT 3
#define DIR_RIGHT 4

	float step = static_cast<float>(amount) / m_scale;

	if (io.KeyCtrl) step /= config.panModifier;

	switch (direction) {
		case DIR_UP: step = -step; /* fall through */
		case DIR_DOWN:
			if ((m_current_side) && (m_rotation % 2)) step = -step;
			switch (m_rotation) {
				case 0: m_dy += step; break;
				case 1: m_dx -= step; break;
				case 2: m_dy -= step; break;
				case 3: m_dx += step; break;
			}
			break;
		case DIR_LEFT: step = -step; /* fall through */
		case DIR_RIGHT:
			if ((m_current_side) && ((m_rotation % 2) == 0)) step = -step;
			switch (m_rotation) {
				case 0: m_dx -= step; break;
				case 1: m_dy -= step; break;
				case 2: m_dx += step; break;
				case 3: m_dy += step; break;
			}
			break;
	}

	m_draggingLastFrame = true;
	m_needsRedraw       = true;
}

void BoardView::ClearComponentMoveSnapState() {
	m_componentMoveGuides.clear();
	m_componentMoveSpacingGuides.clear();
	m_componentMovePadGuides.clear();
}

void BoardView::PrepareComponentPadSnaps() {
	m_componentMoveUnsnappedCenter = m_componentMoving->centerpoint;
	ClearComponentMoveSnapState();
	for (auto &targets : m_componentPadTargets) targets.clear();
	// High-pin-count packages (e.g. FBGAs) align by body edges/center rather than individual interior balls.
	if (m_componentMoving->pins.empty() || m_componentMoving->pins.size() > 32) return;
	const float movingMax = std::max(m_componentMoving->omax.x - m_componentMoving->omin.x,
	                                 m_componentMoving->omax.y - m_componentMoving->omin.y);
	const float tinyPx = DPIF(28.f);
	for (const auto &pin : m_board->Pins()) {
		if (!pin || pin->GetComponent() == m_componentMoving || !BoardElementIsVisible(pin)) continue;
		if (!std::isfinite(pin->position.x) || !std::isfinite(pin->position.y)) continue;
		if (const auto owner = pin->GetComponent()) {
			const float ownerMax = std::max(owner->omax.x - owner->omin.x, owner->omax.y - owner->omin.y);
			if (movingMax > 0.f && ownerMax > 0.f && ownerMax < movingMax * 0.2f && ownerMax * m_scale < tinyPx) continue;
		}
		const ImVec2 position(pin->position.x, pin->position.y);
		if (m_componentMoveAxis != 2) m_componentPadTargets[0].push_back(position);
		if (m_componentMoveAxis != 1) m_componentPadTargets[1].push_back(position);
	}
	std::sort(m_componentPadTargets[0].begin(), m_componentPadTargets[0].end(),
	          [](ImVec2 a, ImVec2 b) { return a.x < b.x; });
	std::sort(m_componentPadTargets[1].begin(), m_componentPadTargets[1].end(),
	          [](ImVec2 a, ImVec2 b) { return a.y < b.y; });
}

bool BoardView::SnapComponentPadsForAxis(ImVec2 &target, int axis, float distance, float maxPadGap,
                                         ImVec2 &guideFrom, ImVec2 &guideTo) {
	if (distance <= 0.f || axis < 0 || axis > 1) return false;
	const auto &targets = m_componentPadTargets[axis];
	if (targets.empty() || m_componentMoving->pins.empty() || m_componentMoving->pins.size() > 32) return false;
	const auto &center = m_componentMoving->centerpoint;
	const ImVec2 delta(target.x - center.x, target.y - center.y);
	const auto along = [axis](ImVec2 point) { return axis == 0 ? point.x : point.y; };
	const auto across = [axis](ImVec2 point) { return axis == 0 ? point.y : point.x; };

	float bestDistance = distance;
	float bestAcross = maxPadGap;
	bool snapped = false;
	for (const auto &pin : m_componentMoving->pins) {
		if (!pin || !BoardElementIsVisible(pin)) continue;
		const ImVec2 predicted(pin->position.x + delta.x, pin->position.y + delta.y);
		const float coordinate = along(predicted);
		if (!std::isfinite(coordinate) || !std::isfinite(across(predicted))) continue;
		auto match = std::lower_bound(targets.begin(), targets.end(), coordinate - bestDistance,
		                              [&](ImVec2 point, float value) { return along(point) < value; });
		for (; match != targets.end() && along(*match) <= coordinate + bestDistance; ++match) {
			const float gap = std::abs(across(*match) - across(predicted));
			const float offset = std::abs(along(*match) - coordinate);
			if (gap > maxPadGap || offset > bestDistance ||
			    (offset == bestDistance && (!snapped || gap >= bestAcross))) continue;
			bestDistance = offset;
			bestAcross = gap;
			snapped = true;
			guideFrom = predicted;
			guideTo = *match;
		}
	}
	if (!snapped) return false;
	if (axis == 0) {
		target.x += guideTo.x - guideFrom.x;
		guideFrom.x = guideTo.x;
	} else {
		target.y += guideTo.y - guideFrom.y;
		guideFrom.y = guideTo.y;
	}
	return true;
}

void BoardView::DragComponentBy(ImVec2 delta) {
	ClearComponentMoveSnapState();
	if (m_componentMoveAxis == 1) {
		m_componentMoveUnsnappedCenter.x += delta.x;
	} else if (m_componentMoveAxis == 2) {
		m_componentMoveUnsnappedCenter.y += delta.y;
	} else {
		m_componentMoveUnsnappedCenter.x += delta.x;
		m_componentMoveUnsnappedCenter.y += delta.y;
	}

	ImVec2 target = m_componentMoveUnsnappedCenter;

	if (!ImGui::GetIO().KeyAlt && m_board && m_componentMoving && ComponentOutlineIsValid(*m_componentMoving)) {
		const float x0 = m_sidebar_width;
		const float y0 = m_menu_height;
		const float x1 = m_sidebar_width + m_board_surface.x;
		const float y1 = m_menu_height + m_board_surface.y;
		const ImVec2 corners[4] = {
		    ScreenToCoord(x0, y0),
		    ScreenToCoord(x1, y0),
		    ScreenToCoord(x1, y1),
		    ScreenToCoord(x0, y1),
		};
		ComponentSnap::Params params;
		params.viewport = {corners[0].x, corners[0].y, corners[0].x, corners[0].y};
		for (int i = 1; i < 4; ++i) {
			params.viewport.minX = std::min(params.viewport.minX, corners[i].x);
			params.viewport.minY = std::min(params.viewport.minY, corners[i].y);
			params.viewport.maxX = std::max(params.viewport.maxX, corners[i].x);
			params.viewport.maxY = std::max(params.viewport.maxY, corners[i].y);
		}
		params.scale = m_scale;
		params.snapPixels = DPIF(8.f);
		params.viewportMarginPx = DPIF(24.f);
		params.tinyNeighborScreenPx = DPIF(28.f);
		params.moveAxis = m_componentMoveAxis;

		const auto makeBox = [](const Component &comp, float dx, float dy, size_t id) {
			return ComponentSnap::Box{
			    comp.omin.x + dx, comp.omin.y + dy,
			    comp.omax.x + dx, comp.omax.y + dy,
			    comp.centerpoint.x + dx, comp.centerpoint.y + dy,
			    id,
			};
		};

		const ImVec2 unsnappedShift(target.x - m_componentMoving->centerpoint.x,
		                            target.y - m_componentMoving->centerpoint.y);
		const ComponentSnap::Box unsnappedBox = makeBox(*m_componentMoving, unsnappedShift.x, unsnappedShift.y, 0);

		std::vector<ComponentSnap::Box> neighborBoxes;
		std::vector<std::shared_ptr<Component>> neighborComps;
		neighborBoxes.reserve(m_board->Components().size());
		neighborComps.reserve(m_board->Components().size());
		for (const auto &neighbor : m_board->Components()) {
			if (!neighbor || neighbor == m_componentMoving || neighbor->is_dummy() ||
			    !BoardElementIsVisible(neighbor) || !ComponentOutlineIsValid(*neighbor)) continue;
			neighborBoxes.push_back(makeBox(*neighbor, 0.f, 0.f, neighborComps.size()));
			neighborComps.push_back(neighbor);
		}

		auto solved = ComponentSnap::SolveBodySnaps(unsnappedBox, neighborBoxes, params);
		target = ImVec2(solved.targetX, solved.targetY);
		std::array<bool, 2> finalSnapped = solved.snapped;

		const float safeScale = std::max(m_scale, 1e-4f);
		const float maxPadGap = std::min(100.f, std::max(30.f, unsnappedBox.MaxDim() * 1.5f));
		const float padTieBias = DPIF(1.5f) / safeScale;
		for (int axis = 0; axis < 2; ++axis) {
			if (m_componentMoveAxis == 1 && axis != 0) continue;
			if (m_componentMoveAxis == 2 && axis != 1) continue;
			const float padLimit = solved.snapped[axis]
			                           ? std::max(0.f, solved.bestDistance[axis] - padTieBias)
			                           : solved.snapDistance;
			if (padLimit <= 0.f) continue;
			ImVec2 padTarget = target;
			if (axis == 0) padTarget.x = m_componentMoveUnsnappedCenter.x;
			else padTarget.y = m_componentMoveUnsnappedCenter.y;
			ImVec2 guideFrom, guideTo;
			if (SnapComponentPadsForAxis(padTarget, axis, padLimit, maxPadGap, guideFrom, guideTo)) {
				if (axis == 0) target.x = padTarget.x;
				else target.y = padTarget.y;
				finalSnapped[axis] = true;
				solved.hasSpacing[axis] = false;
				m_componentMovePadGuides.push_back({guideFrom, guideTo});
			}
		}

		for (int axis = 0; axis < 2; ++axis) {
			if (!solved.hasSpacing[axis]) continue;
			const auto &sg = solved.spacing[axis];
			if (sg.firstId < neighborComps.size() && sg.secondId < neighborComps.size()) {
				m_componentMoveSpacingGuides.push_back({axis, neighborComps[sg.firstId], neighborComps[sg.secondId]});
			}
		}

		const ImVec2 finalShift(target.x - m_componentMoving->centerpoint.x,
		                        target.y - m_componentMoving->centerpoint.y);
		const ComponentSnap::Box snappedBox = makeBox(*m_componentMoving, finalShift.x, finalShift.y, 0);
		m_componentMoveGuides = ComponentSnap::CollectAlignmentGuides(snappedBox, neighborBoxes, params, finalSnapped);
	}

	delta = ImVec2(target.x - m_componentMoving->centerpoint.x, target.y - m_componentMoving->centerpoint.y);
	MoveComponentBy(m_componentMoving, delta.x, delta.y);
	m_componentMoveAccum.x += delta.x;
	m_componentMoveAccum.y += delta.y;
}

/*
 * This HandleInput() function isn't actually a generic input handler
 * it's meant specifically for the board draw surface only.  The inputs
 * for menus is handled within the menu generation itself.
 */
std::shared_ptr<Pin> BoardView::FindPinAt(const ImVec2 &pos) {
	std::shared_ptr<Pin> selection;
	float nearest = FLT_MAX;
	for (const auto &pin : m_board->Pins()) {
		if (pin->board_side != m_current_side && pin->board_side != kBoardSideBoth) continue;
		const auto component = pin->GetComponent();
		if (!component || !ComponentIsPresentInActiveRevision(component.get())) continue;
		const float dx = pin->position.x - pos.x, dy = pin->position.y - pos.y;
		const float distance = dx * dx + dy * dy;
		if (distance >= nearest) continue;

		const float radius = pin->diameter;
		const bool hitOutline = DefaultTestPadOutlineSize(*component) > 0.f &&
		    ComponentOutlineContains(*component, pos);
		if (distance >= radius * radius && !hitOutline) continue;
		selection = pin;
		nearest = distance;
	}
	return selection;
}

bool BoardView::HasActiveBoardMode() const {
	return IsPlacingComponent() || IsPlacingReferenceShape() || m_componentMoveActive ||
	       m_padMoveActive || m_drawingDaughterboardOutline || m_transformingDaughterboardOutline;
}

void BoardView::ClearStickyModes() {
	m_stickyTypeIdx = -1;
	m_stickyAlignPins = false;
	m_stickyDeletePin = false;
	m_stickyQuickResolve = false;
	m_stickySetNet = false;
	m_stickyBoxSelecting = false;
	m_padConnectionStart.reset();
}

void BoardView::HandleInput() {
	if (!m_board || (!m_file)) return;
	if (HandleComponentPlacementInput()) return;

	const ImGuiIO &io = ImGui::GetIO();
	const bool editingText = ImGui::GetInputTextState(ImGui::GetActiveID()) != nullptr;
	if ((m_stickyTypeIdx >= 0 || m_stickyAlignPins || m_stickyDeletePin || m_stickyQuickResolve || m_stickySetNet || m_padConnectionStart || m_padMoveActive) &&
	    !m_componentMoveActive && !editingText &&
	    !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) && keybindings.isPressed("CloseDialog")) {
		if (m_padConnectionStart || m_stickyQuickResolve) m_undoRedoError.clear();
		ClearStickyModes();
		m_padMoveActive = false;
		m_padMoving.reset();
		m_padMoveComp.reset();
		m_needsRedraw = true;
		return;
	}

	const bool stickyEditActive = m_stickyAlignPins || m_stickyTypeIdx >= 0;
	const bool boardHovered = ImGui::IsWindowHovered();
	if (m_stickyBoxSelecting && (!stickyEditActive || (!boardHovered && !ImGui::IsMouseDown(0)))) {
		m_stickyBoxSelecting = false;
		m_needsRedraw = true;
	}

	std::shared_ptr<Component> failedAlignment;
	const auto applyStickyEdit = [&](const std::shared_ptr<Component> &part) {
		if (!m_stickyAlignPins) {
			ApplyStickyType(part);
		} else if (part && part->pins.size() >= 2 && ComponentOutlineIsValid(*part) &&
		           !AlignComponentPins(part)) {
			failedAlignment = part;
		}
	};

	// Clean up in-progress drags if the mouse is released after leaving the board canvas.
	if (!boardHovered) {
		if (!ImGui::IsMouseDown(0)) {
			if (m_annotationDragging >= 0) {
				if (m_annotationDragging < static_cast<int>(m_annotations.annotations.size())) {
					auto &ann = m_annotations.annotations[m_annotationDragging];
					m_annotations.UpdatePosition(ann.id, ann.lx, ann.ly);
				}
				m_annotationDragging = -1;
				m_dragging_token     = 0;
			} else if (m_componentMoveActive && m_componentMoving && m_dragging_token == 3) {
				CommitComponentMove();
			} else if (m_dragging_token == 1 || m_dragging_token == 4 || m_dragging_token == 5) {
				m_dragging_token = 0;
			}
			if (m_stickyBoxSelecting) {
				m_stickyBoxSelecting = false;
				m_draggingLastFrame  = false;
				m_needsRedraw        = true;
			}
		}
		if (!ImGui::IsMouseDown(2)) m_middleDraggingLastFrame = false;
	}

	if (boardHovered) {
		const ImVec2 click = io.MouseClickedPos[0];
		const bool clickedOnBoard = click.x >= m_sidebar_width && click.x < m_sidebar_width + m_board_surface.x &&
		    click.y >= m_menu_height && click.y < m_menu_height + m_board_surface.y;
		if (!editingText && !ImGui::IsWindowFocused()) {
			// Give board shortcuts priority on hover while preserving active text edits and modals.
			ImGui::FocusWindow(nullptr, ImGuiFocusRequestFlags_UnlessBelowModal);
		}

		// While a sticky edit is active, left-drag draws the selection box instead
		// of panning -- so let the middle mouse button pan the view instead.
		if (stickyEditActive && ImGui::IsMouseDragging(2)) {
			ImVec2 delta = ImGui::GetMouseDragDelta(2);
			if ((fabsf(delta.x) < 500) && (fabsf(delta.y) < 500)) {
				ImGui::ResetMouseDragDelta(2);
				ImVec2 td = ScreenToCoord(delta.x, delta.y, 0);
				m_dx += td.x;
				m_dy += td.y;
				m_needsRedraw = true;
			}
			m_middleDraggingLastFrame = true;
		}

		if (m_annotationDragging >= 0) {
			// Annotation label drag (highest priority — beats board pan and component move)
			if (ImGui::IsMouseDragging(0) && m_dragging_token == 4) {
				ImVec2 delta = ImGui::GetMouseDragDelta();
				if (fabsf(delta.x) < 500 && fabsf(delta.y) < 500) {
					ImVec2 bd = ScreenToCoord(delta.x, delta.y, 0);
					m_annotations.annotations[m_annotationDragging].lx += bd.x;
					m_annotations.annotations[m_annotationDragging].ly += bd.y;
					ImGui::ResetMouseDragDelta();
					m_draggingLastFrame = true;
					m_needsRedraw       = true;
				}
			} else if (!ImGui::IsMouseDown(0)) {
				// Mouse released — save position and restore normal state.
				// Must be handled here because the else-if chain below is never
				// reached while m_annotationDragging >= 0.
				if (m_annotationDragging < static_cast<int>(m_annotations.annotations.size())) {
					auto &ann = m_annotations.annotations[m_annotationDragging];
					m_annotations.UpdatePosition(ann.id, ann.lx, ann.ly);
				}
				m_annotationDragging = -1;
				m_dragging_token     = 0;
			}
		} else if (m_componentMoveActive && m_componentMoving) {
			if (keybindings.isPressed("CloseDialog")) {
				MoveComponentBy(m_componentMoving, -m_componentMoveAccum.x, -m_componentMoveAccum.y);
				if (m_componentMoveRotation != 0.f)
					OrientComponent(m_componentMoving, -m_componentMoveRotation, false);
				m_componentMoveAccum    = {0.f, 0.f};
				m_componentMoveRotation = 0.f;
				ClearComponentMoveSnapState();
				m_componentMoveActive   = false;
				m_dragging_token        = 0;
				m_componentMoving.reset();
				m_needsRedraw           = true;
			} else if (ImGui::IsMouseDragging(0)) {
				if (m_dragging_token == 0) {
					PrepareComponentPadSnaps();
					m_dragging_token = 3;
				}
				if (m_dragging_token == 3) {
					ImVec2 delta = ImGui::GetMouseDragDelta();
					if (abs(delta.x) < 500 && abs(delta.y) < 500) {
						ImGui::ResetMouseDragDelta();
						DragComponentBy(ScreenToCoord(delta.x, delta.y, 0));
						m_draggingLastFrame = true;
						m_needsRedraw       = true;
					}
				}
			} else if (m_dragging_token == 3) {
				CommitComponentMove();
			}
		} else if (ImGui::IsMouseDragging(0)) {
			// Claim a drag that starts on one of the selected component's axis handles.
			if (m_stickyTypeIdx < 0 && !m_padConnectionStart && !m_stickyAlignPins && !m_stickyDeletePin && !m_stickyQuickResolve && !m_stickySetNet && m_dragging_token == 0 && m_partHighlighted.size() == 1 && m_partHighlighted[0] &&
			    BoardElementIsVisible(m_partHighlighted[0]) && !ComponentGeometryIssue(*m_partHighlighted[0]) &&
			    clickedOnBoard) {
				auto nearSegment = [](ImVec2 p, ImVec2 a, ImVec2 b) {
					float dx = b.x - a.x, dy = b.y - a.y;
					float len2 = dx * dx + dy * dy;
					float t = len2 > 0.f ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0.f;
					t = std::max(0.f, std::min(1.f, t));
					if (t < 0.2f) return false;
					float ex = a.x + t * dx - p.x, ey = a.y + t * dy - p.y;
					return ex * ex + ey * ey <= 9.f * 9.f;
				};
				std::shared_ptr<Component> selected = m_partHighlighted[0];
				ImVec2 c = CoordToScreen(selected->centerpoint.x, selected->centerpoint.y);
				ImVec2 x = CoordToScreen(selected->centerpoint.x + 45.f / m_scale, selected->centerpoint.y);
				ImVec2 y = CoordToScreen(selected->centerpoint.x, selected->centerpoint.y + 45.f / m_scale);
				ImVec2 click = io.MouseClickedPos[0];
				int axis = nearSegment(click, c, x) ? 1 : (nearSegment(click, c, y) ? 2 : 0);
				if (axis) {
					m_componentMoving = selected;
					m_componentMoveActive = true;
					m_componentMoveAccum = {0.f, 0.f};
					m_componentMoveRotation = 0.f;
					m_componentMoveAxis = axis;
					PrepareComponentPadSnaps();
					m_dragging_token = 3;
				}
			}
			// Claim drag for annotation label if the click started over an annotation box
			if (!m_padConnectionStart && m_dragging_token == 0 && clickedOnBoard && AnnotationIsHovered()) {
				m_annotationDragging = m_annotation_last_hovered;
				m_dragging_token     = 4;
			}
			if (m_dragging_token == 0 && stickyEditActive && clickedOnBoard) {
				m_dragging_token     = 5;
				m_stickyBoxSelecting = true;
				m_stickyBoxStart     = io.MouseClickedPos[0];
			}
			if (m_dragging_token == 0 && clickedOnBoard) m_dragging_token = 1;
			if (m_dragging_token == 1) {
				ImVec2 delta = ImGui::GetMouseDragDelta();
				if ((abs(delta.x) > 500) || (abs(delta.y) > 500)) {
					delta.x = 0;
					delta.y = 0;
				} // If the delta values are crazy just drop them (happens when panning
				// off screen). 500 arbritary chosen
				ImGui::ResetMouseDragDelta();
				ImVec2 td = ScreenToCoord(delta.x, delta.y, 0);
				m_dx += td.x;
				m_dy += td.y;
				m_draggingLastFrame = true;
				m_needsRedraw       = true;
			}
			if (m_stickyBoxSelecting) {
				m_stickyBoxCurrent  = ImGui::GetMousePos();
				m_draggingLastFrame = true;
				m_needsRedraw       = true;
			}
		} else if (m_dragging_token >= 0 && m_dragging_token != 2) {
			m_dragging_token = 0;

			if (m_stickyBoxSelecting) {
				m_stickyBoxSelecting = false;
				if (ImGui::IsMouseReleased(0)) {
					const ImVec2 end = ImGui::GetMousePos();
					ImVec2 b0 = ScreenToCoord(m_stickyBoxStart.x, m_stickyBoxStart.y);
					ImVec2 b1 = ScreenToCoord(end.x, end.y);
					ImVec2 bmin(std::min(b0.x, b1.x), std::min(b0.y, b1.y));
					ImVec2 bmax(std::max(b0.x, b1.x), std::max(b0.y, b1.y));
					for (auto &part : m_board->Components()) {
						if (!BoardElementIsVisible(part)) continue;
						if (part->centerpoint.x >= bmin.x && part->centerpoint.x <= bmax.x &&
						    part->centerpoint.y >= bmin.y && part->centerpoint.y <= bmax.y) {
							applyStickyEdit(part);
						}
					}
				}
				m_draggingLastFrame = false;
				m_needsRedraw       = true;
			} else if (m_lastFileOpenWasInvalid == false) {
				// Context menu
				if (!m_lastFileOpenWasInvalid && m_file && m_board && ImGui::IsMouseClicked(1)) {
					if (m_padConnectionStart) {
						m_padConnectionStart.reset();
						m_undoRedoError.clear();
					} else {
						OpenBoardContextMenu(ImGui::GetMousePos());
					}

					// Flip the board with the middle click (unless it was just used to pan)
				} else if (!m_lastFileOpenWasInvalid && m_file && m_board && ImGui::IsMouseReleased(2)) {
					if (!m_middleDraggingLastFrame) FlipBoard();
					m_middleDraggingLastFrame = false;

					// Else, click to select pin
				} else if (!m_lastFileOpenWasInvalid && m_file && m_board && clickedOnBoard &&
				           ImGui::IsMouseReleased(0) && !m_draggingLastFrame) {
					ImVec2 spos = ImGui::GetMousePos();
					ImVec2 pos  = ScreenToCoord(spos.x, spos.y);

					m_needsRedraw = true;

					// Move user-added pad to clicked location (snapped, clamped to component bounds)
					if (m_padMoveActive && m_padMoving && m_padMoveComp) {
						constexpr float kSnapGrid = 5.0f;
						float nx = roundf(pos.x / kSnapGrid) * kSnapGrid;
						float ny = roundf(pos.y / kSnapGrid) * kSnapGrid;
						nx = std::clamp(nx, m_padMoveComp->omin.x, m_padMoveComp->omax.x);
						ny = std::clamp(ny, m_padMoveComp->omin.y, m_padMoveComp->omax.y);
						std::shared_ptr<Pin> pin = m_padMoving;
						float oldX = pin->position.x, oldY = pin->position.y;
						pin->position.x = nx;
						pin->position.y = ny;
						BoardState::UserComponentPin ucp;
						ucp.comp_name = m_padMoveComp->original_name;
						ucp.number    = pin->original_number;
						ucp.x         = nx;
						ucp.y         = ny;
						ucp.diameter  = pin->diameter;
						m_boardState.AddUserComponentPin(ucp);
						if (oldX != nx || oldY != ny) {
							BoardState::UserComponentPin ucpOld = ucp;
							ucpOld.x = oldX; ucpOld.y = oldY;
							PushUndo("Move pad " + pin->number,
							    [this, pin, ucpOld]() { pin->position.x = ucpOld.x; pin->position.y = ucpOld.y; m_boardState.AddUserComponentPin(ucpOld); m_needsRedraw = true; },
							    [this, pin, ucp]() { pin->position.x = ucp.x; pin->position.y = ucp.y; m_boardState.AddUserComponentPin(ucp); m_needsRedraw = true; });
						}
						m_padMoveActive = false;
						m_padMoving.reset();
						m_padMoveComp.reset();
						m_needsRedraw = true;
						return;
					}

					auto selection = FindPinAt(pos);

					if (m_padConnectionStart) {
						FinishPadConnection(selection);
					} else if (m_stickySetNet) {
						if (selection && selection->GetComponent()) {
							const auto &owner = selection->original_component_name.empty()
							    ? selection->GetComponent()->original_name : selection->original_component_name;
							if (!selection->net || selection->net->original_name != m_stickyNetOriginal) {
								PushPinNetUndo(owner, selection->original_number, m_stickyNetOriginal);
								DoSetPinNet(owner, selection->original_number, m_stickyNetOriginal);
								m_needsRedraw = true;
							}
						}
					} else if (m_stickyDeletePin) {
						if (selection) DeletePin(selection);
					} else if (m_stickyQuickResolve) {
						QuickResolvePadConnections(selection);
					} else if (stickyEditActive) {
						if (selection) {
							applyStickyEdit(selection->GetComponent());
						} else {
							for (auto &part : m_board->Components()) {
								if (!BoardElementIsVisible(part)) continue;
								if (ComponentOutlineContains(*part, pos)) applyStickyEdit(part);
							}
						}
					} else {
						if (selection && io.KeyCtrl && selection->net && !selection->net->original_name.empty()) {
							// Ctrl+click pins on the board to multi-select nets
							if (m_selectedNets.empty() && m_pinSelected && m_pinSelected->net &&
							    !m_pinSelected->net->original_name.empty() &&
							    m_pinSelected->net->original_name != selection->net->original_name) {
								m_selectedNets.push_back(m_pinSelected->net->original_name);
							}
							ToggleSelectedNet(selection->net->original_name, false);
							if (m_selectedNets.size() == 1 && m_selectedNets[0] == selection->net->original_name) {
								m_pinSelected = selection;
							} else {
								m_pinSelected.reset();
							}
							if (auto comp = selection->GetComponent()) {
								comp->visualmode = comp->CVMSelected;
								if (!contains(comp, m_partHighlighted)) m_partHighlighted.push_back(comp);
							}
						} else {
							m_pinSelected = selection;

							if (m_pinSelected) {
								if (!io.KeyCtrl) {
									for (auto p : m_board->Components()) {
										p->visualmode = p->CVMNormal;
									}
									m_partHighlighted.resize(0);
									m_pinHighlighted.resize(0);
									m_selectedNets.clear();
								}
								m_pinSelected->GetComponent()->visualmode = m_pinSelected->GetComponent()->CVMSelected;
								if (!contains(m_pinSelected->GetComponent(), m_partHighlighted))
									m_partHighlighted.push_back(m_pinSelected->GetComponent());
							}

							if (m_pinSelected == nullptr) {
								bool any_hits = false;

								for (auto &part : m_board->Components()) {
									if (!BoardElementIsVisible(part)) continue;
									if (ComponentOutlineContains(*part, pos)) {
										any_hits = true;

										bool partInList = contains(part, m_partHighlighted);

										/*
										 * If the CTRL key isn't held down, then we have to
										 * flush any existing highlighted parts
										 */
										if (io.KeyCtrl) {
											if (!partInList) {
												m_partHighlighted.push_back(part);
												part->visualmode = part->CVMSelected;
												m_componentInfo = {};
											} else {
												remove(part, m_partHighlighted);
												part->visualmode = part->CVMNormal;
											}

										} else {
											for (auto p : m_board->Components()) {
												p->visualmode = p->CVMNormal;
											}
											m_partHighlighted.resize(0);
											m_pinHighlighted.resize(0);
											m_selectedNets.clear();
											m_partHighlighted.push_back(part);
											part->visualmode = part->CVMSelected;
										}
									} // if hit
								}     // for each part on the board

								/*
								 * If we aren't holding down CTRL and we click to a
								 * non pin, non part area, then we clear everything
								 */
								if ((!any_hits) && (!io.KeyCtrl)) {
									for (auto &part : m_board->Components()) {
										part->visualmode = part->CVMNormal;
									}
									m_partHighlighted.clear();
									m_pinHighlighted.clear();
									m_selectedNets.clear();
								}

							} // if a pin wasn't selected
						}
					}

				}

				m_draggingLastFrame = false;
			}

			// Zoom:
			float mwheel = io.MouseWheel;
			if (mwheel != 0.0f) {
				mwheel *= config.zoomFactor;

				Zoom(io.MousePos.x, io.MousePos.y, mwheel);
			}
		}
	}

	if (failedAlignment)
		m_undoRedoError = "Could not save pin alignment for " + failedAlignment->name + ". You can retry.";

	if ((!io.WantCaptureKeyboard)) {
		const bool canUndoRedo = m_validBoard && !m_transformingDaughterboardOutline &&
		                         !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
		// Check Redo before Undo so Ctrl+Shift+Z does not match Ctrl+Z first.
		if (canUndoRedo && keybindings.isPressed("Redo")) {
			Redo();
		} else if (canUndoRedo && keybindings.isPressed("Undo")) {
			Undo();
		} else if (keybindings.isPressed("Mirror")) {
			Mirror();
			CenterView();
			m_needsRedraw = true;

		} else if (keybindings.isPressed("RotateCW")) {
			// Rotate board: R and period rotate clockwise; comma rotates
			// counter-clockwise
			Rotate(1);

		} else if (keybindings.isPressed("RotateCCW")) {
			Rotate(-1);

		} else if (keybindings.isPressed("ZoomIn")) {
			const ImVec2 center = BoardViewportCenter();
			Zoom(center.x, center.y, config.zoomFactor);

		} else if (keybindings.isPressed("ZoomOut")) {
			const ImVec2 center = BoardViewportCenter();
			Zoom(center.x, center.y, -config.zoomFactor);

		} else if (keybindings.isPressed("PanDown")) {
			Pan(DIR_DOWN, DPI(config.panFactor));

		} else if (keybindings.isPressed("PanUp")) {
			Pan(DIR_UP, DPI(config.panFactor));

		} else if (keybindings.isPressed("PanLeft")) {
			Pan(DIR_LEFT, DPI(config.panFactor));

		} else if (keybindings.isPressed("PanRight")) {
			Pan(DIR_RIGHT, DPI(config.panFactor));

		} else if (keybindings.isPressed("Center")) {
			// Center and reset zoom
			CenterView();

		} else if (keybindings.isPressed("Quit")) {
			// quit OFBV
			m_wantsQuit = true;

		} else if (keybindings.isPressed("InfoPanel")) {
			config.showInfoPanel = !config.showInfoPanel;
			obvconfig.WriteBool("showInfoPanel", config.showInfoPanel ? true : false);

		} else if (keybindings.isPressed("Flip")) {
			// Flip board
			FlipBoard();

		} else if (keybindings.isPressed("TogglePins")) {
			config.showPins ^= 1;
			m_needsRedraw = true;

		} else if (keybindings.isPressed("Search")) {
			if (m_validBoard) {
				m_showSearch  = true;
				m_needsRedraw = true;
			}

		} else if (keybindings.isPressed("Clear")) {
			ClearAllHighlights();

		} else {
			/*
			 * Do what ever is required for unhandled key presses.
			 */
		}
	}
}

/* END UPDATE REGION */
