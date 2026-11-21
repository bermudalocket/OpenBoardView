#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "annotations.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
	struct ComponentGeometrySnapshot {
		std::vector<ImVec2> outline;
		std::vector<ImVec2> hull;
		std::vector<ImVec2> pinPositions;
		std::vector<float> pinDiameters;
		ImVec2 centerpoint;
		ImVec2 omin;
		ImVec2 omax;
		ImVec2 p1;
		ImVec2 p2;
		bool outlineDone;
	};

	ComponentGeometrySnapshot CaptureGeometry(const std::shared_ptr<Component> &comp) {
		ComponentGeometrySnapshot snapshot;
		snapshot.outline = comp->outline;
		snapshot.hull = comp->hull;
		snapshot.centerpoint = comp->centerpoint;
		snapshot.omin = comp->omin;
		snapshot.omax = comp->omax;
		snapshot.p1 = comp->p1;
		snapshot.p2 = comp->p2;
		snapshot.outlineDone = comp->outline_done;
		for (const auto &pin : comp->pins) {
			snapshot.pinPositions.push_back(pin->position);
			snapshot.pinDiameters.push_back(pin->diameter);
		}
		return snapshot;
	}

	void RestoreGeometry(const std::shared_ptr<Component> &comp, const ComponentGeometrySnapshot &snapshot) {
		comp->outline = snapshot.outline;
		comp->hull = snapshot.hull;
		comp->centerpoint = snapshot.centerpoint;
		comp->omin = snapshot.omin;
		comp->omax = snapshot.omax;
		comp->p1 = snapshot.p1;
		comp->p2 = snapshot.p2;
		comp->outline_done = snapshot.outlineDone;
		// The restored geometry already reflects the persisted size for this state.
		// Mark it applied so DrawParts() does not resize it a second time.
		comp->saved_size_applied = true;
		for (size_t i = 0; i < comp->pins.size() && i < snapshot.pinPositions.size(); ++i) {
			comp->pins[i]->position = snapshot.pinPositions[i];
			comp->pins[i]->diameter = snapshot.pinDiameters[i];
		}
	}

	std::pair<float, float> GeometrySize(const std::shared_ptr<Component> &comp) {
		float axisX = 0.f, axisY = 0.f, axisLen = 0.f;
		for (size_t i = 0; i < comp->outline.size(); ++i) {
			const ImVec2 &a = comp->outline[i];
			const ImVec2 &b = comp->outline[(i + 1) % comp->outline.size()];
			float dx = b.x - a.x, dy = b.y - a.y;
			float len = std::sqrt(dx * dx + dy * dy);
			if (len > axisLen) { axisX = dx; axisY = dy; axisLen = len; }
		}
		if (axisLen < 0.01f) return {comp->omax.x - comp->omin.x, comp->omax.y - comp->omin.y};
		axisX /= axisLen;
		axisY /= axisLen;
		float minW = FLT_MAX, maxW = -FLT_MAX, minH = FLT_MAX, maxH = -FLT_MAX;
		for (const auto &pt : comp->outline) {
			float w = pt.x * axisX + pt.y * axisY;
			float h = pt.x * -axisY + pt.y * axisX;
			minW = std::min(minW, w); maxW = std::max(maxW, w);
			minH = std::min(minH, h); maxH = std::max(maxH, h);
		}
		return {maxW - minW, maxH - minH};
	}
}

