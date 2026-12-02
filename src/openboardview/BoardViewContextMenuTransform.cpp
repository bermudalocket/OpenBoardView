#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "annotations.h"
#include "ComponentTypes.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <array>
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
		std::array<ImVec2, 4> outline;
		std::vector<ImVec2> hull;
		std::vector<Point> pinPositions;
		std::vector<float> pinDiameters;
		ImVec2 centerpoint;
		ImVec2 omin;
		ImVec2 omax;
		Point p1;
		Point p2;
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

bool BoardView::DoRepairComponentOutline(const std::shared_ptr<Component> &part, float width, float height) {
	const std::string original = part->original_name;
	const auto oldGeometry = CaptureGeometry(part);
	auto saved = m_boardState.componentSizes.find(original);
	const bool hadSize = saved != m_boardState.componentSizes.end();
	const auto oldSize = hadSize ? saved->second : BoardState::ComponentSize{};
	const BoardState::ComponentSize newSize{width, height, true};

	if (!RebuildComponentOutline(*part, width, height)) return false;
	if (!m_boardState.SetComponentSize(original, newSize)) {
		RestoreGeometry(part, oldGeometry);
		return false;
	}
	const auto newGeometry = CaptureGeometry(part);
	PushUndo("Repair footprint: " + part->name,
	    [this, part, original, oldGeometry, oldSize, hadSize]() {
		    bool saved = hadSize ? m_boardState.SetComponentSize(original, oldSize)
		                         : m_boardState.RemoveComponentSize(original);
		    if (saved) RestoreGeometry(part, oldGeometry);
	    },
	    [this, part, original, newGeometry, newSize]() {
		    if (m_boardState.SetComponentSize(original, newSize)) RestoreGeometry(part, newGeometry);
	    });
	m_needsRedraw = true;
	return true;
}

void BoardView::RenderComponentTransformContextMenu(ContextMenuState &context) {
	char (&contextbufnew)[10240] = context.newAnnotationBuffer;
	Component *&s_ctxComp = context.component;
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
		auto rotateWithUndo = [this, &s_ctxComp](float angle_deg) {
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
		ImGui::SameLine();
		if (ImGui::SmallButton("Snap 90°##rotsnap")) {
			std::shared_ptr<Component> comp;
			for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { comp = c; break; }
			if (comp) {
				// Snap the component's visible long axis. The saved edit angle is only
				// an offset from the board file, whose original orientation may itself
				// be non-orthogonal.
				float currentAngle = 0.f;
				float longestEdge = 0.f;
				if (comp->outline.size() >= 2) {
					for (size_t i = 0; i < comp->outline.size(); ++i) {
						const ImVec2 &a = comp->outline[i];
						const ImVec2 &b = comp->outline[(i + 1) % comp->outline.size()];
						float dx = b.x - a.x, dy = b.y - a.y;
						float length = dx * dx + dy * dy;
						if (length > longestEdge) {
							longestEdge = length;
							currentAngle = std::atan2(dy, dx) * 180.f / (float)M_PI;
						}
					}
				} else {
					auto it = m_boardState.componentOffsets.find(comp->original_name);
					currentAngle = (it != m_boardState.componentOffsets.end()) ? it->second.angle : 0.f;
				}
				float targetAngle = std::round(currentAngle / 90.f) * 90.f;
				float adjustment = targetAngle - currentAngle;
				if (std::fabs(adjustment) > 0.001f) {
					std::string name = comp->name;
					DoRotateComponent(comp, adjustment);
					PushUndo("Snap rotation: " + name,
					    [this, comp, adjustment]() { DoRotateComponent(comp, -adjustment); },
					    [this, comp, adjustment]() { DoRotateComponent(comp, adjustment); });
				}
			}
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
		ImGui::SameLine();
		for (size_t i = 0; i < config.quickResizeButtons.size(); ++i) {
			const QuickResizeButton &q = config.quickResizeButtons[i];
			if (q.pinCount && s_ctxComp->pins.size() != static_cast<size_t>(q.pinCount)) continue;
			if (i && i % 8 != 0) ImGui::SameLine();
			std::string buttonLabel = q.label + "##quickresize" + std::to_string(i);
			if (ImGui::SmallButton(buttonLabel.c_str())) {
				std::shared_ptr<Component> comp;
				for (auto &c : m_board->Components()) if (c.get() == s_ctxComp) { comp = c; break; }
				if (comp) {
					ComponentGeometrySnapshot oldGeometry = CaptureGeometry(comp);
					auto oldSize = GeometrySize(comp);
					float oldW = oldSize.first, oldH = oldSize.second;
					float newW = q.width, newH = q.height;
					std::string name = comp->name;
					std::string original = comp->original_name;
					auto oldPackageIt = m_boardState.componentPackages.find(original);
					std::string oldPackage = oldPackageIt == m_boardState.componentPackages.end() ? "" : oldPackageIt->second;
					std::string newPackage = q.pinCount == 3 ? "SOT-23-3" : "";
					m_boardState.SetComponentPackage(original, newPackage);
					ResizeComponentTo(comp, newW, newH);
					ComponentGeometrySnapshot newGeometry = CaptureGeometry(comp);
					m_boardState.SetComponentSize(original, newW, newH);
					PushUndo("Resize " + name,
					    [this, comp, original, oldGeometry, oldW, oldH, oldPackage]() {
						    RestoreGeometry(comp, oldGeometry);
						    m_boardState.SetComponentSize(original, oldW, oldH);
						    m_boardState.SetComponentPackage(original, oldPackage);
						    m_needsRedraw = true;
					    },
					    [this, comp, original, newGeometry, newW, newH, newPackage]() {
						    RestoreGeometry(comp, newGeometry);
						    m_boardState.SetComponentSize(original, newW, newH);
						    m_boardState.SetComponentPackage(original, newPackage);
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
