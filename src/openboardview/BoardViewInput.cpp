#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "GUI/DPI.h"
#include "GUI/widgets.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

#include <algorithm>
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
	m_scale        = m_scale * powf(2.0f, zoom);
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

	amount = amount / m_scale;

	if (io.KeyCtrl) amount /= config.panModifier;

	switch (direction) {
		case DIR_UP: amount = -amount; /* fall through */
		case DIR_DOWN:
			if ((m_current_side) && (m_rotation % 2)) amount = -amount;
			switch (m_rotation) {
				case 0: m_dy += amount; break;
				case 1: m_dx -= amount; break;
				case 2: m_dy -= amount; break;
				case 3: m_dx += amount; break;
			}
			break;
		case DIR_LEFT: amount = -amount; /* fall through */
		case DIR_RIGHT:
			if ((m_current_side) && ((m_rotation % 2) == 0)) amount = -amount;
			switch (m_rotation) {
				case 0: m_dx -= amount; break;
				case 1: m_dy -= amount; break;
				case 2: m_dx += amount; break;
				case 3: m_dy += amount; break;
			}
			break;
	}

	m_draggingLastFrame = true;
	m_needsRedraw       = true;
}

/*
 * This HandleInput() function isn't actually a generic input handler
 * it's meant specifically for the board draw surface only.  The inputs
 * for menus is handled within the menu generation itself.
 */