void BoardView::ContextMenu(void) {
	bool dummy                       = true;
	static char contextbuf[10240]    = "";
	static char contextbufnew[10240] = "";
	static std::string pin, pin_num, pin_original_num, partn, net;
	static bool has_pin_ctx              = false;
	static Net *s_ctxNet                 = nullptr;
	static Component *s_ctxComp         = nullptr;
	static Pin *s_ctxPin                 = nullptr;
	double tx, ty;

	ImVec2 pos = ScreenToCoord(m_showContextMenuPos.x, m_showContextMenuPos.y);

	/*
	 * So we don't have dozens of near-same-spot annotation points, we truncate
	 * back to integer levels, which still gives us 1-thou precision
	 */
	tx = trunc(pos.x);
	ty = trunc(pos.y);

	/*
	 * Originally the dialog was to follow the cursor but it proved to be an overkill
	 * to try adjust things to keep it within the bounds of the window so as to not
	 * lose the buttons.
	 *
	 * Now it's kept at a fixed point.
	 */
	ImGui::SetNextWindowPos(ImVec2(DPIF(50), DPIF(50)));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	if (ImGui::BeginPopupModal("Annotations", &dummy, ImGuiWindowFlags_AlwaysAutoResize)) {

		if (m_showContextMenu) {
			contextbuf[0]      = 0;
			m_showContextMenu  = false;
			for (auto &ann : m_annotations.annotations) ann.hovered = false;
		}

		/*
		 * For the new annotation possibility, we need to detect our various
		 * attributes that we can bind to, such as pin, net, part
		 */
		{
			/*
			 * we're going to go through all the possible items we can annotate at this position and offer them
			 */

			float min_dist = m_pinDiameter * 1.0f;

			/*
			 * find the closest pin, starting at no more than
			 * 1 radius away
			 */
			min_dist *= min_dist; // all distance squared
			Pin *selection = nullptr;
			for (auto &pin : m_board->Pins()) {
				if (BoardElementIsVisible(pin->component)) {
					float dx   = pin->position.x - pos.x;
					float dy   = pin->position.y - pos.y;
					float dist = dx * dx + dy * dy;
					if (dist < min_dist) {
						selection = pin.get();
						min_dist  = dist;
					}
				}
			}

			/*
			 * If there was a pin selected, we can extract net/part off it
			 */

			if (selection != nullptr) {
				s_ctxNet         = selection->net;
				s_ctxComp        = selection->component.get();
				s_ctxPin         = selection;
				pin              = selection->name;
				pin_num          = selection->number;
				pin_original_num = selection->original_number;
				partn            = selection->component->name;
				net              = selection->net ? selection->net->name : "";
				has_pin_ctx      = true;
			} else {
				has_pin_ctx  = false;
				s_ctxNet     = nullptr;
				s_ctxPin     = nullptr;

				/*
				 * ELSE if we didn't get a pin selected, we can still
				 * check for a part.
				 *
				 * There is a problem where we can be on two parts
				 * but haven't decided what to do in such a situation
				 */

				for (auto &part : m_board->Components()) {
					int hit = 0;
					//					auto p_part = part.get();

					if (!BoardElementIsVisible(part)) continue;

					// Work out if the point is inside the hull
					{
						auto poly = part->outline;

						for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
							if (((poly[i].y > pos.y) != (poly[j].y > pos.y)) &&
							    (pos.x < (poly[j].x - poly[i].x) * (pos.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x))
								hit = !hit;
						}
					} // hull test
					if (hit) {
						s_ctxComp = part.get();
						partn     = part->name;

						ImGui::SameLine();
					}

				} // for each part
			}

			// ── COMPONENT ───────────────────────────────────────────────
			if (s_ctxComp && !partn.empty()) {
				ImGui::Separator();
				ImGui::TextColored(ImVec4(0.6f, 0.85f, 1.0f, 1.0f), "Component: %s", partn.c_str());

				// Rename REFDES + quick-prefix shortcuts
				{
					std::string lbl = "Rename REFDES";
					if (ImGui::Button(lbl.c_str())) {
						m_renameType     = "component";
						m_renameOriginal = s_ctxComp->original_name;
						strncpy(m_renameBuf, s_ctxComp->name.c_str(), sizeof(m_renameBuf) - 1);
						m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
						m_showRenameDialog                    = true;
						contextbufnew[0] = 0;
						m_annotationnew_retain  = false;
						m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					const struct { const char *lbl; const char *prefix; } prefixQ[] = {
					    {"R##pq", "R"}, {"C##pq", "C"}, {"L##pq", "L"}, {"D##pq", "D"},
					    {"U##pq", "U"}, {"Q##pq", "Q"}, {"J##pq", "J"}, {"F##pq", "F"},
					    {"Y##pq", "Y"}, {"TP##pq", "TP"}, {"FL##pq", "FL"},
					};
					for (const auto &p : prefixQ) {
						ImGui::SameLine();
						if (ImGui::SmallButton(p.lbl)) {
							size_t i = 0;
							while (i < partn.size() && !(partn[i] >= '0' && partn[i] <= '9')) ++i;
							std::string original = s_ctxComp->original_name;
							std::string oldName  = s_ctxComp->name;
							EComponentType oldType = s_ctxComp->component_type;
							std::string newName = std::string(p.prefix) + partn.substr(i);
							EComponentType newType = ClassifyByRefdes(p.prefix);
							DoRenameComponent(original, newName);
							DoSetComponentType(original, newType);
							PushUndo("Rename " + oldName + " -> " + newName,
							    [this, original, oldName, oldType]() { DoRenameComponent(original, oldName); DoSetComponentType(original, oldType); },
							    [this, original, newName, newType]() { DoRenameComponent(original, newName); DoSetComponentType(original, newType); });
							m_needsRedraw = true;
							contextbufnew[0] = 0;
							m_annotationnew_retain  = false;
							m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
							break;
						}
					}
				}

				// Measurement + type + value shortcuts
				{
					auto it      = m_boardState.componentMeasurements.find(s_ctxComp->original_name);
					std::string cur = (it != m_boardState.componentMeasurements.end()) ? it->second : "";
					std::string mlbl = cur.empty() ? "Set value" : ("Value: " + cur);
					if (ImGui::Button(mlbl.c_str())) {
						m_measurementCompOriginal = s_ctxComp->original_name;
						m_measurementCompDisplay  = s_ctxComp->name;
						strncpy(m_measurementBuf, cur.c_str(), sizeof(m_measurementBuf) - 1);
						m_measurementBuf[sizeof(m_measurementBuf) - 1] = '\0';
						m_showMeasurementDialog = true;
						contextbufnew[0] = 0;
						m_annotationnew_retain  = false;
						m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					// Sets the component's type directly (the only thing that drives its color/outline —
					// see ComponentTypes.h). Optionally renames the REFDES to match and/or stashes a
					// measurement value; neither of those feeds back into the type anymore.
					auto doSetType = [&](const char *prefix, const char *meas) {
						std::string original = s_ctxComp->original_name;
						std::string oldName   = s_ctxComp->name;
						EComponentType oldType = s_ctxComp->component_type;
						auto mit = m_boardState.componentMeasurements.find(original);
						std::string oldMeas = (mit != m_boardState.componentMeasurements.end()) ? mit->second : "";
						std::string newName = oldName;
						EComponentType newType = oldType;
						bool renamed = prefix && *prefix;
						if (renamed) {
							size_t i = 0;
							while (i < partn.size() && !(partn[i] >= '0' && partn[i] <= '9')) ++i;
							newName = std::string(prefix) + partn.substr(i);
							newType = ClassifyByRefdes(prefix);
							DoRenameComponent(original, newName);
							DoSetComponentType(original, newType);
						}
						std::string newMeas = meas ? std::string(meas) : oldMeas;
						if (meas) m_boardState.SetComponentMeasurement(original, meas);
						PushUndo("Set " + oldName + " -> " + newName + (meas ? (" = " + newMeas) : ""),
						    [this, original, renamed, oldName, oldType, oldMeas, meas]() {
							    if (renamed) { DoRenameComponent(original, oldName); DoSetComponentType(original, oldType); }
							    if (meas) {
								    if (oldMeas.empty()) m_boardState.RemoveComponentMeasurement(original);
								    else m_boardState.SetComponentMeasurement(original, oldMeas);
							    }
						    },
						    [this, original, renamed, newName, newType, newMeas, meas]() {
							    if (renamed) { DoRenameComponent(original, newName); DoSetComponentType(original, newType); }
							    if (meas) m_boardState.SetComponentMeasurement(original, newMeas);
						    });
						m_needsRedraw = true;
						contextbufnew[0] = 0;
						m_annotationnew_retain  = false;
						m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					};
					const struct { const char *lbl; const char *prefix; const char *meas; } typeQ[] = {
					    {"R##tq","R",nullptr},{"C##tq","C",nullptr},{"L##tq","L",nullptr},
					    {"D##tq","D",nullptr},{"D\xe2\x86\x94##tq","D","diode"},
					    {"IC##tq","U",nullptr},{"Q##tq","Q",nullptr},{"FL##tq","FL",nullptr},
					};
					for (const auto &q : typeQ) {
						ImGui::SameLine();
						if (ImGui::SmallButton(q.lbl)) { doSetType(q.prefix, q.meas); break; }
					}
					const struct { const char *lbl; const char *val; const char *prefix; } valQ[] = {
					    {"0Ω##vq","0","R"},{"1Ω##vq","1","R"},{"10Ω##vq","10","R"},
					    {"100Ω##vq","100","R"},{"1k##vq","1k","R"},{"10k##vq","10k","R"},
					    {"100k##vq","100k","R"},{"1M##vq","1M","R"},
					    {"1n##vq","1n","C"},{"100n##vq","100n","C"},{"1µ##vq","1u","C"},
					};
					bool first = true;
					for (const auto &q : valQ) {
						if (!first) ImGui::SameLine();
						first = false;
						if (ImGui::SmallButton(q.lbl)) { doSetType(q.prefix, q.val); break; }
					}
				}

				// Mark component empty/DNP
				{
					ImGui::TextDisabled("Board-wide state (all revisions)");
					bool is_empty = m_boardState.componentEmpty.count(s_ctxComp->original_name) > 0;
					std::string elbl = is_empty ? "Mark as POPULATED" : "Mark as EMPTY";
					auto pushEmptyUndo = [this](const std::string &original, bool wasEmpty, const std::string &compName) {
						PushUndo(wasEmpty ? "Unmark empty: " + compName : "Mark empty: " + compName,
						    [this, original, wasEmpty]() { if (wasEmpty) m_boardState.SetComponentEmpty(original); else m_boardState.RemoveComponentEmpty(original); },
						    [this, original, wasEmpty]() { if (wasEmpty) m_boardState.RemoveComponentEmpty(original); else m_boardState.SetComponentEmpty(original); });
					};
					if (ImGui::Button(elbl.c_str())) {
						std::string original = s_ctxComp->original_name;
						if (is_empty) m_boardState.RemoveComponentEmpty(original);
						else          m_boardState.SetComponentEmpty(original);
						pushEmptyUndo(original, is_empty, s_ctxComp->name);
						m_needsRedraw = true; contextbufnew[0] = 0;
						m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					if (!is_empty) {
						ImGui::SameLine();
						if (ImGui::SmallButton("DNP##dq")) {
							std::string original = s_ctxComp->original_name;
							m_boardState.SetComponentEmpty(original);
							pushEmptyUndo(original, false, s_ctxComp->name);
							m_needsRedraw = true; contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
				}
				if (!m_boardState.revisions.empty()) {
					if (m_boardState.activeRevision.empty()) {
						if (std::find(m_boardState.revisions.begin(), m_boardState.revisions.end(), m_contextRevision) == m_boardState.revisions.end())
							m_contextRevision = m_boardState.revisions.front();
						if (ImGui::BeginCombo("Revision to edit", m_contextRevision.c_str())) {
							for (const auto &candidate : m_boardState.revisions)
								if (ImGui::Selectable(candidate.c_str(), m_contextRevision == candidate)) m_contextRevision = candidate;
							ImGui::EndCombo();
						}
					}
					const std::string revision = m_boardState.activeRevision.empty() ? m_contextRevision : m_boardState.activeRevision;
					const std::string original = s_ctxComp->original_name;
					int state = revision.empty() ? BoardState::kRevisionDefault : m_boardState.GetRevisionComponentState(revision, original);
					const char *stateNames[] = {"Use board-wide state", "Populated", "EMPTY / DNP", "Not present"};
					const char *preview = stateNames[state >= 0 && state <= BoardState::kRevisionAbsent ? state : 0];
					if (!revision.empty() && ImGui::BeginCombo("Revision status", preview)) {
						for (int nextState = BoardState::kRevisionDefault; nextState <= BoardState::kRevisionAbsent; ++nextState) {
							if (!ImGui::Selectable(stateNames[nextState], state == nextState)) continue;
							if (state != nextState) {
								auto applyState = [this, revision, original](int value) {
									if (value == BoardState::kRevisionDefault)
										m_boardState.RemoveRevisionComponentState(revision, original);
									else
										m_boardState.SetRevisionComponentState(revision, original, value);
									m_needsRedraw = true;
								};
								int oldState = state;
								applyState(nextState);
								PushUndo("Change " + s_ctxComp->name + " status for " + revision,
								    [applyState, oldState]() { applyState(oldState); },
								    [applyState, nextState]() { applyState(nextState); });
								contextbufnew[0] = 0;
								m_annotationnew_retain = false;
								m_annotationedit_retain = false;
								ImGui::CloseCurrentPopup();
							}
						}
						ImGui::EndCombo();
					}
				}

				// Move + Reset pos
				{
					if (ImGui::Button("Move")) {
						for (auto &comp : m_board->Components()) {
							if (comp.get() == s_ctxComp) { m_componentMoving = comp; break; }
						}
						m_componentMoveActive   = true;
						m_componentMoveAccum    = {0.f, 0.f};
						m_componentMoveRotation = 0.f;
						m_componentMoveAxis     = 0;
						contextbufnew[0] = 0;
						m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					auto it = m_boardState.componentOffsets.find(s_ctxComp->original_name);
					if (it != m_boardState.componentOffsets.end() && (it->second.dx != 0.f || it->second.dy != 0.f)) {
						ImGui::SameLine();
						if (ImGui::SmallButton("Reset pos##mvr")) {
							std::shared_ptr<Component> comp;
							for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { comp = c; break; }
							if (comp) {
								std::string original = comp->original_name;
								float oldDx = it->second.dx, oldDy = it->second.dy, angle = it->second.angle;
								MoveComponentBy(comp, -oldDx, -oldDy);
								m_boardState.SetComponentOffset(original, 0.f, 0.f, angle);
								PushUndo("Reset position: " + comp->name,
								    [this, comp, original, oldDx, oldDy, angle]() {
									    MoveComponentBy(comp, oldDx, oldDy);
									    m_boardState.SetComponentOffset(original, oldDx, oldDy, angle);
									    m_needsRedraw = true;
								    },
								    [this, comp, original, oldDx, oldDy, angle]() {
									    MoveComponentBy(comp, -oldDx, -oldDy);
									    m_boardState.SetComponentOffset(original, 0.f, 0.f, angle);
									    m_needsRedraw = true;
								    });
							}
							m_needsRedraw = true; contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
				}

				// Rotate
				{
					ImGui::Text("Rotate:");
					auto rotateWithUndo = [this](float angle_deg) {
						std::shared_ptr<Component> comp;
						for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { comp = c; break; }
						if (!comp) return;
						std::string name = comp->name;
						DoRotateComponent(comp, angle_deg);
						PushUndo("Rotate " + name + " " + std::to_string((int)angle_deg) + "\xc2\xb0",
						    [this, comp, angle_deg]() { DoRotateComponent(comp, -angle_deg); },
						    [this, comp, angle_deg]() { DoRotateComponent(comp, angle_deg); });
					};
					ImGui::SameLine();
					if (ImGui::SmallButton("↺ CCW##rotccw")) {
						rotateWithUndo(-90.f);
						contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					ImGui::SameLine();
					if (ImGui::SmallButton("↻ CW##rotcw")) {
						rotateWithUndo(90.f);
						contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					ImGui::SameLine();
					if (ImGui::SmallButton("180°##rot180")) {
						rotateWithUndo(180.f);
						contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					{
						auto it = m_boardState.componentOffsets.find(s_ctxComp->original_name);
						if (it != m_boardState.componentOffsets.end() && it->second.angle != 0.f) {
							ImGui::SameLine();
							if (ImGui::SmallButton("Reset rot##rotrst")) {
								std::shared_ptr<Component> comp;
								for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { comp = c; break; }
								if (comp) {
									std::string original = comp->original_name;
									float oldAngle = it->second.angle, dx = it->second.dx, dy = it->second.dy;
									RotateComponentBy(comp, -oldAngle);
									m_boardState.SetComponentOffset(original, dx, dy, 0.f);
									PushUndo("Reset rotation: " + comp->name,
									    [this, comp, original, oldAngle, dx, dy]() {
										    RotateComponentBy(comp, oldAngle);
										    m_boardState.SetComponentOffset(original, dx, dy, oldAngle);
										    m_needsRedraw = true;
									    },
									    [this, comp, original, oldAngle, dx, dy]() {
										    RotateComponentBy(comp, -oldAngle);
										    m_boardState.SetComponentOffset(original, dx, dy, 0.f);
										    m_needsRedraw = true;
									    });
								}
								m_needsRedraw = true; contextbufnew[0] = 0;
								m_annotationnew_retain = false; m_annotationedit_retain = false;
								ImGui::CloseCurrentPopup();
							}
						}
					}
				}

				// Resize
				{
					ImGui::Text("Resize:");
					const struct { const char *lbl; float w, h; } pkgQ[] = {
					    {"0201##pkg",20,10},{"0402##pkg",40,20},{"0603##pkg",60,30},
					    {"0805##pkg",80,50},{"1206##pkg",120,60},{"1210##pkg",120,100},
					    {"2010##pkg",200,100},{"2512##pkg",250,120},
					};
					for (const auto &q : pkgQ) {
						ImGui::SameLine();
						if (ImGui::SmallButton(q.lbl)) {
							std::shared_ptr<Component> comp;
							for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { comp = c; break; }
							if (comp) {
								ComponentGeometrySnapshot oldGeometry = CaptureGeometry(comp);
								auto oldSize = GeometrySize(comp);
								float oldW = oldSize.first, oldH = oldSize.second;
								float newW = q.w, newH = q.h;
								std::string name = comp->name;
								ResizeComponentTo(comp, newW, newH);
								ComponentGeometrySnapshot newGeometry = CaptureGeometry(comp);
								m_boardState.SetComponentSize(comp->original_name, newW, newH);
								PushUndo("Resize " + name,
								    [this, comp, oldGeometry, oldW, oldH]() { RestoreGeometry(comp, oldGeometry); m_boardState.SetComponentSize(comp->original_name, oldW, oldH); m_needsRedraw = true; },
								    [this, comp, newGeometry, newW, newH]() { RestoreGeometry(comp, newGeometry); m_boardState.SetComponentSize(comp->original_name, newW, newH); m_needsRedraw = true; });
							}
							m_needsRedraw = true; contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
				}

				// Duplicate (works on any component -- board-file or user-added)
				{
					if (ImGui::Button("Duplicate")) {
						std::shared_ptr<Component> newComp;
						for (auto &c : m_board->Components()) {
							if (c.get() == s_ctxComp) { newComp = DuplicateComponent(c.get()); break; }
						}
						if (newComp) {
							for (auto &c : m_board->Components()) c->visualmode = Component::CVMNormal;
							m_partHighlighted.clear(); m_pinHighlighted.clear(); m_pinSelected = nullptr;
							newComp->visualmode = Component::CVMSelected;
							m_partHighlighted.push_back(newComp);

							std::vector<std::shared_ptr<Pin>> newPins(newComp->pins.begin(), newComp->pins.end());
							PushUndo("Duplicate " + newComp->name,
							    [this, newComp, newPins]() {
								    m_boardState.RemoveUserComponent(newComp->original_name);
								    m_boardState.RemoveAllUserComponentPins(newComp->original_name);
								    auto &pins = m_board->Pins();
								    pins.erase(std::remove_if(pins.begin(), pins.end(),
								        [&](auto &p){ return p->component.get() == newComp.get(); }), pins.end());
								    auto &comps = m_board->Components();
								    comps.erase(std::remove(comps.begin(), comps.end(), newComp), comps.end());
								    m_partHighlighted.erase(std::remove(m_partHighlighted.begin(), m_partHighlighted.end(), newComp), m_partHighlighted.end());
								    searcher.setParts(m_board->Components());
								    std::vector<std::string> pn; for (auto &p : m_board->Components()) pn.push_back(p->name);
								    scparts.setDictionary(pn);
								    m_needsRedraw = true;
							    },
							    [this, newComp, newPins]() {
								    m_board->Components().push_back(newComp);
								    for (auto &p : newPins) m_board->Pins().push_back(p);
								    m_needsRedraw = true;
							    });
						}
						m_needsRedraw = true; contextbufnew[0] = 0;
						m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
				}

				// Remove user-added component or BGA; Add Pad for user components
				{
					const std::string &oname = s_ctxComp->original_name;
					bool isUserComp = std::any_of(m_boardState.userComponents.begin(), m_boardState.userComponents.end(),
					    [&](const BoardState::UserComponent &uc) { return uc.name == oname; });
					bool isUserBGA = std::any_of(m_boardState.userBGAs.begin(), m_boardState.userBGAs.end(),
					    [&](const BoardState::UserBGA &b) { return b.name == oname; });

					if (isUserComp) {
						if (ImGui::Button("Add Pad here")) {
							std::shared_ptr<Component> compSP;
							for (auto &c : m_board->Components()) {
								if (c.get() == s_ctxComp) { compSP = c; break; }
							}
							if (compSP) {
								int maxNum = 0;
								for (auto &p : compSP->pins) {
									try { int n = std::stoi(p->original_number); if (n > maxNum) maxNum = n; } catch (...) {}
								}
								std::string newNum = std::to_string(maxNum + 1);
								constexpr float kSnapGrid = 5.0f;
								float px = roundf(pos.x / kSnapGrid) * kSnapGrid;
								float py = roundf(pos.y / kSnapGrid) * kSnapGrid;
								px = std::clamp(px, compSP->omin.x, compSP->omax.x);
								py = std::clamp(py, compSP->omin.y, compSP->omax.y);
								BoardState::UserComponentPin ucp;
								ucp.comp_name = oname;
								ucp.number    = newNum;
								ucp.x         = px;
								ucp.y         = py;
								ucp.diameter  = 10.f;
								m_boardState.AddUserComponentPin(ucp);
								auto pin             = std::make_shared<Pin>();
								pin->type            = Pin::kPinTypeComponent;
								pin->number          = newNum;
								pin->original_number = newNum;
								pin->name            = newNum;
								pin->position.x      = px;
								pin->position.y      = py;
								pin->diameter        = ucp.diameter;
								pin->net             = nullptr;
								pin->component       = compSP;
								compSP->pins.push_back(pin);
								m_board->Pins().push_back(pin);
								PushUndo("Add pad " + newNum + " to " + compSP->name,
								    [this, compSP, pin, oname, newNum]() {
									    m_boardState.RemoveUserComponentPin(oname, newNum);
									    auto &pins = m_board->Pins();
									    pins.erase(std::remove(pins.begin(), pins.end(), pin), pins.end());
									    auto &cpins = compSP->pins;
									    cpins.erase(std::remove(cpins.begin(), cpins.end(), pin), cpins.end());
									    m_needsRedraw = true;
								    },
								    [this, compSP, pin, ucp]() {
									    m_boardState.AddUserComponentPin(ucp);
									    compSP->pins.push_back(pin);
									    m_board->Pins().push_back(pin);
									    m_needsRedraw = true;
								    });
								m_needsRedraw = true; contextbufnew[0] = 0;
								m_annotationnew_retain = false; m_annotationedit_retain = false;
								ImGui::CloseCurrentPopup();
							}
						}
						ImGui::SameLine();
					}
					if (isUserComp || isUserBGA) {
						if (ImGui::Button("Fine-tune\xe2\x80\xa6##finetuneopen")) {
							// BGAs are normally regenerated from rows/cols/pitch on every reload;
							// the first time Fine-Tune opens for one, snapshot its current pins into
							// userComponentPins so per-pin edits (drag/delete/regenerate) persist
							// instead of being silently overwritten by that regeneration.
							if (isUserBGA) {
								bool hasOverrides = std::any_of(m_boardState.userComponentPins.begin(), m_boardState.userComponentPins.end(),
								    [&](const BoardState::UserComponentPin &p) { return p.comp_name == oname; });
								if (!hasOverrides) {
									for (auto &p : s_ctxComp->pins) {
										BoardState::UserComponentPin ucp;
										ucp.comp_name = oname;
										ucp.number    = p->original_number;
										ucp.x         = p->position.x;
										ucp.y         = p->position.y;
										ucp.diameter  = p->diameter;
										m_boardState.AddUserComponentPin(ucp);
									}
								}
							}
							m_fineTuneCompOriginal = oname;
							m_fineTuneSelectedPins.clear();
							m_fineTuneDraggingPin.clear();
							m_showFineTuneDialog = true;
							contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}

					if (isUserComp || isUserBGA) {
						std::string rlbl = "Remove from board";
						if (ImGui::Button(rlbl.c_str())) {
							std::shared_ptr<Component> removedComp;
							for (auto &c : m_board->Components()) if (c->original_name == oname) { removedComp = c; break; }
							std::vector<std::shared_ptr<Pin>> removedPins;
							for (auto &p : m_board->Pins())
								if (p->component && p->component->original_name == oname) removedPins.push_back(p);
							BoardState::UserComponent ucSnapshot;
							std::vector<BoardState::UserComponentPin> ucpSnapshot;
							BoardState::UserBGA bgaSnapshot;
							for (auto &p : m_boardState.userComponentPins) if (p.comp_name == oname) ucpSnapshot.push_back(p);
							if (isUserComp) {
								for (auto &uc : m_boardState.userComponents) if (uc.name == oname) { ucSnapshot = uc; break; }
								m_boardState.RemoveUserComponent(oname);
							}
							if (isUserBGA) {
								for (auto &b : m_boardState.userBGAs) if (b.name == oname) { bgaSnapshot = b; break; }
								m_boardState.RemoveUserBGA(oname);
							}
							if (isUserComp || isUserBGA) {
								m_boardState.RemoveAllUserComponentPins(oname);
							}
							if (isUserBGA || isUserComp) {
								auto &pins = m_board->Pins();
								pins.erase(std::remove_if(pins.begin(), pins.end(),
								    [&](const std::shared_ptr<Pin> &p) {
									    return p->component && p->component->original_name == oname;
								    }), pins.end());
							}
							auto &comps = m_board->Components();
							comps.erase(std::remove_if(comps.begin(), comps.end(),
							    [&](const std::shared_ptr<Component> &c) { return c->original_name == oname; }), comps.end());
							m_partHighlighted.erase(std::remove_if(m_partHighlighted.begin(), m_partHighlighted.end(),
							    [&](const std::shared_ptr<Component> &c) { return c->original_name == oname; }), m_partHighlighted.end());
							searcher.setParts(m_board->Components());
							std::vector<std::string> pnames;
							for (auto &p : m_board->Components()) pnames.push_back(p->name);
							scparts.setDictionary(pnames);
							if (removedComp) {
								bool wasUserComp = isUserComp, wasUserBGA = isUserBGA;
								PushUndo("Remove " + removedComp->name,
								    [this, removedComp, removedPins, wasUserComp, wasUserBGA, ucSnapshot, ucpSnapshot, bgaSnapshot]() {
									    if (wasUserComp) m_boardState.AddUserComponent(ucSnapshot);
									    if (wasUserBGA)  m_boardState.AddUserBGA(bgaSnapshot);
									    for (auto &p : ucpSnapshot) m_boardState.AddUserComponentPin(p);
									    m_board->Components().push_back(removedComp);
									    for (auto &p : removedPins) m_board->Pins().push_back(p);
									    searcher.setParts(m_board->Components());
									    std::vector<std::string> pn; for (auto &p : m_board->Components()) pn.push_back(p->name);
									    scparts.setDictionary(pn);
									    m_needsRedraw = true;
								    },
								    [this, oname, wasUserComp, wasUserBGA]() {
									    if (wasUserComp) m_boardState.RemoveUserComponent(oname);
									    if (wasUserBGA)  m_boardState.RemoveUserBGA(oname);
									    if (wasUserComp || wasUserBGA) m_boardState.RemoveAllUserComponentPins(oname);
									    auto &pins = m_board->Pins();
									    pins.erase(std::remove_if(pins.begin(), pins.end(), [&](auto &p){ return p->component && p->component->original_name == oname; }), pins.end());
									    auto &comps2 = m_board->Components();
									    comps2.erase(std::remove_if(comps2.begin(), comps2.end(), [&](auto &c){ return c->original_name == oname; }), comps2.end());
									    m_partHighlighted.erase(std::remove_if(m_partHighlighted.begin(), m_partHighlighted.end(), [&](auto &c){ return c->original_name == oname; }), m_partHighlighted.end());
									    searcher.setParts(m_board->Components());
									    std::vector<std::string> pn; for (auto &p : m_board->Components()) pn.push_back(p->name);
									    scparts.setDictionary(pn);
									    m_needsRedraw = true;
								    });
							}
							m_needsRedraw = true; contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
				}
			}

			// ── NET ─────────────────────────────────────────────────────
			if (s_ctxNet && !net.empty()) {
				ImGui::Separator();
				ImGui::TextColored(ImVec4(0.6f, 1.0f, 0.7f, 1.0f), "Net: %s", net.c_str());

				std::string lbl = "Rename Net";
				if (ImGui::Button(lbl.c_str())) {
					m_renameType     = "net";
					m_renameOriginal = s_ctxNet->original_name;
					strncpy(m_renameBuf, s_ctxNet->name.c_str(), sizeof(m_renameBuf) - 1);
					m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
					m_showRenameDialog = true;
					contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
					ImGui::CloseCurrentPopup();
				}
				{
					const char *cb = ImGui::GetClipboardText();
					if (cb && cb[0]) {
						ImGui::SameLine();
						std::string pblbl = std::string("\"") + cb + "\"##cbnet";
						if (ImGui::SmallButton(pblbl.c_str())) {
							std::string original = s_ctxNet->original_name;
							std::string oldName = s_ctxNet->name;
							std::string newName = cb;
							auto absorbed = DoRenameNet(original, newName);
							PushUndo("Rename net " + oldName + " -> " + newName,
							    [this, original, oldName, absorbed]() { UndoRenameNet(original, oldName, absorbed); },
							    [this, original, newName]() { DoRenameNet(original, newName); });
							m_needsRedraw = true; contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
				}
				{
					auto it = m_boardState.netVoltages.find(s_ctxNet->original_name);
					bool has_voltage = (it != m_boardState.netVoltages.end()) &&
					                   (it->second.has_expected || it->second.has_actual);
					std::string vlbl = has_voltage ? "Edit voltage" : "Set voltage";
					if (ImGui::Button(vlbl.c_str())) {
						m_voltageDialogNetOriginal = s_ctxNet->original_name;
						m_voltageDialogNetDisplay  = s_ctxNet->name;
						if (it != m_boardState.netVoltages.end()) {
							if (it->second.has_expected)
								snprintf(m_voltageExpectedBuf, sizeof(m_voltageExpectedBuf), "%g", it->second.expected);
							else m_voltageExpectedBuf[0] = '\0';
							if (it->second.has_actual)
								snprintf(m_voltageActualBuf, sizeof(m_voltageActualBuf), "%g", it->second.actual);
							else m_voltageActualBuf[0] = '\0';
						} else {
							m_voltageExpectedBuf[0] = '\0';
							m_voltageActualBuf[0]   = '\0';
						}
						m_showVoltageDialog = true; contextbufnew[0] = 0;
						m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
				}
			}

			// ── PIN ─────────────────────────────────────────────────────
			if (has_pin_ctx && s_ctxPin && s_ctxComp && !pin.empty() && !pin_original_num.empty()) {
				ImGui::Separator();
				ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.5f, 1.0f), "Pin: %s", pin.c_str());

				// Pin net change
				{
					static char net_change_buf[256] = "";
					static std::vector<std::string> s_recentPinNetNames;
					if (ImGui::IsWindowAppearing())
						strncpy(net_change_buf, net.c_str(), sizeof(net_change_buf) - 1);
					ImGui::Text("Net:");
					ImGui::SameLine();
					ImGui::SetNextItemWidth(140);
					ImGui::InputText("##pinnetinput", net_change_buf, sizeof(net_change_buf));
					// Quick access: last few names used, so a repeated label doesn't need
					// retyping on the on-screen keyboard. Clicking one only fills the
					// textbox -- it doesn't assign the net or close the popover.
					for (size_t i = 0; i < s_recentPinNetNames.size() && i < 3; ++i) {
						ImGui::SameLine();
						ImGui::PushID((int)i);
						if (ImGui::SmallButton(s_recentPinNetNames[i].c_str())) {
							strncpy(net_change_buf, s_recentPinNetNames[i].c_str(), sizeof(net_change_buf) - 1);
							net_change_buf[sizeof(net_change_buf) - 1] = '\0';
						}
						ImGui::PopID();
					}
					ImGui::SameLine();
					if (ImGui::Button("Set##setpinnet")) {
						std::string target_orig;
						for (auto &n : m_board->Nets()) {
							if (n->name == net_change_buf || n->original_name == net_change_buf) {
								target_orig = n->original_name; break;
							}
						}
						// If not found, use the typed string as a new net name
						if (target_orig.empty()) target_orig = net_change_buf;
						if (!target_orig.empty()) {
							PushPinNetUndo(s_ctxComp->original_name, pin_original_num, target_orig);
							DoSetPinNet(s_ctxComp->original_name, pin_original_num, target_orig);

							std::string typed = net_change_buf;
							auto dup = std::find(s_recentPinNetNames.begin(), s_recentPinNetNames.end(), typed);
							if (dup != s_recentPinNetNames.end()) s_recentPinNetNames.erase(dup);
							s_recentPinNetNames.insert(s_recentPinNetNames.begin(), typed);
							if (s_recentPinNetNames.size() > 3) s_recentPinNetNames.resize(3);
						}
						contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					ImGui::SameLine();
					if (ImGui::Button("GND##pinnetgnd")) {
						std::string gnd_orig;
						for (auto &n : m_board->Nets()) {
							if (n->is_ground) { gnd_orig = n->original_name; break; }
						}
						if (!gnd_orig.empty()) {
							PushPinNetUndo(s_ctxComp->original_name, pin_original_num, gnd_orig);
							DoSetPinNet(s_ctxComp->original_name, pin_original_num, gnd_orig);
							m_needsRedraw = true; contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
					if (s_ctxNet) {
						ImGui::SameLine();
						if (ImGui::Button("Rename Net##frompin")) {
							m_renameType     = "net";
							m_renameOriginal = s_ctxNet->original_name;
							strncpy(m_renameBuf, s_ctxNet->name.c_str(), sizeof(m_renameBuf) - 1);
							m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
							m_showRenameDialog = true;
							contextbufnew[0] = 0; m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
				}

				// Per-pin empty/DNP
				{
					std::string pin_key = s_ctxComp->original_name + ":" + pin_original_num;
					bool pin_is_empty   = m_boardState.pinEmpty.count(pin_key) > 0;
					std::string pelbl   = pin_is_empty ? "Mark pin as POPULATED" : "Mark pin as EMPTY";
					std::string compOrig = s_ctxComp->original_name;

					// A DNP/empty pin has no functional connection -- detach it from its
					// current net (if any) and return that net's original_name so undo can
					// restore it. Also clears any persisted net override so the pin doesn't
					// come back connected after a reload.
					auto detachPinNet = [this](const std::string &compOriginal, const std::string &pinOriginal) -> std::string {
						std::string oldNetOriginal;
						for (auto &pin : m_board->Pins()) {
							if (!pin->component || pin->component->original_name != compOriginal) continue;
							if (pin->original_number != pinOriginal) continue;
							if (pin->net) {
								oldNetOriginal = pin->net->original_name;
								auto &npins = pin->net->pins;
								npins.erase(std::remove(npins.begin(), npins.end(), pin), npins.end());
								pin->net = nullptr;
							}
							break;
						}
						m_boardState.RemovePinNet(compOriginal, pinOriginal);
						return oldNetOriginal;
					};
					auto markPinEmpty = [this, detachPinNet](const std::string &compOriginal, const std::string &pinOriginal) {
						detachPinNet(compOriginal, pinOriginal);
						m_boardState.SetPinEmpty(compOriginal, pinOriginal);
					};
					auto pushPinEmptyUndo = [this, markPinEmpty](const std::string &compOriginal, const std::string &pinOriginal, bool wasEmpty, const std::string &oldNetOriginal) {
						PushUndo(wasEmpty ? "Unmark pin empty: " + pinOriginal : "Mark pin empty: " + pinOriginal,
						    [this, compOriginal, pinOriginal, wasEmpty, oldNetOriginal, markPinEmpty]() {
							    if (wasEmpty) {
								    markPinEmpty(compOriginal, pinOriginal);
							    } else {
								    m_boardState.RemovePinEmpty(compOriginal, pinOriginal);
								    if (!oldNetOriginal.empty()) DoSetPinNet(compOriginal, pinOriginal, oldNetOriginal);
							    }
						    },
						    [this, compOriginal, pinOriginal, wasEmpty, markPinEmpty]() {
							    if (wasEmpty) m_boardState.RemovePinEmpty(compOriginal, pinOriginal);
							    else          markPinEmpty(compOriginal, pinOriginal);
						    });
					};
					if (ImGui::Button(pelbl.c_str())) {
						std::string oldNetOriginal;
						if (pin_is_empty) {
							m_boardState.RemovePinEmpty(compOrig, pin_original_num);
						} else {
							oldNetOriginal = detachPinNet(compOrig, pin_original_num);
							m_boardState.SetPinEmpty(compOrig, pin_original_num);
						}
						pushPinEmptyUndo(compOrig, pin_original_num, pin_is_empty, oldNetOriginal);
						m_needsRedraw = true; contextbufnew[0] = 0;
						m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					if (!pin_is_empty) {
						ImGui::SameLine();
						if (ImGui::SmallButton("DNP##pindq")) {
							std::string oldNetOriginal = detachPinNet(compOrig, pin_original_num);
							m_boardState.SetPinEmpty(compOrig, pin_original_num);
							pushPinEmptyUndo(compOrig, pin_original_num, false, oldNetOriginal);
							m_needsRedraw = true; contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
				}

				// Rename pin
				{
					if (ImGui::Button("Rename pin")) {
						m_renameType            = "pin";
						m_renameOriginal        = pin_original_num;
						m_renamePinCompOriginal = s_ctxComp->original_name;
						strncpy(m_renameBuf, pin_num.c_str(), sizeof(m_renameBuf) - 1);
						m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
						m_showRenameDialog = true; contextbufnew[0] = 0;
						m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
					ImGui::SameLine();
					if (ImGui::Button("Set Function##ctxpinfunction")) {
						m_renameType            = "pinfunction";
						m_renameOriginal        = pin_original_num;
						m_renamePinCompOriginal = s_ctxComp->original_name;
						std::string existingFunc;
						auto pfit = m_boardState.pinFunctions.find(s_ctxComp->original_name + ":" + pin_original_num);
						if (pfit != m_boardState.pinFunctions.end()) existingFunc = pfit->second;
						strncpy(m_renameBuf, existingFunc.c_str(), sizeof(m_renameBuf) - 1);
						m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
						m_showRenameDialog = true; contextbufnew[0] = 0;
						m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
				}

				// Delete pin (any component -- board-file or user-added; persists across reload)
				{
					ImGui::SameLine();
					if (ImGui::Button("Delete Pin##ctxdeletepin")) {
						std::shared_ptr<Pin> removedPin;
						for (auto &p : m_board->Pins()) if (p.get() == s_ctxPin) { removedPin = p; break; }
						std::shared_ptr<Component> ownerComp;
						for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { ownerComp = c; break; }
						if (removedPin && ownerComp) {
							std::shared_ptr<Net> ownerNet;
							if (removedPin->net) {
								for (auto &n : m_board->Nets()) if (n.get() == removedPin->net) { ownerNet = n; break; }
							}
							std::string compOriginal = ownerComp->original_name;
							std::string pinOriginal  = pin_original_num;

							auto doDelete = [this, removedPin, ownerComp, ownerNet, compOriginal, pinOriginal]() {
								auto &pins = m_board->Pins();
								pins.erase(std::remove(pins.begin(), pins.end(), removedPin), pins.end());
								auto &cp = ownerComp->pins;
								cp.erase(std::remove(cp.begin(), cp.end(), removedPin), cp.end());
								if (ownerNet) {
									auto &npins = ownerNet->pins;
									npins.erase(std::remove(npins.begin(), npins.end(), removedPin), npins.end());
								}
								removedPin->net = nullptr;
								m_boardState.SetPinDeleted(compOriginal, pinOriginal);
								m_needsRedraw = true;
							};
							auto doRestore = [this, removedPin, ownerComp, ownerNet, compOriginal, pinOriginal]() {
								m_boardState.RemovePinDeleted(compOriginal, pinOriginal);
								ownerComp->pins.push_back(removedPin);
								m_board->Pins().push_back(removedPin);
								if (ownerNet) {
									ownerNet->pins.push_back(removedPin);
									removedPin->net = ownerNet.get();
								}
								m_needsRedraw = true;
							};
							doDelete();
							PushUndo("Delete pin " + pinOriginal + " from " + ownerComp->name, doRestore, doDelete);
						}
						m_needsRedraw = true; contextbufnew[0] = 0;
						m_annotationnew_retain = false; m_annotationedit_retain = false;
						ImGui::CloseCurrentPopup();
					}
				}

				// Remove pad (user-placed components only)
				{
					bool pinIsUserComp = std::any_of(m_boardState.userComponents.begin(), m_boardState.userComponents.end(),
					    [&](const BoardState::UserComponent &uc) { return uc.name == s_ctxComp->original_name; });
					if (pinIsUserComp) {
						ImGui::SameLine();
						if (ImGui::Button("Move Pad##ctxmovepad")) {
							for (auto &p : m_board->Pins()) {
								if (p.get() == s_ctxPin) { m_padMoving = p; break; }
							}
							for (auto &c : m_board->Components()) {
								if (c.get() == s_ctxComp) { m_padMoveComp = c; break; }
							}
							if (m_padMoving && m_padMoveComp) m_padMoveActive = true;
							m_needsRedraw = true;
							ImGui::CloseCurrentPopup();
						}
						ImGui::SameLine();
						if (ImGui::Button("Remove Pad##ctxremovepad")) {
							std::shared_ptr<Pin> removedPin;
							for (auto &p : m_board->Pins()) if (p.get() == s_ctxPin) { removedPin = p; break; }
							std::shared_ptr<Component> ownerComp;
							for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { ownerComp = c; break; }
							BoardState::UserComponentPin ucpSnapshot;
							for (auto &p : m_boardState.userComponentPins)
								if (p.comp_name == s_ctxComp->original_name && p.number == pin_original_num) { ucpSnapshot = p; break; }

							auto &boardPins = m_board->Pins();
							boardPins.erase(std::remove_if(boardPins.begin(), boardPins.end(),
							    [&](const std::shared_ptr<Pin> &p) { return p.get() == s_ctxPin; }), boardPins.end());
							if (ownerComp) {
								auto &cp = ownerComp->pins;
								cp.erase(std::remove_if(cp.begin(), cp.end(),
								    [&](const std::shared_ptr<Pin> &p) { return p.get() == s_ctxPin; }), cp.end());
							}
							m_boardState.RemoveUserComponentPin(s_ctxComp->original_name, pin_original_num);

							if (removedPin && ownerComp) {
								PushUndo("Remove pad " + pin_original_num + " from " + ownerComp->name,
								    [this, removedPin, ownerComp, ucpSnapshot]() {
									    m_boardState.AddUserComponentPin(ucpSnapshot);
									    ownerComp->pins.push_back(removedPin);
									    m_board->Pins().push_back(removedPin);
									    m_needsRedraw = true;
								    },
								    [this, removedPin, ownerComp]() {
									    auto &pins = m_board->Pins();
									    pins.erase(std::remove(pins.begin(), pins.end(), removedPin), pins.end());
									    auto &cp = ownerComp->pins;
									    cp.erase(std::remove(cp.begin(), cp.end(), removedPin), cp.end());
									    m_boardState.RemoveUserComponentPin(ownerComp->original_name, removedPin->original_number);
									    m_needsRedraw = true;
								    });
							}
							m_needsRedraw = true; contextbufnew[0] = 0;
							m_annotationnew_retain = false; m_annotationedit_retain = false;
							ImGui::CloseCurrentPopup();
						}
					}
				}

			}

			// ── ANNOTATION ──────────────────────────────────────────────
			{
				ImGui::Separator();
				if (m_annotation_clicked_id >= 0) {
					if (m_annotationedit_retain || (m_annotation_clicked_id >= 0)) {
						Annotation ann = m_annotations.annotations[m_annotation_clicked_id];
						if (!m_annotationedit_retain) {
							snprintf(contextbuf, sizeof(contextbuf), "%s", ann.note.c_str());
							m_annotationedit_retain = true;
							m_annotationnew_retain  = false;
						}
						ImGui::Text("%c(%0.0f,%0.0f) %s, %s%c%s%c",
						            m_current_side ? 'B' : 'T', tx, ty,
						            ann.net.c_str(), ann.part.c_str(),
						            ann.part.size() && ann.pin.size() ? '[' : ' ',
						            ann.pin.c_str(),
						            ann.part.size() && ann.pin.size() ? ']' : ' ');
						ImGui::InputTextMultiline("##annotationedit", contextbuf, sizeof(contextbuf),
						    ImVec2(DPI(600), ImGui::GetTextLineHeight() * 4), 0, NULL, contextbuf);
						// Alignment buttons — take effect immediately without pressing Update
						ImGui::Text("Align:"); ImGui::SameLine();
						{
							int ann_id = m_annotations.annotations[m_annotation_clicked_id].id;
							if (ImGui::SmallButton("L##aln")) { m_annotations.annotations[m_annotation_clicked_id].align = 0; m_annotations.UpdateAlign(ann_id, 0); m_needsRedraw = true; }
							ImGui::SameLine();
							if (ImGui::SmallButton("C##aln")) { m_annotations.annotations[m_annotation_clicked_id].align = 1; m_annotations.UpdateAlign(ann_id, 1); m_needsRedraw = true; }
							ImGui::SameLine();
							if (ImGui::SmallButton("R##aln")) { m_annotations.annotations[m_annotation_clicked_id].align = 2; m_annotations.UpdateAlign(ann_id, 2); m_needsRedraw = true; }
						}
						if (ImGui::Button("Update##1") || keybindings.isPressed("Validate")) {
							m_annotationedit_retain = false;
							m_annotations.Update(m_annotations.annotations[m_annotation_clicked_id].id, contextbuf);
							m_annotations.GenerateList();
							m_needsRedraw = true;
							ImGui::CloseCurrentPopup();
						}
						ImGui::SameLine();
						if (ImGui::Button("Cancel##1")) {
							ImGui::CloseCurrentPopup();
							m_annotationnew_retain = false;
						}
					}
				}
				if ((m_annotation_clicked_id < 0) && (m_annotationnew_retain == false)) {
					ImGui::Text("%c(%0.0f,%0.0f) %s %s%c%s%c",
					            m_current_side ? 'B' : 'T', tx, ty,
					            net.c_str(), partn.c_str(),
					            partn.empty() || pin.empty() ? ' ' : '[',
					            pin.c_str(),
					            partn.empty() || pin.empty() ? ' ' : ']');
				}
				if (!m_annotationnew_retain && m_annotation_clicked_id < 0) {
					if (ImGui::Button("New annotation##1")) {
						contextbufnew[0]        = 0;
						m_annotationnew_retain  = true;
						m_annotation_clicked_id = -1;
						m_annotationedit_retain = false;
					} else {
						ImGui::SameLine();
					}
				}
				if (m_annotationnew_retain) {
					ImGui::InputTextMultiline("##annotationnew", contextbufnew, sizeof(contextbufnew),
					    ImVec2(DPI(600), ImGui::GetTextLineHeight() * 4), 0, NULL, contextbufnew);
					if (ImGui::Button("Apply##1") || keybindings.isPressed("Validate")) {
						m_annotationnew_retain = false;
						// Default label position: 80 screen-pixels up-right in board space
						double lx = tx + 80.0 / m_scale;
						double ly = ty + 80.0 / m_scale;
						m_annotations.Add(m_current_side, tx, ty, lx, ly, 1, net.c_str(), partn.c_str(), pin.c_str(), contextbufnew);
						m_annotations.GenerateList();
						m_needsRedraw = true;
						ImGui::CloseCurrentPopup();
					}
				}
				if ((m_annotation_clicked_id >= 0) && (ImGui::Button("Remove"))) {
					m_annotations.Remove(m_annotations.annotations[m_annotation_clicked_id].id);
					m_annotations.GenerateList();
					m_needsRedraw = true;
					ImGui::CloseCurrentPopup();
				}
			}

			// the position.
		}

		ImGui::SameLine();
		if (ImGui::Button("Cancel##2") || keybindings.isPressed("CloseDialog")) {
			m_annotationnew_retain  = false;
			m_annotationedit_retain = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	ImGui::PopStyleVar();

	/** if the dialog was closed by using the (X) icon **/
	if (!dummy) {
		m_annotationnew_retain  = false;
		m_annotationedit_retain = false;
	}
}