void BoardView::HandleInput() {
	if (!m_board || (!m_file)) return;

	const ImGuiIO &io = ImGui::GetIO();

	if (ImGui::IsWindowHovered()) {
		if (!ImGui::IsWindowFocused()) {
			// Set focus on boardview area hover to apply our key bindings instead of the currently active ImGui's keyboard navigation
			// Using imgui_internal's FocusWindow with UnlessBelowModal instead of SetWindowFocus
			// Otherwise PopupModal get closed right after opening when boardview area is hovered
			// https://github.com/ocornut/imgui/issues/3595
			// Warning: wouldn't work with regular Popup but we use only PopupModal
			ImGui::FocusWindow(nullptr, ImGuiFocusRequestFlags_UnlessBelowModal);
		}

		// While sticky set-type is active, left-drag draws the type-select box instead
		// of panning -- so let the middle mouse button pan the view instead.
		if (m_stickyTypeIdx >= 0 && ImGui::IsMouseDragging(2)) {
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
				auto &ann = m_annotations.annotations[m_annotationDragging];
				m_annotations.UpdatePosition(ann.id, ann.lx, ann.ly);
				m_annotationDragging = -1;
				m_dragging_token     = 0;
			}
		} else if (m_componentMoveActive && m_componentMoving) {
			if (keybindings.isPressed("CloseDialog")) {
				MoveComponentBy(m_componentMoving, -m_componentMoveAccum.x, -m_componentMoveAccum.y);
				if (m_componentMoveRotation != 0.f)
					RotateComponentBy(m_componentMoving, -m_componentMoveRotation);
				m_componentMoveAccum    = {0.f, 0.f};
				m_componentMoveRotation = 0.f;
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
				m_componentMoving.reset();
				m_needsRedraw           = true;
			} else if (ImGui::IsMouseDragging(0)) {
				if (m_dragging_token == 0) m_dragging_token = 3;
				if (m_dragging_token == 3) {
					ImVec2 delta = ImGui::GetMouseDragDelta();
					if (abs(delta.x) < 500 && abs(delta.y) < 500) {
						ImGui::ResetMouseDragDelta();
						ImVec2 bd = ScreenToCoord(delta.x, delta.y, 0);
						if (m_componentMoveAxis == 1) bd.y = 0.f;
						else if (m_componentMoveAxis == 2) bd.x = 0.f;
						MoveComponentBy(m_componentMoving, bd.x, bd.y);
						m_componentMoveSnapTarget.reset();
						m_componentMoveSpacingSnap = false;
						m_componentMoveEdgeSnap = false;
						if (m_componentMoveAxis != 0) {
							const float snapDistance = 8.f / m_scale;
							float bestDistance = snapDistance;
							for (const auto &neighbor : m_componentMoveNeighbors) {
								float target = (m_componentMoveAxis == 1) ? neighbor.x : neighbor.y;
								float current = (m_componentMoveAxis == 1) ? m_componentMoving->centerpoint.x : m_componentMoving->centerpoint.y;
								float distance = fabsf(target - current);
								if (distance < bestDistance) {
									bestDistance = distance;
									m_componentMoveSnapTarget = neighbor.component;
									m_componentMoveSnapValue = target;
									m_componentMoveEdgeSnap = false;
								}
							}
							for (const auto &candidate : m_componentMoveEdgeSnaps) {
								float current = (m_componentMoveAxis == 1) ? m_componentMoving->centerpoint.x : m_componentMoving->centerpoint.y;
								float distance = fabsf(candidate.targetValue - current);
								if (distance < bestDistance) {
									bestDistance = distance;
									m_componentMoveSnapTarget = candidate.component;
									m_componentMoveSnapValue = candidate.targetValue;
									m_componentMoveSnapGuideValue = candidate.guideValue;
									m_componentMoveEdgeSnap = true;
								}
							}
							for (const auto &candidate : m_componentMoveSpacingCandidates) {
								float current = (m_componentMoveAxis == 1) ? m_componentMoving->centerpoint.x : m_componentMoving->centerpoint.y;
								float distance = fabsf(candidate.targetValue - current);
								if (distance < bestDistance) {
									bestDistance = distance;
									m_componentMoveSnapTarget.reset();
									m_componentMoveEdgeSnap = false;
									m_componentMoveSnapValue = candidate.targetValue;
									m_componentMoveSpacingSnap = true;
									m_componentMoveSpacingFirst = candidate.first;
									m_componentMoveSpacingSecond = candidate.second;
								}
							}
							if (m_componentMoveSnapTarget) {
								float correction = m_componentMoveSnapValue -
								    ((m_componentMoveAxis == 1) ? m_componentMoving->centerpoint.x : m_componentMoving->centerpoint.y);
								if (m_componentMoveAxis == 1) bd.x += correction;
								else bd.y += correction;
								MoveComponentBy(m_componentMoving,
								    m_componentMoveAxis == 1 ? correction : 0.f,
								    m_componentMoveAxis == 2 ? correction : 0.f);
							} else if (m_componentMoveSpacingSnap) {
								float correction = m_componentMoveSnapValue -
								    ((m_componentMoveAxis == 1) ? m_componentMoving->centerpoint.x : m_componentMoving->centerpoint.y);
								if (m_componentMoveAxis == 1) bd.x += correction;
								else bd.y += correction;
								MoveComponentBy(m_componentMoving,
								    m_componentMoveAxis == 1 ? correction : 0.f,
								    m_componentMoveAxis == 2 ? correction : 0.f);
							}
						}
						m_componentMoveAccum.x += bd.x;
						m_componentMoveAccum.y += bd.y;
						m_draggingLastFrame = true;
						m_needsRedraw       = true;
					}
				}
			} else if (m_dragging_token == 3) {
				CommitComponentMove();
			}
		} else if (ImGui::IsMouseDragging(0)) {
			// Claim a drag that starts on one of the selected component's axis handles.
			if (m_dragging_token == 0 && m_partHighlighted.size() == 1 && m_partHighlighted[0] &&
			    io.MouseClickedPos[0].x < m_board_surface.x) {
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
					m_componentMoveNeighbors.clear();
					m_componentMoveEdgeSnaps.clear();
					m_componentMoveSpacingCandidates.clear();
					m_componentMoveSnapTarget.reset();
					m_componentMoveEdgeSnap = false;
					m_componentMoveSpacingSnap = false;
					m_componentMoveSpacingFirst.reset();
					m_componentMoveSpacingSecond.reset();
					for (const auto &neighbor : m_board->Components()) {
						if (neighbor == selected || !BoardElementIsVisible(neighbor)) continue;
						float ownHalf = (axis == 1) ? (selected->omax.y - selected->omin.y) * 0.5f
						                           : (selected->omax.x - selected->omin.x) * 0.5f;
						float neighborHalf = (axis == 1) ? (neighbor->omax.y - neighbor->omin.y) * 0.5f
						                                : (neighbor->omax.x - neighbor->omin.x) * 0.5f;
						float ownPerpendicular = (axis == 1) ? selected->centerpoint.y : selected->centerpoint.x;
						float neighborPerpendicular = (axis == 1) ? neighbor->centerpoint.y : neighbor->centerpoint.x;
						if (fabsf(neighborPerpendicular - ownPerpendicular) <= ownHalf + neighborHalf + 100.f) {
							m_componentMoveNeighbors.push_back({neighbor, neighbor->centerpoint.x, neighbor->centerpoint.y});
							const float ownLow = (axis == 1) ? selected->omin.x : selected->omin.y;
							const float ownHigh = (axis == 1) ? selected->omax.x : selected->omax.y;
							const float neighborLow = (axis == 1) ? neighbor->omin.x : neighbor->omin.y;
							const float neighborHigh = (axis == 1) ? neighbor->omax.x : neighbor->omax.y;
							const float ownCenter = (axis == 1) ? selected->centerpoint.x : selected->centerpoint.y;
							m_componentMoveEdgeSnaps.push_back({neighbor, ownCenter + neighborLow - ownLow, neighborLow});
							m_componentMoveEdgeSnaps.push_back({neighbor, ownCenter + neighborHigh - ownHigh, neighborHigh});
						}
					}
					std::sort(m_componentMoveNeighbors.begin(), m_componentMoveNeighbors.end(), [axis](const ComponentMoveNeighbor &a, const ComponentMoveNeighbor &b) {
						return (axis == 1) ? a.x < b.x : a.y < b.y;
					});
					for (size_t i = 0; i + 1 < m_componentMoveNeighbors.size(); ++i) {
						const auto &first = m_componentMoveNeighbors[i];
						const auto &second = m_componentMoveNeighbors[i + 1];
							float firstValue = (axis == 1) ? first.x : first.y;
							float secondValue = (axis == 1) ? second.x : second.y;
							if (fabsf(firstValue - secondValue) < 1.f) continue;
							float firstPerp = (axis == 1) ? first.y : first.x;
							float secondPerp = (axis == 1) ? second.y : second.x;
							float firstHalf = (axis == 1) ? (first.component->omax.y - first.component->omin.y) * 0.5f
							                            : (first.component->omax.x - first.component->omin.x) * 0.5f;
							float secondHalf = (axis == 1) ? (second.component->omax.y - second.component->omin.y) * 0.5f
							                             : (second.component->omax.x - second.component->omin.x) * 0.5f;
							if (fabsf(firstPerp - secondPerp) > firstHalf + secondHalf + 100.f) continue;
							const float axisHalfFirst = (axis == 1)
							                               ? (first.component->omax.x - first.component->omin.x) * 0.5f
							                               : (first.component->omax.y - first.component->omin.y) * 0.5f;
							const float axisHalfSecond = (axis == 1)
							                                ? (second.component->omax.x - second.component->omin.x) * 0.5f
							                                : (second.component->omax.y - second.component->omin.y) * 0.5f;
							const float movingHalf = (axis == 1)
							                            ? (selected->omax.x - selected->omin.x) * 0.5f
							                            : (selected->omax.y - selected->omin.y) * 0.5f;
							const float between = (firstValue + secondValue + axisHalfFirst - axisHalfSecond) * 0.5f;
							const float before = 2.f * firstValue - secondValue + axisHalfSecond - movingHalf;
							const float after = 2.f * secondValue - firstValue - axisHalfFirst + movingHalf;
							m_componentMoveSpacingCandidates.push_back({first.component, second.component, firstValue, secondValue, between});
							m_componentMoveSpacingCandidates.push_back({first.component, second.component, firstValue, secondValue, before});
							m_componentMoveSpacingCandidates.push_back({first.component, second.component, firstValue, secondValue, after});
					}
					m_dragging_token = 3;
				}
			}
			// Claim drag for annotation label if the click started over an annotation box
			if (m_dragging_token == 0 && AnnotationIsHovered()) {
				m_annotationDragging = m_annotation_last_hovered;
				m_dragging_token     = 4;
			}
			// While sticky set-type is active, a drag on the board draws a rectangular
			// select box instead of panning -- everything inside it gets the sticky type.
			if ((m_dragging_token == 0) && (m_stickyTypeIdx >= 0) && (io.MouseClickedPos[0].x < m_board_surface.x)) {
				m_dragging_token     = 5;
				m_stickyBoxSelecting = true;
				m_stickyBoxStart     = io.MouseClickedPos[0];
			}
			if ((m_dragging_token == 0) && (io.MouseClickedPos[0].x < m_board_surface.x)) m_dragging_token = 1; // own it.
			if (m_dragging_token == 1) {
				//		   if ((io.MouseClickedPos[0].x < m_info_surface.x)) {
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
			if (m_dragging_token == 5) {
				m_stickyBoxCurrent  = ImGui::GetMousePos();
				m_draggingLastFrame = true;
				m_needsRedraw       = true;
			}
		} else if (m_dragging_token >= 0) {
			m_dragging_token = 0;

			if (m_stickyBoxSelecting) {
				m_stickyBoxSelecting = false;
				if (m_file && m_board) {
					ImVec2 smin(std::min(m_stickyBoxStart.x, m_stickyBoxCurrent.x), std::min(m_stickyBoxStart.y, m_stickyBoxCurrent.y));
					ImVec2 smax(std::max(m_stickyBoxStart.x, m_stickyBoxCurrent.x), std::max(m_stickyBoxStart.y, m_stickyBoxCurrent.y));
					ImVec2 b0 = ScreenToCoord(smin.x, smin.y);
					ImVec2 b1 = ScreenToCoord(smax.x, smax.y);
					ImVec2 bmin(std::min(b0.x, b1.x), std::min(b0.y, b1.y));
					ImVec2 bmax(std::max(b0.x, b1.x), std::max(b0.y, b1.y));
					for (auto &part : m_board->Components()) {
						if (!BoardElementIsVisible(part)) continue;
						if (part->centerpoint.x >= bmin.x && part->centerpoint.x <= bmax.x &&
						    part->centerpoint.y >= bmin.y && part->centerpoint.y <= bmax.y) {
							ApplyStickyType(part);
						}
					}
				}
				m_draggingLastFrame = false;
				m_needsRedraw       = true;
			} else if (m_lastFileOpenWasInvalid == false) {
				// Conext menu
				if (!m_lastFileOpenWasInvalid && m_file && m_board && ImGui::IsMouseClicked(1)) {
					if (config.showAnnotations) {
						// Build context menu here, for annotations and inspection
						//
						ImVec2 spos = ImGui::GetMousePos();
						if (AnnotationIsHovered()) m_annotation_clicked_id = m_annotation_last_hovered;

						m_annotationedit_retain = false;
						m_showContextMenu       = true;
						m_showContextMenuPos    = spos;
						m_needsRedraw           = true;
						if (debug) fprintf(stderr, "context click request at (%f %f)\n", spos.x, spos.y);
					}

					// Flip the board with the middle click (unless it was just used to pan)
				} else if (!m_lastFileOpenWasInvalid && m_file && m_board && ImGui::IsMouseReleased(2)) {
					if (!m_middleDraggingLastFrame) FlipBoard();
					m_middleDraggingLastFrame = false;

					// Else, click to select pin
				} else if (!m_lastFileOpenWasInvalid && m_file && m_board && ImGui::IsMouseReleased(0) && !m_draggingLastFrame) {
					ImVec2 spos = ImGui::GetMousePos();
					ImVec2 pos  = ScreenToCoord(spos.x, spos.y);

					m_needsRedraw = true;

					auto selectNewComp = [&](std::shared_ptr<Component> comp) {
						for (auto &c : m_board->Components()) c->visualmode = c->CVMNormal;
						m_partHighlighted.clear();
						m_pinHighlighted.clear();
						m_pinSelected = nullptr;
						comp->visualmode = comp->CVMSelected;
						m_partHighlighted.push_back(comp);
						searcher.setParts(m_board->Components());
						std::vector<std::string> pnames;
						for (auto &p : m_board->Components()) pnames.push_back(p->name);
						scparts.setDictionary(pnames);
						m_addComponentNameBuf[0] = '\0';
					};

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

					// Place user-added component on click
					if (m_addComponentMode && m_validBoard) {
						BoardState::UserComponent uc;
						uc.name = m_addComponentNameBuf;
						uc.x    = pos.x;
						uc.y    = pos.y;
						uc.w    = m_addComponentW;
						uc.h    = m_addComponentH;
						uc.side = m_addComponentSide;
						uc.revision = m_addComponentRevision;
						m_boardState.AddUserComponent(uc);
						auto comp = MakeUserComponent(uc);

						float autoPadD = std::max(3.f, std::min(uc.w, uc.h) * 0.15f);
						auto addAutoPad = [&](const std::string &num, float px, float py) {
							BoardState::UserComponentPin ucp;
							ucp.comp_name = uc.name;
							ucp.number    = num;
							ucp.x         = px;
							ucp.y         = py;
							ucp.diameter  = autoPadD;
							m_boardState.AddUserComponentPin(ucp);
							auto pin             = std::make_shared<Pin>();
							pin->type            = Pin::kPinTypeComponent;
							pin->number          = num;
							pin->original_number = num;
							pin->name            = num;
							pin->position.x      = px;
							pin->position.y      = py;
							pin->diameter        = autoPadD;
							pin->net             = nullptr;
							pin->component       = comp;
							comp->pins.push_back(pin);
							m_board->Pins().push_back(pin);
						};

						int N = m_addComponentPinCount;
						float pitch = m_addComponentPinPitch;
						std::string firstLabel = m_addComponentPin1Buf;
						size_t digitStart = firstLabel.find_last_not_of("0123456789");
						digitStart = (digitStart == std::string::npos) ? 0 : digitStart + 1;
						std::string pinPrefix = firstLabel.substr(0, digitStart);
						int pinStart = std::atoi(firstLabel.c_str() + digitStart);
						if (pinStart < 1) pinStart = 1;
						auto pinLabel = [&](int i) { return pinPrefix + std::to_string(pinStart + i); };
						if (m_addComponentPinAxis == 0) {
							// Horizontal: all pins along X at component center Y
							float span = (N - 1) * pitch;
							for (int i = 0; i < N; ++i)
								addAutoPad(pinLabel((m_addComponentPin1Corner == 1 || m_addComponentPin1Corner == 2) ? N - 1 - i : i),
								           uc.x - span * 0.5f + i * pitch, uc.y);
						} else if (m_addComponentPinAxis == 1) {
							// Vertical: all pins along Y at component center X
							float span = (N - 1) * pitch;
							for (int i = 0; i < N; ++i)
								addAutoPad(pinLabel(m_addComponentPin1Corner >= 2 ? N - 1 - i : i),
								           uc.x, uc.y - span * 0.5f + i * pitch);
						} else if (m_addComponentPinAxis == 2) {
							// DIP: two rows, pins 1..perRow top L→R, then N..perRow+1 bottom L→R
							int perRow = (N + 1) / 2;
							int bottomCount = N - perRow;
							float span = (perRow - 1) * pitch;
							float rowOff = uc.h * 0.25f;
							for (int i = 0; i < perRow; ++i)
								addAutoPad(pinLabel(i),
								           uc.x - span * 0.5f + i * pitch, uc.y - rowOff);
							// Bottom row runs right-to-left (JEDEC DIP convention)
							for (int i = 0; i < bottomCount; ++i)
								addAutoPad(pinLabel(perRow + i),
								           uc.x + span * 0.5f - i * pitch, uc.y + rowOff);
						} else {
							float perimeter = 2.f * (uc.w + uc.h);
							float cornerDistance[] = {0.f, uc.w, uc.w + uc.h, 2.f * uc.w + uc.h};
							for (int i = 0; i < N; ++i) {
								float d = std::fmod(cornerDistance[m_addComponentPin1Corner] + perimeter * i / N, perimeter);
								float px, py;
								if (d < uc.w) { px = uc.x - uc.w*0.5f + d; py = uc.y - uc.h*0.5f; }
								else if ((d -= uc.w) < uc.h) { px = uc.x + uc.w*0.5f; py = uc.y - uc.h*0.5f + d; }
								else if ((d -= uc.h) < uc.w) { px = uc.x + uc.w*0.5f - d; py = uc.y + uc.h*0.5f; }
								else { d -= uc.w; px = uc.x - uc.w*0.5f; py = uc.y + uc.h*0.5f - d; }
								addAutoPad(pinLabel(i), px, py);
							}
						}

						m_board->Components().push_back(comp);
						m_addComponentMode = false;
						selectNewComp(comp);
						return;
					}

					// Place user-added BGA on click
					if (m_addBGAMode && m_validBoard) {
						BoardState::UserBGA bga;
						bga.name   = m_addComponentNameBuf;
						bga.x      = pos.x;
						bga.y      = pos.y;
						bga.rows   = m_addBGARows;
						bga.cols   = m_addBGACols;
						bga.pitch   = m_addBGAPitch;
						bga.ball_d  = m_addBGABallD;
						bga.side    = m_addComponentSide;
						bga.padding = m_addBGAPadding;
						bga.revision = m_addComponentRevision;
						m_boardState.AddUserBGA(bga);
						// Persist the chosen A1 corner as explicit pad coordinates so the
						// grid orientation survives reloads through the normal pin override path.
						static const char bgaRows[] = "ABCDEFGHJKLMNPRTUVWY"
						                             "abcdefghjklmnprtuvwy"
						                             "AABBCCDDEEFFGGHHKKLL";
						const int rowLen = static_cast<int>(sizeof(bgaRows) - 1);
						float gridHalfW = (bga.cols - 1) * bga.pitch * 0.5f;
						float gridHalfH = (bga.rows - 1) * bga.pitch * 0.5f;
						for (int r = 0; r < bga.rows; ++r) for (int c = 0; c < bga.cols; ++c) {
							int labelRow = (m_addComponentPin1Corner >= 2) ? bga.rows - 1 - r : r;
							int labelCol = (m_addComponentPin1Corner == 1 || m_addComponentPin1Corner == 2) ? bga.cols - 1 - c : c;
							char number[16];
							snprintf(number, sizeof(number), "%c%d", bgaRows[labelRow % rowLen], labelCol + 1);
							BoardState::UserComponentPin ucp;
							ucp.comp_name = bga.name;
							ucp.number = number;
							ucp.x = bga.x - gridHalfW + c * bga.pitch;
							ucp.y = bga.y - gridHalfH + r * bga.pitch;
							ucp.diameter = bga.ball_d;
							m_boardState.AddUserComponentPin(ucp);
						}
						auto [comp, pins] = MakeBGAComponent(bga);
						m_board->Components().push_back(comp);
						for (auto &pin : pins) m_board->Pins().push_back(pin);
						m_addBGAMode = false;
						selectNewComp(comp);
						return;
					}

					// threshold to within a pin's diameter of the pin center
					// float min_dist = m_pinDiameter * 1.0f;
					float min_dist = m_pinDiameter / 2.0f;
					min_dist *= min_dist; // all distance squared
					std::shared_ptr<Pin> selection = nullptr;
					for (auto &pin : m_board->Pins()) {
						if (BoardElementIsVisible(pin)) {
							float dx   = pin->position.x - pos.x;
							float dy   = pin->position.y - pos.y;
							float dist = dx * dx + dy * dy;
							if ((dist < (pin->diameter * pin->diameter)) && (dist < min_dist)) {
								selection = pin;
								min_dist  = dist;
							}
						}
					}

					if (m_stickyTypeIdx >= 0) {
						// Sticky set-type mode: stamp the type on click, never change selection.
						if (selection) {
							ApplyStickyType(selection->component);
						} else {
							for (auto &part : m_board->Components()) {
								if (!BoardElementIsVisible(part)) continue;
								if (ComponentOutlineContains(*part, pos)) ApplyStickyType(part);
							}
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
							}
							m_pinSelected->component->visualmode = m_pinSelected->component->CVMSelected;
							m_partHighlighted.push_back(m_pinSelected->component);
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
										if (!partInList) {
											m_partHighlighted.push_back(part);
											part->visualmode = part->CVMSelected;
										}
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
							}

						} // if a pin wasn't selected
					} // sticky set-type vs normal selection

				} else {
					if (!m_showContextMenu) {
						if (AnnotationIsHovered()) {
							m_needsRedraw        = true;
							AnnotationWasHovered = true;
						} else {
							AnnotationWasHovered = false;
							m_needsRedraw        = true;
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

	if ((!io.WantCaptureKeyboard)) {

		if (keybindings.isPressed("Mirror")) {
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
			Zoom(m_board_surface.x / 2, m_board_surface.y / 2, config.zoomFactor);

		} else if (keybindings.isPressed("ZoomOut")) {
			Zoom(m_board_surface.x / 2, m_board_surface.y / 2, -config.zoomFactor);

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

		} else if (keybindings.isPressed("NetList")) {
			// Show Net List
			m_showNetList = m_showNetList ? false : true;

		} else if (keybindings.isPressed("PartList")) {
			// Show Part List
			m_showPartList = m_showPartList ? false : true;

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
