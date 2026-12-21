#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "FineTune.h"
#include "LengthInputs.h"
#include "GUI/DPI.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct BoardView::FineTuneState {
	bool show = false;
	bool openRequested = false;
	std::string compOriginal;
	std::vector<std::string> selectedPins; // pin original_numbers

	// Active pin drag state
	std::string draggingPin;               // "" if not dragging
	size_t dragAnchorIdx = 0;
	bool clickedAlreadySelected = false;
	bool dragMoved = false;
	ImVec2 dragStartMouse{0.f, 0.f};
	std::vector<FineTune::PinItem> dragStartSnapshot;
	std::vector<bool> dragMovingMask;

	// Active marquee selection state
	bool marqueeActive = false;
	bool marqueeAdditive = false;
	ImVec2 marqueeStart{0.f, 0.f};
	ImVec2 marqueeEnd{0.f, 0.f};

	// Frozen view transform while dragging or box-selecting so canvas doesn't jump
	bool hasFrozenView = false;
	FineTune::ViewTransform frozenView{};

	// Interactive canvas camera
	float zoom = 1.f;
	FineTune::Vec2 panBoard{0.f, 0.f};
	bool panning = false;

	// Live pad-size drag undo snapshot
	bool sizeEditing = false;
	std::vector<BoardState::UserComponentPin> sizeEditBefore;

	// Tool parameters (persisted across dialog opens in the current session)
	float padding   = 5.f;  // mils, snap-to-edge / grid inset
	float pitch     = 20.f; // mils, respace / grid spacing
	float snapDelta = 3.f;  // mils, drag alignment-guide threshold
	int   respaceAxisIdx = 0; // 0 = Auto, 1 = Horizontal, 2 = Vertical
	bool  showVSym  = true;
	bool  showHSym  = true;
	int   gridRows   = 2;
	int   gridCols   = 10;
	float gridDiameterMils = 20.f; // full diameter in mils (= 10 mil radius, matches "Add Pad here")
	bool  replaceExistingOnGrid = false;

	// BGA/FBGA extension & JEDEC preset parameters
	int   bgaTargetRows = 0;
	int   bgaTargetCols = 0;
	bool  bgaPreserveBlanks = true;
	bool  bgaRecenterInBody = false;
	int   jedecPresetIdx = 10; // defaults to FBGA-180 (18x14) · GDDR6 / GDDR6X
	bool  jedecReplaceExisting = false;

	std::string errorMessage;
};

namespace {

BoardState::UserComponentPin MakePadRecord(const std::string &compOriginal, const Pin &pin) {
	BoardState::UserComponentPin ucp;
	ucp.comp_name = compOriginal;
	ucp.number    = pin.original_number;
	ucp.x         = pin.position.x;
	ucp.y         = pin.position.y;
	ucp.diameter  = pin.diameter;
	return ucp;
}

FineTune::Rect ComponentBodyBounds(const Component &comp) {
	if (comp.outline_done) {
		return {comp.omin.x, comp.omin.y, comp.omax.x, comp.omax.y};
	}
	if (!comp.pins.empty()) {
		FineTune::Rect r{comp.pins[0]->position.x, comp.pins[0]->position.y,
		                 comp.pins[0]->position.x, comp.pins[0]->position.y};
		for (const auto &p : comp.pins) {
			r.minX = std::min(r.minX, p->position.x - p->diameter);
			r.maxX = std::max(r.maxX, p->position.x + p->diameter);
			r.minY = std::min(r.minY, p->position.y - p->diameter);
			r.maxY = std::max(r.maxY, p->position.y + p->diameter);
		}
		return r;
	}
	return {comp.centerpoint.x - 20.f, comp.centerpoint.y - 20.f,
	        comp.centerpoint.x + 20.f, comp.centerpoint.y + 20.f};
}

std::vector<FineTune::PinItem> BuildPinItems(const Component &comp) {
	std::vector<FineTune::PinItem> items;
	items.reserve(comp.pins.size());
	for (const auto &p : comp.pins) {
		FineTune::PinItem item;
		item.originalNumber = p->original_number;
		item.displayName    = p->name;
		item.x              = p->position.x;
		item.y              = p->position.y;
		item.radius         = p->diameter;
		items.push_back(std::move(item));
	}
	return items;
}

void DrawBoardAxisGuide(ImDrawList *draw, const FineTune::ViewTransform &view,
                        int boardAxis, float coord, float span, ImU32 color, float thickness) {
	const FineTune::Vec2 a = (boardAxis == 0)
	    ? view.BoardToScreen({coord, view.viewCenter.y - span})
	    : view.BoardToScreen({view.viewCenter.x - span, coord});
	const FineTune::Vec2 b = (boardAxis == 0)
	    ? view.BoardToScreen({coord, view.viewCenter.y + span})
	    : view.BoardToScreen({view.viewCenter.x + span, coord});
	draw->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, b.y), color, thickness);
}

struct RemovedPinRecord {
	std::shared_ptr<Pin> pin;
	BoardState::UserComponentPin pad;
	std::string baseNet;
	size_t compIndex = 0;
};

} // namespace

void BoardView::OpenFineTuneDialog(const std::string &compOriginal) {
	if (!m_fineTune) m_fineTune = std::make_shared<FineTuneState>();
	auto &ft = *m_fineTune;
	ft.compOriginal = compOriginal;
	ft.selectedPins.clear();
	ft.draggingPin.clear();
	ft.dragStartSnapshot.clear();
	ft.dragMovingMask.clear();
	ft.clickedAlreadySelected = false;
	ft.dragMoved = false;
	ft.marqueeActive = false;
	ft.hasFrozenView = false;
	ft.zoom = 1.f;
	ft.panBoard = {0.f, 0.f};
	ft.panning = false;
	ft.sizeEditing = false;
	ft.sizeEditBefore.clear();
	ft.bgaTargetRows = 0;
	ft.bgaTargetCols = 0;
	ft.errorMessage.clear();
	ft.show = true;
	ft.openRequested = true;
}

void BoardView::ResetFineTuneDialog() {
	if (!m_fineTune) return;
	auto &ft = *m_fineTune;
	ft.show = false;
	ft.openRequested = false;
	ft.compOriginal.clear();
	ft.selectedPins.clear();
	ft.draggingPin.clear();
	ft.dragStartSnapshot.clear();
	ft.dragMovingMask.clear();
	ft.clickedAlreadySelected = false;
	ft.dragMoved = false;
	ft.marqueeActive = false;
	ft.hasFrozenView = false;
	ft.zoom = 1.f;
	ft.panBoard = {0.f, 0.f};
	ft.panning = false;
	ft.sizeEditing = false;
	ft.sizeEditBefore.clear();
	ft.errorMessage.clear();
}

void BoardView::FineTuneDialog(void) {
	if (!m_fineTune) return;
	auto &ft = *m_fineTune;
	if (!ft.show && !ft.openRequested) return;

	std::shared_ptr<Component> comp;
	if (m_board) {
		for (auto &c : m_board->Components()) {
			if (c->original_name == ft.compOriginal) { comp = c; break; }
		}
	}
	if (!comp) {
		ResetFineTuneDialog();
		return;
	}

	ImGuiIO &io = ImGui::GetIO();
	if (ft.openRequested) {
		ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
		                        ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		ImGui::OpenPopup("Fine-Tune Component##finetune");
		ft.openRequested = false;
	}

	auto restoreDragStart = [&]() {
		if (ft.draggingPin.empty()) return;
		for (size_t i = 0; i < comp->pins.size() && i < ft.dragStartSnapshot.size() && i < ft.dragMovingMask.size(); ++i) {
			if (!ft.dragMovingMask[i]) continue;
			comp->pins[i]->position.x = ft.dragStartSnapshot[i].x;
			comp->pins[i]->position.y = ft.dragStartSnapshot[i].y;
		}
		ft.draggingPin.clear();
		ft.dragStartSnapshot.clear();
		ft.dragMovingMask.clear();
		ft.clickedAlreadySelected = false;
		ft.dragMoved = false;
		ft.hasFrozenView = false;
		m_needsRedraw = true;
	};

	auto restoreSizeEdit = [&]() {
		if (!ft.sizeEditing) return;
		std::unordered_map<std::string, float> prevRadii;
		for (const auto &p : ft.sizeEditBefore) prevRadii[p.number] = p.diameter;
		for (auto &pin : comp->pins) {
			auto it = prevRadii.find(pin->original_number);
			if (it != prevRadii.end()) pin->diameter = it->second;
		}
		ft.sizeEditing = false;
		ft.sizeEditBefore.clear();
		m_sizeBucketsDirty = true;
		m_needsRedraw = true;
	};

	bool open = ft.show;
	if (!ImGui::BeginPopupModal("Fine-Tune Component##finetune", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
		if (!open) {
			restoreDragStart();
			restoreSizeEdit();
			ft.marqueeActive = false;
			ft.hasFrozenView = false;
			ft.panning = false;
			ft.show = false;
		}
		return;
	}
	if (!open) {
		restoreDragStart();
		restoreSizeEdit();
		ft.marqueeActive = false;
		ft.hasFrozenView = false;
		ft.panning = false;
		ft.show = false;
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	// Prune stale pin selections (e.g., after Undo/Redo)
	{
		std::unordered_set<std::string> liveNums;
		liveNums.reserve(comp->pins.size());
		for (const auto &p : comp->pins) liveNums.insert(p->original_number);
		ft.selectedPins.erase(std::remove_if(ft.selectedPins.begin(), ft.selectedPins.end(),
		    [&](const std::string &num) { return liveNums.count(num) == 0; }), ft.selectedPins.end());
		if (!ft.draggingPin.empty() && liveNums.count(ft.draggingPin) == 0) {
			ft.draggingPin.clear();
			ft.dragStartSnapshot.clear();
			ft.dragMovingMask.clear();
			ft.hasFrozenView = false;
		}
	}

	const bool isUserBGA = std::any_of(m_boardState.userBGAs.begin(), m_boardState.userBGAs.end(),
	    [&](const BoardState::UserBGA &b) { return b.name == comp->original_name; });

	auto isSelected = [&](const std::string &num) {
		return std::find(ft.selectedPins.begin(), ft.selectedPins.end(), num) != ft.selectedPins.end();
	};

	auto selectedIndices = [&]() {
		std::vector<size_t> idxs;
		idxs.reserve(ft.selectedPins.size());
		for (size_t i = 0; i < comp->pins.size(); ++i) {
			if (isSelected(comp->pins[i]->original_number)) idxs.push_back(i);
		}
		return idxs;
	};

	auto commitPinUpdates = [&](const std::vector<BoardState::UserComponentPin> &beforePads,
	                            const std::vector<BoardState::UserComponentPin> &afterPads,
	                            const std::string &label) -> bool {
		if (beforePads.empty() || beforePads.size() != afterPads.size()) return false;
		bool anyDiff = false;
		for (size_t i = 0; i < beforePads.size(); ++i) {
			if (std::fabs(beforePads[i].x - afterPads[i].x) > 1e-4f ||
			    std::fabs(beforePads[i].y - afterPads[i].y) > 1e-4f ||
			    std::fabs(beforePads[i].diameter - afterPads[i].diameter) > 1e-4f) {
				anyDiff = true;
				break;
			}
		}
		if (!anyDiff) return true;

		auto applyPads = [this, comp](const std::vector<BoardState::UserComponentPin> &pads) -> bool {
			if (!m_boardState.UpsertUserComponentPins(pads)) return false;
			std::unordered_map<std::string, const BoardState::UserComponentPin *> byNum;
			byNum.reserve(pads.size());
			for (const auto &p : pads) byNum[p.number] = &p;
			for (auto &pin : comp->pins) {
				auto it = byNum.find(pin->original_number);
				if (it == byNum.end()) continue;
				pin->position.x = it->second->x;
				pin->position.y = it->second->y;
				pin->diameter   = it->second->diameter;
			}
			m_sizeBucketsDirty = true;
			m_needsRedraw = true;
			return true;
		};

		if (!applyPads(afterPads)) {
			// Roll back any live in-memory edits so UI stays consistent with persisted state
			std::unordered_map<std::string, const BoardState::UserComponentPin *> byNum;
			for (const auto &p : beforePads) byNum[p.number] = &p;
			for (auto &pin : comp->pins) {
				auto it = byNum.find(pin->original_number);
				if (it == byNum.end()) continue;
				pin->position.x = it->second->x;
				pin->position.y = it->second->y;
				pin->diameter   = it->second->diameter;
			}
			ft.errorMessage = "Could not save pin changes (database may be read-only).";
			m_needsRedraw = true;
			return false;
		}
		ft.errorMessage.clear();
		PushCheckedUndo(label,
		    [applyPads, beforePads]() { return applyPads(beforePads); },
		    [applyPads, afterPads]() { return applyPads(afterPads); });
		return true;
	};

	auto deleteSelectedPins = [&]() {
		if (ft.selectedPins.empty()) return;
		std::unordered_set<std::string> targetSet(ft.selectedPins.begin(), ft.selectedPins.end());
		std::vector<RemovedPinRecord> removed;
		std::vector<std::string> numbers;
		std::vector<BoardState::UserComponentPin> savedPads;
		for (size_t i = 0; i < comp->pins.size(); ++i) {
			const auto &p = comp->pins[i];
			if (!targetSet.count(p->original_number)) continue;
			RemovedPinRecord rec;
			rec.pin = p;
			rec.pad = MakePadRecord(comp->original_name, *p);
			rec.baseNet = p->has_revision_net ? p->board_net_before_revision
			                                  : (p->net ? p->net->original_name : std::string{});
			rec.compIndex = i;
			numbers.push_back(p->original_number);
			savedPads.push_back(rec.pad);
			removed.push_back(std::move(rec));
		}
		if (removed.empty()) return;
		if (isUserBGA && removed.size() >= comp->pins.size()) {
			ft.errorMessage = "A BGA must keep at least one pin (otherwise it regenerates on reload).";
			return;
		}

		auto applyDelete = [this, comp, removed, numbers]() -> bool {
			if (!m_boardState.RemoveUserComponentPins(comp->original_name, numbers)) return false;
			std::unordered_set<const Pin *> ptrSet;
			ptrSet.reserve(removed.size());
			for (const auto &rec : removed) {
				ptrSet.insert(rec.pin.get());
				RemovePinFromNet(rec.pin);
				rec.pin->net = nullptr;
				if (m_pinSelected == rec.pin) m_pinSelected.reset();
				if (currentlyHoveredPin == rec.pin) currentlyHoveredPin.reset();
				if (m_pinHighlightedHovered == rec.pin) m_pinHighlightedHovered.reset();
			}
			auto &cpins = comp->pins;
			cpins.erase(std::remove_if(cpins.begin(), cpins.end(),
			    [&](const std::shared_ptr<Pin> &p) { return ptrSet.count(p.get()) != 0; }), cpins.end());
			auto &bpins = m_board->Pins();
			bpins.erase(std::remove_if(bpins.begin(), bpins.end(),
			    [&](const std::shared_ptr<Pin> &p) { return ptrSet.count(p.get()) != 0; }), bpins.end());
			m_pinHighlighted.erase(std::remove_if(m_pinHighlighted.begin(), m_pinHighlighted.end(),
			    [&](const std::shared_ptr<Pin> &p) { return ptrSet.count(p.get()) != 0; }), m_pinHighlighted.end());
			m_sizeBucketsDirty = true;
			m_needsRedraw = true;
			RefreshNetSearch();
			return true;
		};

		auto applyRestore = [this, comp, removed, savedPads]() -> bool {
			if (!m_boardState.UpsertUserComponentPins(savedPads)) return false;
			for (const auto &rec : removed) {
				if (std::find(comp->pins.begin(), comp->pins.end(), rec.pin) == comp->pins.end()) {
					const size_t pos = std::min(rec.compIndex, comp->pins.size());
					comp->pins.insert(comp->pins.begin() + static_cast<std::ptrdiff_t>(pos), rec.pin);
				}
				if (std::find(m_board->Pins().begin(), m_board->Pins().end(), rec.pin) == m_board->Pins().end()) {
					m_board->Pins().push_back(rec.pin);
				}
				AssignPinNet(rec.pin, rec.baseNet);
			}
			m_sizeBucketsDirty = true;
			m_needsRedraw = true;
			RefreshRevisionPinNets();
			return true;
		};

		if (!applyDelete()) {
			ft.errorMessage = "Could not delete selected pins (database may be read-only).";
			return;
		}
		ft.errorMessage.clear();
		ft.selectedPins.clear();
		ft.draggingPin.clear();
		ft.hasFrozenView = false;
		const std::string label = "Fine-tune: delete " + std::to_string(removed.size()) +
		                          (removed.size() == 1 ? " pin on " : " pins on ") + comp->name;
		PushCheckedUndo(label, applyRestore, applyDelete);
	};

	// Keyboard shortcuts inside the modal when not typing or mid-drag
	const bool modalIdle = !io.WantTextInput && ft.draggingPin.empty() && !ft.marqueeActive && !ft.sizeEditing;
	if (modalIdle) {
		if (keybindings.isPressed("Redo") && !m_redoStack.empty()) {
			Redo();
			ft.errorMessage.clear();
		} else if (keybindings.isPressed("Undo") && !m_undoStack.empty()) {
			Undo();
			ft.errorMessage.clear();
		} else if ((io.KeyCtrl || io.KeySuper) && ImGui::IsKeyPressed(ImGuiKey_A)) {
			ft.selectedPins.clear();
			for (const auto &p : comp->pins) ft.selectedPins.push_back(p->original_number);
		} else if ((ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) &&
		           !ft.selectedPins.empty()) {
			deleteSelectedPins();
		}
	}

	// ── Header bar ────────────────────────────────────────────────
	{
		const char *sideLabel = (comp->board_side == kBoardSideBottom) ? "Bottom"
		                      : (comp->board_side == kBoardSideTop)    ? "Top"
		                                                               : "Both";
		ImGui::Text("Component: %s  (%zu pin%s · %s side)",
		            comp->name.c_str(), comp->pins.size(), comp->pins.size() == 1 ? "" : "s", sideLabel);
		ImGui::SameLine(0.f, DPIF(16.f));
		ImGui::BeginDisabled(m_undoStack.empty() || !ft.draggingPin.empty());
		if (ImGui::SmallButton("Undo##ftundo")) {
			Undo();
			ft.errorMessage.clear();
		}
		if (!m_undoStack.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
			ImGui::SetTooltip("Undo: %s", m_undoStack.back().label.c_str());
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(m_redoStack.empty() || !ft.draggingPin.empty());
		if (ImGui::SmallButton("Redo##ftredo")) {
			Redo();
			ft.errorMessage.clear();
		}
		if (!m_redoStack.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
			ImGui::SetTooltip("Redo: %s", m_redoStack.back().label.c_str());
		}
		ImGui::EndDisabled();
		if (!ft.errorMessage.empty()) {
			ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.35f, 1.0f), "%s", ft.errorMessage.c_str());
		}
		ImGui::Separator();
	}

	// ── Two-column layout: Preview canvas (left) + Controls (right) ──
	const float maxCanvas = std::max(DPIF(240.f), std::min(io.DisplaySize.x * 0.55f, io.DisplaySize.y - DPIF(170.f)));
	const float canvasSide = std::min(DPIF(420.f), maxCanvas);
	const ImVec2 canvasSize(canvasSide, canvasSide);
	const float controlsWidth = DPIF(290.f);

	const FineTune::Rect bodyBounds = ComponentBodyBounds(*comp);
	const FineTune::Vec2 bodyCenter{comp->centerpoint.x, comp->centerpoint.y};
	std::vector<FineTune::PinItem> pinItems = BuildPinItems(*comp);
	bool escapeConsumed = false;

	// Cancel an active drag or marquee immediately on Escape before drawing this frame.
	if (!io.WantTextInput && keybindings.isPressed("CloseDialog")) {
		if (!ft.draggingPin.empty()) {
			restoreDragStart();
			pinItems = BuildPinItems(*comp);
			escapeConsumed = true;
		} else if (ft.marqueeActive) {
			ft.marqueeActive = false;
			ft.hasFrozenView = false;
			escapeConsumed = true;
		}
	}

	// ── Left column: Interactive Preview Canvas ───────────────────
	ImGui::BeginGroup();
	{
		ImGui::InvisibleButton("##finetunecanvas", canvasSize,
		    ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
		const bool canvasHovered = ImGui::IsItemHovered();
		const ImVec2 canvasOrigin = ImGui::GetItemRectMin();
		const ImVec2 canvasMax    = ImGui::GetItemRectMax();
		const ImVec2 mouse        = ImGui::GetMousePos();
		ImDrawList *draw          = ImGui::GetWindowDrawList();

		FineTune::ViewTransform view = ft.hasFrozenView
		    ? ft.frozenView
		    : FineTune::ViewTransform::Fit(bodyBounds, pinItems,
		                                   {canvasOrigin.x, canvasOrigin.y},
		                                   {canvasSize.x, canvasSize.y},
		                                   m_current_side, m_rotation, ft.zoom, ft.panBoard);
		view.canvasOrigin = {canvasOrigin.x, canvasOrigin.y};
		view.canvasSize   = {canvasSize.x, canvasSize.y};

		// Mouse wheel zoom toward cursor
		if (canvasHovered && io.MouseWheel != 0.f && ft.draggingPin.empty() && !ft.marqueeActive) {
			const float factor = std::pow(1.18f, io.MouseWheel);
			FineTune::ViewTransform::ZoomAt(view, {mouse.x, mouse.y}, ft.zoom * factor, ft.zoom, ft.panBoard);
			view = FineTune::ViewTransform::Fit(bodyBounds, pinItems,
			                                    {canvasOrigin.x, canvasOrigin.y},
			                                    {canvasSize.x, canvasSize.y},
			                                    m_current_side, m_rotation, ft.zoom, ft.panBoard);
		}

		// Right-drag or middle-drag to pan canvas
		if (canvasHovered && ft.draggingPin.empty() && !ft.marqueeActive &&
		    (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
			ft.panning = true;
		}
		if (ft.panning) {
			if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
				const FineTune::Vec2 d = view.ScreenDeltaToBoardDelta({io.MouseDelta.x, io.MouseDelta.y});
				ft.panBoard.x -= d.x;
				ft.panBoard.y -= d.y;
				view = FineTune::ViewTransform::Fit(bodyBounds, pinItems,
				                                    {canvasOrigin.x, canvasOrigin.y},
				                                    {canvasSize.x, canvasSize.y},
				                                    m_current_side, m_rotation, ft.zoom, ft.panBoard);
			} else {
				ft.panning = false;
			}
		}

		// Left-click: pin select/drag or marquee start
		if (canvasHovered && !ft.panning && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			const int hit = FineTune::HitTestPin(pinItems, view, {mouse.x, mouse.y}, DPIF(6.f));
			if (hit >= 0) {
				const std::string &hitNum = comp->pins[static_cast<size_t>(hit)]->original_number;
				const bool alreadySel = isSelected(hitNum);
				if (io.KeyCtrl || io.KeySuper) {
					if (alreadySel)
						ft.selectedPins.erase(std::remove(ft.selectedPins.begin(), ft.selectedPins.end(), hitNum),
						                      ft.selectedPins.end());
					else
						ft.selectedPins.push_back(hitNum);
				} else {
					if (!alreadySel) ft.selectedPins.assign(1, hitNum);
					ft.clickedAlreadySelected = alreadySel;
					ft.dragMoved = false;
					ft.draggingPin = hitNum;
					ft.dragAnchorIdx = static_cast<size_t>(hit);
					ft.dragStartMouse = mouse;
					ft.dragStartSnapshot = pinItems;
					ft.dragMovingMask.assign(pinItems.size(), false);
					for (size_t i = 0; i < pinItems.size(); ++i) {
						if (i == ft.dragAnchorIdx || isSelected(pinItems[i].originalNumber))
							ft.dragMovingMask[i] = true;
					}
					ft.frozenView = view;
					ft.hasFrozenView = true;
				}
			} else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
				ft.zoom = 1.f;
				ft.panBoard = {0.f, 0.f};
			} else {
				ft.marqueeActive = true;
				ft.marqueeAdditive = io.KeyCtrl || io.KeySuper;
				ft.marqueeStart = mouse;
				ft.marqueeEnd = mouse;
				ft.frozenView = view;
				ft.hasFrozenView = true;
			}
		}

		// Active drag update / commit
		FineTune::DragSnapResult snapRes{};
		if (!ft.draggingPin.empty()) {
			if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
				const ImVec2 mouseDelta(mouse.x - ft.dragStartMouse.x, mouse.y - ft.dragStartMouse.y);
				if (mouseDelta.x * mouseDelta.x + mouseDelta.y * mouseDelta.y >= 4.f)
					ft.dragMoved = true;
				if (ft.dragMoved) {
					const FineTune::Vec2 rawDelta = view.ScreenDeltaToBoardDelta({mouseDelta.x, mouseDelta.y});
					const bool rotSwapped = (m_rotation & 1) != 0;
					const bool symBoardX = rotSwapped ? ft.showHSym : ft.showVSym;
					const bool symBoardY = rotSwapped ? ft.showVSym : ft.showHSym;
					snapRes = FineTune::SolveDragSnap(ft.dragStartSnapshot, ft.dragMovingMask, ft.dragAnchorIdx,
					                                  rawDelta, bodyCenter, ft.snapDelta,
					                                  !io.KeyAlt, symBoardX, symBoardY, io.KeyShift);
					for (size_t i = 0; i < comp->pins.size() && i < ft.dragStartSnapshot.size() && i < ft.dragMovingMask.size(); ++i) {
						if (!ft.dragMovingMask[i]) continue;
						comp->pins[i]->position.x = ft.dragStartSnapshot[i].x + snapRes.delta.x;
						comp->pins[i]->position.y = ft.dragStartSnapshot[i].y + snapRes.delta.y;
						pinItems[i].x = comp->pins[i]->position.x;
						pinItems[i].y = comp->pins[i]->position.y;
					}
					m_needsRedraw = true;
				}
			} else {
				if (ft.dragMoved) {
					std::vector<BoardState::UserComponentPin> beforePads, afterPads;
					for (size_t i = 0; i < comp->pins.size() && i < ft.dragStartSnapshot.size() && i < ft.dragMovingMask.size(); ++i) {
						if (!ft.dragMovingMask[i]) continue;
						BoardState::UserComponentPin before = MakePadRecord(comp->original_name, *comp->pins[i]);
						before.x = ft.dragStartSnapshot[i].x;
						before.y = ft.dragStartSnapshot[i].y;
						beforePads.push_back(std::move(before));
						afterPads.push_back(MakePadRecord(comp->original_name, *comp->pins[i]));
					}
					const std::string label = "Fine-tune: move " + std::to_string(afterPads.size()) +
					                          (afterPads.size() == 1 ? " pin on " : " pins on ") + comp->name;
					commitPinUpdates(beforePads, afterPads, label);
				} else if (ft.clickedAlreadySelected) {
					ft.selectedPins.assign(1, ft.draggingPin);
				}
				ft.draggingPin.clear();
				ft.dragStartSnapshot.clear();
				ft.dragMovingMask.clear();
				ft.clickedAlreadySelected = false;
				ft.dragMoved = false;
				ft.hasFrozenView = false;
			}
		}

		// Active marquee update / finish
		if (ft.marqueeActive) {
			ft.marqueeEnd = mouse;
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
				const float dx = ft.marqueeEnd.x - ft.marqueeStart.x;
				const float dy = ft.marqueeEnd.y - ft.marqueeStart.y;
				if (dx * dx + dy * dy < 9.f) {
					if (!ft.marqueeAdditive) ft.selectedPins.clear();
				} else {
					const auto hits = FineTune::PinsInScreenRect(pinItems, view,
					                                             {ft.marqueeStart.x, ft.marqueeStart.y},
					                                             {ft.marqueeEnd.x, ft.marqueeEnd.y});
					if (!ft.marqueeAdditive) ft.selectedPins.clear();
					for (size_t idx : hits) {
						const std::string &num = comp->pins[idx]->original_number;
						if (!isSelected(num)) ft.selectedPins.push_back(num);
					}
				}
				ft.marqueeActive = false;
				ft.hasFrozenView = false;
			}
		}

		// Draw canvas background, outline, guides, pins, and marquee
		draw->AddRectFilled(canvasOrigin, canvasMax, ImGui::GetColorU32(ImGuiCol_FrameBg));
		draw->AddRect(canvasOrigin, canvasMax, ImGui::GetColorU32(ImGuiCol_Border));
		draw->PushClipRect(canvasOrigin, canvasMax, true);

		const float guideSpan = std::max(canvasSize.x, canvasSize.y) / std::max(view.scale, 1e-4f) * 2.f;

		// Symmetry guides (screen vertical / horizontal through component center)
		const bool rotSwapped = (m_rotation & 1) != 0;
		const bool symBoardX = rotSwapped ? ft.showHSym : ft.showVSym;
		const bool symBoardY = rotSwapped ? ft.showVSym : ft.showHSym;
		if (symBoardX) {
			DrawBoardAxisGuide(draw, view, 0, bodyCenter.x, guideSpan, IM_COL32(255, 148, 32, 120), 1.f);
		}
		if (symBoardY) {
			DrawBoardAxisGuide(draw, view, 1, bodyCenter.y, guideSpan, IM_COL32(255, 148, 32, 120), 1.f);
		}

		// Component body outline polygon (accurate for rotated/mirrored components)
		{
			ImVec2 pts[4];
			if (comp->outline_done) {
				for (int i = 0; i < 4; ++i) {
					const FineTune::Vec2 s = view.BoardToScreen({comp->outline[i].x, comp->outline[i].y});
					pts[i] = ImVec2(s.x, s.y);
				}
			} else {
				const FineTune::Vec2 corners[4] = {
				    {bodyBounds.minX, bodyBounds.minY}, {bodyBounds.maxX, bodyBounds.minY},
				    {bodyBounds.maxX, bodyBounds.maxY}, {bodyBounds.minX, bodyBounds.maxY},
				};
				for (int i = 0; i < 4; ++i) {
					const FineTune::Vec2 s = view.BoardToScreen(corners[i]);
					pts[i] = ImVec2(s.x, s.y);
				}
			}
			draw->AddPolyline(pts, 4, IM_COL32(160, 175, 190, 220), ImDrawFlags_Closed, 1.5f);
		}

		// Active snap guides during drag
		if (snapRes.snappedX) {
			const ImU32 col = snapRes.guideX.isSymmetry ? IM_COL32(255, 200, 70, 230) : IM_COL32(0, 221, 255, 235);
			DrawBoardAxisGuide(draw, view, 0, snapRes.guideX.coord, guideSpan, col, 1.5f);
		}
		if (snapRes.snappedY) {
			const ImU32 col = snapRes.guideY.isSymmetry ? IM_COL32(255, 200, 70, 230) : IM_COL32(0, 221, 255, 235);
			DrawBoardAxisGuide(draw, view, 1, snapRes.guideY.coord, guideSpan, col, 1.5f);
		}

		const int hoveredIdx = (canvasHovered && ft.draggingPin.empty() && !ft.marqueeActive && !ft.panning)
		    ? FineTune::HitTestPin(pinItems, view, {mouse.x, mouse.y}, DPIF(6.f))
		    : -1;
		const int circleSegments = comp->pins.size() > 512 ? 8 : 16;

		for (size_t i = 0; i < comp->pins.size(); ++i) {
			const auto &p = comp->pins[i];
			const FineTune::Vec2 sp = view.BoardToScreen({p->position.x, p->position.y});
			const ImVec2 spos(sp.x, sp.y);
			const float srad = std::max(DPIF(3.f), p->diameter * view.scale);
			if (spos.x + srad < canvasOrigin.x || spos.x - srad > canvasMax.x ||
			    spos.y + srad < canvasOrigin.y || spos.y - srad > canvasMax.y)
				continue;

			const bool sel = isSelected(p->original_number);
			const bool dragged = (!ft.draggingPin.empty() && i < ft.dragMovingMask.size() && ft.dragMovingMask[i]);
			const bool hovered = (static_cast<int>(i) == hoveredIdx);

			ImU32 col = IM_COL32(204, 204, 204, 255);
			ImU32 fill = IM_COL32(204, 204, 204, 96);
			if (dragged) {
				col  = IM_COL32(0, 221, 255, 255);
				fill = IM_COL32(0, 221, 255, 115);
			} else if (sel) {
				col  = IM_COL32(64, 235, 96, 255);
				fill = IM_COL32(64, 235, 96, 105);
			} else if (hovered) {
				col  = IM_COL32(255, 220, 120, 255);
				fill = IM_COL32(255, 220, 120, 110);
			}

			draw->AddCircleFilled(spos, srad, fill, circleSegments);
			draw->AddCircle(spos, srad, col, circleSegments, dragged ? 2.2f : (sel || hovered ? 1.8f : 1.3f));

			if (srad >= DPIF(5.5f) || sel || dragged || hovered) {
				draw->AddText(ImVec2(spos.x + srad + 2.f, spos.y - ImGui::GetFontSize() * 0.5f),
				              IM_COL32(245, 245, 245, 235), p->name.c_str());
			}
		}

		if (ft.marqueeActive) {
			const ImVec2 pMin(std::min(ft.marqueeStart.x, ft.marqueeEnd.x),
			                  std::min(ft.marqueeStart.y, ft.marqueeEnd.y));
			const ImVec2 pMax(std::max(ft.marqueeStart.x, ft.marqueeEnd.x),
			                  std::max(ft.marqueeStart.y, ft.marqueeEnd.y));
			draw->AddRectFilled(pMin, pMax, IM_COL32(80, 175, 255, 45));
			draw->AddRect(pMin, pMax, IM_COL32(110, 195, 255, 210), 0.f, 0, 1.f);
		}

		draw->PopClipRect();

		if (hoveredIdx >= 0 && static_cast<size_t>(hoveredIdx) < comp->pins.size()) {
			const auto &hp = comp->pins[static_cast<size_t>(hoveredIdx)];
			const float dxMm = (hp->position.x - bodyCenter.x) * LengthInputs::MmPerMil;
			const float dyMm = (hp->position.y - bodyCenter.y) * LengthInputs::MmPerMil;
			const float diamMm = FineTune::RadiusToDiameterMm(hp->diameter);
			if (hp->net && !hp->net->name.empty()) {
				ImGui::SetTooltip("Pin %s (%s)\nOffset: %+.3f, %+.3f mm\nDiameter: %.3f mm",
				                  hp->name.c_str(), hp->net->name.c_str(), dxMm, dyMm, diamMm);
			} else {
				ImGui::SetTooltip("Pin %s\nOffset: %+.3f, %+.3f mm\nDiameter: %.3f mm",
				                  hp->name.c_str(), dxMm, dyMm, diamMm);
			}
		}

		ImGui::TextDisabled("Drag pins (Shift: axis, Alt: no snap) · Box-drag / Ctrl+click select");
		const bool viewModified = std::fabs(ft.zoom - 1.f) > 1e-3f ||
		                          std::fabs(ft.panBoard.x) > 1e-3f || std::fabs(ft.panBoard.y) > 1e-3f;
		ImGui::TextDisabled("Wheel: zoom (%.0f%%) · Right-drag: pan", ft.zoom * 100.f);
		if (viewModified) {
			ImGui::SameLine();
			if (ImGui::SmallButton("Reset view##ftresetview")) {
				ft.zoom = 1.f;
				ft.panBoard = {0.f, 0.f};
			}
		}
	}
	ImGui::EndGroup();

	// ── Right column: Controls Panel ──────────────────────────────
	ImGui::SameLine(0.f, DPIF(12.f));
	ImGui::BeginGroup();
	ImGui::PushItemWidth(DPIF(120.f));

	// Selection summary & actions
	ImGui::Text("Selected: %zu / %zu pin%s",
	            ft.selectedPins.size(), comp->pins.size(), comp->pins.size() == 1 ? "" : "s");
	if (ImGui::Button("All##ftselectall")) {
		ft.selectedPins.clear();
		for (const auto &p : comp->pins) ft.selectedPins.push_back(p->original_number);
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(ft.selectedPins.empty());
	if (ImGui::Button("None##ftselectnone")) {
		ft.selectedPins.clear();
	}
	ImGui::SameLine();
	const bool deleteBlockedByBGA = isUserBGA && !ft.selectedPins.empty() && ft.selectedPins.size() >= comp->pins.size();
	ImGui::BeginDisabled(deleteBlockedByBGA);
	if (ImGui::Button("Delete##ftdeletesel")) {
		deleteSelectedPins();
	}
	ImGui::EndDisabled();
	if (deleteBlockedByBGA && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip("A BGA must keep at least one pin.");
	}
	ImGui::EndDisabled();

	ImGui::Separator();

	// Pad diameter (mm) — displays full diameter (2 * Pin::diameter), persists on edit end with Undo
	{
		float diamMm = 0.f;
		bool hasSel = false;
		bool mixed = false;
		for (const auto &p : comp->pins) {
			if (!isSelected(p->original_number)) continue;
			const float d = FineTune::RadiusToDiameterMm(p->diameter);
			if (!hasSel) { diamMm = d; hasSel = true; }
			else if (std::fabs(d - diamMm) > 1e-3f) mixed = true;
		}
		ImGui::BeginDisabled(!hasSel);
		const float minDiamMm = FineTune::RadiusToDiameterMm(FineTune::kMinPadRadiusMils);
		const float maxDiamMm = FineTune::RadiusToDiameterMm(FineTune::kMaxPadRadiusMils);
		const char *fmt = mixed ? "%.3f (mixed)" : "%.3f";
		if (ImGui::DragFloat("Pad diameter (mm)##ftsize", &diamMm, 0.02f, minDiamMm, maxDiamMm, fmt)) {
			if (!ft.sizeEditing) {
				ft.sizeEditBefore.clear();
				for (const auto &p : comp->pins) {
					if (isSelected(p->original_number))
						ft.sizeEditBefore.push_back(MakePadRecord(comp->original_name, *p));
				}
				ft.sizeEditing = true;
			}
			const float nextRadius = FineTune::DiameterMmToRadiusMils(diamMm);
			for (auto &p : comp->pins) {
				if (isSelected(p->original_number)) p->diameter = nextRadius;
			}
			m_sizeBucketsDirty = true;
			m_needsRedraw = true;
		}
		if (ft.sizeEditing && !ImGui::IsItemActive()) {
			std::vector<BoardState::UserComponentPin> afterPads;
			for (const auto &before : ft.sizeEditBefore) {
				for (const auto &p : comp->pins) {
					if (p->original_number == before.number) {
						afterPads.push_back(MakePadRecord(comp->original_name, *p));
						break;
					}
				}
			}
			const std::string label = "Fine-tune: resize " + std::to_string(afterPads.size()) +
			                          (afterPads.size() == 1 ? " pin on " : " pins on ") + comp->name;
			commitPinUpdates(ft.sizeEditBefore, afterPads, label);
			ft.sizeEditing = false;
			ft.sizeEditBefore.clear();
		}
		ImGui::EndDisabled();
	}

	// Align & Distribute
	{
		auto applyTransformOp = [&](const std::string &label, auto &&opFn) {
			auto items = BuildPinItems(*comp);
			const auto idxs = selectedIndices();
			if (!opFn(items, idxs)) return;
			std::vector<BoardState::UserComponentPin> beforePads, afterPads;
			for (size_t i = 0; i < comp->pins.size(); ++i) {
				if (std::fabs(comp->pins[i]->position.x - items[i].x) <= 1e-4f &&
				    std::fabs(comp->pins[i]->position.y - items[i].y) <= 1e-4f)
					continue;
				beforePads.push_back(MakePadRecord(comp->original_name, *comp->pins[i]));
				BoardState::UserComponentPin after = beforePads.back();
				after.x = items[i].x;
				after.y = items[i].y;
				afterPads.push_back(std::move(after));
			}
			commitPinUpdates(beforePads, afterPads, label);
		};

		ImGui::BeginDisabled(ft.selectedPins.size() < 2);
		ImGui::TextDisabled("Align (screen):");
		auto alignBtn = [&](const char *lbl, const char *tip, FineTune::AlignMode mode) {
			if (ImGui::SmallButton(lbl)) {
				applyTransformOp("Fine-tune: align pins on " + comp->name,
				    [&](std::vector<FineTune::PinItem> &items, const std::vector<size_t> &idxs) {
					    return FineTune::AlignPins(items, idxs, mode, m_current_side, m_rotation);
				    });
			}
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
		};
		alignBtn("L##ftalL",  "Align visual left",         FineTune::AlignMode::Left);
		ImGui::SameLine();
		alignBtn("CH##ftalCH","Align horizontal center",   FineTune::AlignMode::CenterH);
		ImGui::SameLine();
		alignBtn("R##ftalR",  "Align visual right",        FineTune::AlignMode::Right);
		ImGui::SameLine(0.f, DPIF(10.f));
		alignBtn("T##ftalT",  "Align visual top",          FineTune::AlignMode::Top);
		ImGui::SameLine();
		alignBtn("CV##ftalCV","Align vertical center",     FineTune::AlignMode::CenterV);
		ImGui::SameLine();
		alignBtn("B##ftalB",  "Align visual bottom",       FineTune::AlignMode::Bottom);
		ImGui::EndDisabled();

		auto toBoardRespaceAxis = [this](int idx) {
			const auto axis = static_cast<FineTune::RespaceAxis>(idx);
			if ((m_rotation & 1) == 0) return axis;
			if (axis == FineTune::RespaceAxis::Horizontal) return FineTune::RespaceAxis::Vertical;
			if (axis == FineTune::RespaceAxis::Vertical)   return FineTune::RespaceAxis::Horizontal;
			return axis;
		};

		ImGui::BeginDisabled(ft.selectedPins.size() < 3);
		if (ImGui::SmallButton("Distribute evenly##ftdist")) {
			const auto axis = toBoardRespaceAxis(ft.respaceAxisIdx);
			applyTransformOp("Fine-tune: distribute pins on " + comp->name,
			    [&](std::vector<FineTune::PinItem> &items, const std::vector<size_t> &idxs) {
				    return FineTune::DistributePins(items, idxs, axis);
			    });
		}
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Space 3+ selected pins evenly between the outermost two");
		ImGui::EndDisabled();
	}

	ImGui::Separator();

	// Respace by pitch
	{
		LengthInputs::DragMm("Pitch (mm)##ftpitch", ft.pitch, 1.f, 1.f, 500.f);
		const char *axisLabels[] = {"Auto axis", "Horizontal", "Vertical"};
		ImGui::SetNextItemWidth(DPIF(100.f));
		ImGui::Combo("##ftrespaceaxis", &ft.respaceAxisIdx, axisLabels, 3);
		ImGui::SameLine();
		ImGui::BeginDisabled(ft.selectedPins.size() < 2);
		if (ImGui::Button("Respace##ftrespace")) {
			auto items = BuildPinItems(*comp);
			const auto idxs = selectedIndices();
			auto axis = static_cast<FineTune::RespaceAxis>(ft.respaceAxisIdx);
			if ((m_rotation & 1) != 0) {
				if (axis == FineTune::RespaceAxis::Horizontal) axis = FineTune::RespaceAxis::Vertical;
				else if (axis == FineTune::RespaceAxis::Vertical) axis = FineTune::RespaceAxis::Horizontal;
			}
			if (FineTune::RespacePins(items, idxs, bodyBounds, ft.pitch, axis)) {
				std::vector<BoardState::UserComponentPin> beforePads, afterPads;
				for (size_t idx : idxs) {
					beforePads.push_back(MakePadRecord(comp->original_name, *comp->pins[idx]));
					BoardState::UserComponentPin after = beforePads.back();
					after.x = items[idx].x;
					after.y = items[idx].y;
					afterPads.push_back(std::move(after));
				}
				commitPinUpdates(beforePads, afterPads, "Fine-tune: respace pins on " + comp->name);
			}
		}
		ImGui::EndDisabled();
	}

	// Snap to body edges
	{
		LengthInputs::DragMm("Edge padding (mm)##ftpad", ft.padding, 0.5f, 0.f, 200.f);
		ImGui::BeginDisabled(comp->pins.empty());
		const char *snapLabel = ft.selectedPins.empty() ? "Snap all to edges##ftsnap" : "Snap selected to edges##ftsnap";
		if (ImGui::Button(snapLabel)) {
			auto items = BuildPinItems(*comp);
			std::vector<size_t> targets = ft.selectedPins.empty() ? std::vector<size_t>{} : selectedIndices();
			if (ft.selectedPins.empty()) {
				targets.reserve(comp->pins.size());
				for (size_t i = 0; i < comp->pins.size(); ++i) targets.push_back(i);
			}
			if (FineTune::SnapPinsToEdges(items, targets, bodyBounds, ft.padding)) {
				std::vector<BoardState::UserComponentPin> beforePads, afterPads;
				for (size_t idx : targets) {
					beforePads.push_back(MakePadRecord(comp->original_name, *comp->pins[idx]));
					BoardState::UserComponentPin after = beforePads.back();
					after.x = items[idx].x;
					after.y = items[idx].y;
					afterPads.push_back(std::move(after));
				}
				commitPinUpdates(beforePads, afterPads, "Fine-tune: snap pins to edges on " + comp->name);
			}
		}
		ImGui::EndDisabled();
	}

	ImGui::Separator();

	// Guides & snap threshold
	{
		LengthInputs::DragMm("Snap distance (mm)##ftsnapdelta", ft.snapDelta, 0.5f, 0.f, 100.f);
		ImGui::Checkbox("Vertical guide##ftvsym", &ft.showVSym);
		ImGui::SameLine();
		ImGui::Checkbox("Horizontal guide##fthsym", &ft.showHSym);
	}

	ImGui::Separator();

	// Shared atomic apply + PushCheckedUndo helper for grid/BGA/JEDEC preset edits
	auto applyGeneratedPins = [&](const std::vector<FineTune::PinItem> &addedItems,
	                              bool replaceAll,
	                              FineTune::Vec2 existingShift,
	                              const std::string &undoLabel) {
		const bool hasShift = !replaceAll &&
		                      (std::fabs(existingShift.x) > 1e-4f || std::fabs(existingShift.y) > 1e-4f);

		std::vector<BoardState::UserComponentPin> newPads;
		std::vector<std::shared_ptr<Pin>> newPins;
		std::vector<std::string> newNums;
		newPads.reserve(addedItems.size());
		newPins.reserve(addedItems.size());
		newNums.reserve(addedItems.size());
		for (const auto &g : addedItems) {
			BoardState::UserComponentPin ucp;
			ucp.comp_name = comp->original_name;
			ucp.number    = g.originalNumber;
			ucp.x         = g.x;
			ucp.y         = g.y;
			ucp.diameter  = g.radius;
			newPads.push_back(ucp);
			newNums.push_back(ucp.number);

			auto pin             = std::make_shared<Pin>();
			pin->type            = Pin::kPinTypeComponent;
			pin->board_side      = comp->board_side;
			pin->number          = ucp.number;
			pin->original_number = ucp.number;
			pin->name            = ucp.number;
			pin->position        = Point(ucp.x, ucp.y);
			pin->diameter        = ucp.diameter;
			pin->net             = nullptr;
			pin->component       = comp;
			newPins.push_back(std::move(pin));
		}

		if (replaceAll) {
			std::vector<RemovedPinRecord> oldRecords;
			std::vector<BoardState::UserComponentPin> oldPads;
			oldRecords.reserve(comp->pins.size());
			oldPads.reserve(comp->pins.size());
			for (size_t i = 0; i < comp->pins.size(); ++i) {
				const auto &p = comp->pins[i];
				RemovedPinRecord rec;
				rec.pin = p;
				rec.pad = MakePadRecord(comp->original_name, *p);
				rec.baseNet = p->has_revision_net ? p->board_net_before_revision
				                                  : (p->net ? p->net->original_name : std::string{});
				rec.compIndex = i;
				oldPads.push_back(rec.pad);
				oldRecords.push_back(std::move(rec));
			}

			auto applyReplace = [this, comp, oldRecords, newPins, newPads]() -> bool {
				if (!m_boardState.ReplaceUserComponentPins(comp->original_name, newPads)) return false;
				std::unordered_set<const Pin *> oldSet;
				for (const auto &rec : oldRecords) {
					oldSet.insert(rec.pin.get());
					RemovePinFromNet(rec.pin);
					rec.pin->net = nullptr;
					if (m_pinSelected == rec.pin) m_pinSelected.reset();
					if (currentlyHoveredPin == rec.pin) currentlyHoveredPin.reset();
					if (m_pinHighlightedHovered == rec.pin) m_pinHighlightedHovered.reset();
				}
				auto &bpins = m_board->Pins();
				bpins.erase(std::remove_if(bpins.begin(), bpins.end(),
				    [&](const std::shared_ptr<Pin> &p) { return oldSet.count(p.get()) != 0; }), bpins.end());
				m_pinHighlighted.erase(std::remove_if(m_pinHighlighted.begin(), m_pinHighlighted.end(),
				    [&](const std::shared_ptr<Pin> &p) { return oldSet.count(p.get()) != 0; }), m_pinHighlighted.end());
				comp->pins = newPins;
				for (const auto &p : newPins) bpins.push_back(p);
				m_sizeBucketsDirty = true;
				m_needsRedraw = true;
				RefreshNetSearch();
				return true;
			};

			auto undoReplace = [this, comp, oldRecords, oldPads, newPins]() -> bool {
				if (!m_boardState.ReplaceUserComponentPins(comp->original_name, oldPads)) return false;
				std::unordered_set<const Pin *> newSet;
				for (const auto &p : newPins) {
					newSet.insert(p.get());
					RemovePinFromNet(p);
					p->net = nullptr;
					if (m_pinSelected == p) m_pinSelected.reset();
					if (currentlyHoveredPin == p) currentlyHoveredPin.reset();
					if (m_pinHighlightedHovered == p) m_pinHighlightedHovered.reset();
				}
				auto &bpins = m_board->Pins();
				bpins.erase(std::remove_if(bpins.begin(), bpins.end(),
				    [&](const std::shared_ptr<Pin> &p) { return newSet.count(p.get()) != 0; }), bpins.end());
				m_pinHighlighted.erase(std::remove_if(m_pinHighlighted.begin(), m_pinHighlighted.end(),
				    [&](const std::shared_ptr<Pin> &p) { return newSet.count(p.get()) != 0; }), m_pinHighlighted.end());
				comp->pins.clear();
				for (const auto &rec : oldRecords) {
					comp->pins.push_back(rec.pin);
					bpins.push_back(rec.pin);
					AssignPinNet(rec.pin, rec.baseNet);
				}
				m_sizeBucketsDirty = true;
				m_needsRedraw = true;
				RefreshRevisionPinNets();
				return true;
			};

			if (!applyReplace()) {
				ft.errorMessage = "Could not replace pins (database may be read-only).";
			} else {
				ft.errorMessage.clear();
				ft.selectedPins = newNums;
				PushCheckedUndo(undoLabel, undoReplace, applyReplace);
			}
			return;
		}

		std::vector<BoardState::UserComponentPin> beforeExisting, afterExisting;
		if (hasShift) {
			beforeExisting.reserve(comp->pins.size());
			afterExisting.reserve(comp->pins.size());
			for (const auto &p : comp->pins) {
				auto before = MakePadRecord(comp->original_name, *p);
				auto after  = before;
				after.x += existingShift.x;
				after.y += existingShift.y;
				beforeExisting.push_back(std::move(before));
				afterExisting.push_back(std::move(after));
			}
		}

		std::vector<BoardState::UserComponentPin> upsertApply = afterExisting;
		upsertApply.insert(upsertApply.end(), newPads.begin(), newPads.end());

		auto applyAppend = [this, comp, hasShift, afterExisting, newPins, upsertApply]() -> bool {
			if (!m_boardState.UpsertUserComponentPins(upsertApply)) return false;
			if (hasShift) {
				std::unordered_map<std::string, const BoardState::UserComponentPin *> byNum;
				byNum.reserve(afterExisting.size());
				for (const auto &p : afterExisting) byNum[p.number] = &p;
				for (auto &pin : comp->pins) {
					auto it = byNum.find(pin->original_number);
					if (it == byNum.end()) continue;
					pin->position.x = it->second->x;
					pin->position.y = it->second->y;
				}
			}
			for (const auto &p : newPins) {
				if (std::find(comp->pins.begin(), comp->pins.end(), p) == comp->pins.end())
					comp->pins.push_back(p);
				if (std::find(m_board->Pins().begin(), m_board->Pins().end(), p) == m_board->Pins().end())
					m_board->Pins().push_back(p);
			}
			m_sizeBucketsDirty = true;
			m_needsRedraw = true;
			return true;
		};

		auto undoAppend = [this, comp, hasShift, beforeExisting, newPins, newNums]() -> bool {
			if (!m_boardState.RemoveUserComponentPins(comp->original_name, newNums)) return false;
			if (hasShift && !m_boardState.UpsertUserComponentPins(beforeExisting)) return false;
			std::unordered_set<const Pin *> newSet;
			for (const auto &p : newPins) {
				newSet.insert(p.get());
				RemovePinFromNet(p);
				p->net = nullptr;
				if (m_pinSelected == p) m_pinSelected.reset();
				if (currentlyHoveredPin == p) currentlyHoveredPin.reset();
				if (m_pinHighlightedHovered == p) m_pinHighlightedHovered.reset();
			}
			auto &cpins = comp->pins;
			cpins.erase(std::remove_if(cpins.begin(), cpins.end(),
			    [&](const std::shared_ptr<Pin> &p) { return newSet.count(p.get()) != 0; }), cpins.end());
			auto &bpins = m_board->Pins();
			bpins.erase(std::remove_if(bpins.begin(), bpins.end(),
			    [&](const std::shared_ptr<Pin> &p) { return newSet.count(p.get()) != 0; }), bpins.end());
			m_pinHighlighted.erase(std::remove_if(m_pinHighlighted.begin(), m_pinHighlighted.end(),
			    [&](const std::shared_ptr<Pin> &p) { return newSet.count(p.get()) != 0; }), m_pinHighlighted.end());
			if (hasShift) {
				std::unordered_map<std::string, const BoardState::UserComponentPin *> byNum;
				byNum.reserve(beforeExisting.size());
				for (const auto &p : beforeExisting) byNum[p.number] = &p;
				for (auto &pin : comp->pins) {
					auto it = byNum.find(pin->original_number);
					if (it == byNum.end()) continue;
					pin->position.x = it->second->x;
					pin->position.y = it->second->y;
				}
			}
			m_sizeBucketsDirty = true;
			m_needsRedraw = true;
			RefreshNetSearch();
			return true;
		};

		if (!applyAppend()) {
			ft.errorMessage = "Could not add pins (database may be read-only).";
		} else {
			ft.errorMessage.clear();
			ft.selectedPins = newNums;
			PushCheckedUndo(undoLabel, undoAppend, applyAppend);
		}
	};

	const int compSide = (comp->board_side == kBoardSideBottom) ? 1 : 0;
	const FineTune::BgaGridInfo bgaInfo = FineTune::DetectBgaGrid(pinItems, compSide);

	// JEDEC FBGA Presets (GDDR6, GDDR5, GDDR5X, DDR2/3/4/5, etc.)
	if (ImGui::CollapsingHeader("JEDEC FBGA Presets##ftjedechdr")) {
		const auto &presets = AddComponent::FbgaPresets();
		ft.jedecPresetIdx = std::clamp(ft.jedecPresetIdx, 0, static_cast<int>(presets.size()) - 1);
		const auto &selectedPreset = presets[static_cast<size_t>(ft.jedecPresetIdx)];
		const std::string previewLabel = std::string(selectedPreset.standard) + " — " + selectedPreset.name;

		ImGui::SetNextItemWidth(controlsWidth);
		if (ImGui::BeginCombo("##ftjedeccombo", previewLabel.c_str())) {
			for (size_t i = 0; i < presets.size(); ++i) {
				const auto &preset = presets[i];
				const std::string itemLabel = std::string(preset.standard) + " — " + preset.name;
				const bool isSel = (static_cast<int>(i) == ft.jedecPresetIdx);
				if (ImGui::Selectable(itemLabel.c_str(), isSel))
					ft.jedecPresetIdx = static_cast<int>(i);
				if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", preset.description);
				if (isSel) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + controlsWidth);
		ImGui::TextDisabled("%s", selectedPreset.description);
		ImGui::PopTextWrapPos();

		ImGui::Checkbox("Replace existing pins##ftjedecreplace", &ft.jedecReplaceExisting);
		if (!ft.jedecReplaceExisting && bgaInfo.valid) {
			ImGui::Checkbox("Recenter in body##ftjedeccenter", &ft.bgaRecenterInBody);
		}

		const char *applyLbl = (!ft.jedecReplaceExisting && bgaInfo.valid)
		    ? "Extend / Merge Preset##ftapplyjedec"
		    : "Apply JEDEC Preset##ftapplyjedec";
		if (ImGui::Button(applyLbl)) {
			FineTune::JedecPresetResult res;
			const int side = (comp->board_side == kBoardSideBottom) ? 1 : 0;
			if (const char *err = FineTune::ApplyJedecPreset(
			        pinItems, bodyBounds, selectedPreset, side,
			        ft.jedecReplaceExisting, ft.bgaRecenterInBody, res)) {
				ft.errorMessage = err;
			} else {
				const std::string label = std::string("Fine-tune: ") +
				                          (res.replaced ? "apply " : "extend with ") +
				                          selectedPreset.name + " (" + selectedPreset.standard + ") on " + comp->name;
				applyGeneratedPins(res.addedPins, res.replaced, res.existingShift, label);
			}
		}
		if (ImGui::IsItemHovered()) {
			if (!ft.jedecReplaceExisting && bgaInfo.valid)
				ImGui::SetTooltip("Preserves existing pins & nets and adds missing balls from %s", selectedPreset.name);
			else
				ImGui::SetTooltip("Generates %s (%s) centered in the component body", selectedPreset.name, selectedPreset.standard);
		}
	}

	// Extend existing JEDEC BGA / FBGA grid (preserves existing pins & net assignments)
	if (bgaInfo.valid) {
		if (ft.bgaTargetRows < bgaInfo.RowCount()) ft.bgaTargetRows = bgaInfo.RowCount();
		if (ft.bgaTargetCols < bgaInfo.ColCount()) ft.bgaTargetCols = bgaInfo.ColCount();

		if (ImGui::CollapsingHeader("Extend BGA Grid##ftbgaext", ImGuiTreeNodeFlags_DefaultOpen)) {
			const std::string firstLbl = FineTune::JedecRowLabel(bgaInfo.minRow);
			const std::string lastLbl  = FineTune::JedecRowLabel(bgaInfo.maxRow);
			ImGui::TextDisabled("Detected: %dx%d (%s-%s, %zu/%d cols)",
			                    bgaInfo.RowCount(), bgaInfo.ColCount(),
			                    firstLbl.c_str(), lastLbl.c_str(),
			                    bgaInfo.populatedCols.size(), bgaInfo.ColCount());

			ImGui::SetNextItemWidth(DPIF(64.f));
			ImGui::DragInt("##ftbgarows", &ft.bgaTargetRows, 0.25f, bgaInfo.RowCount(), FineTune::kMaxGridDim);
			ft.bgaTargetRows = std::clamp(ft.bgaTargetRows, bgaInfo.RowCount(), FineTune::kMaxGridDim);
			const std::string targetLastLbl = FineTune::JedecRowLabel(ft.bgaTargetRows - 1);
			ImGui::SameLine();
			ImGui::Text("Rows (to %s)", targetLastLbl.c_str());

			ImGui::SetNextItemWidth(DPIF(64.f));
			ImGui::DragInt("Cols##ftbgacols", &ft.bgaTargetCols, 0.25f, bgaInfo.ColCount(), FineTune::kMaxGridDim);
			ft.bgaTargetCols = std::clamp(ft.bgaTargetCols, bgaInfo.ColCount(), FineTune::kMaxGridDim);

			ImGui::Checkbox("Preserve blank channels##ftbgablanks", &ft.bgaPreserveBlanks);
			ImGui::Checkbox("Recenter in body##ftbgacenter", &ft.bgaRecenterInBody);

			const bool canExtend = ft.bgaTargetRows > bgaInfo.RowCount() || ft.bgaTargetCols > bgaInfo.ColCount();
			ImGui::BeginDisabled(!canExtend);
			if (ImGui::Button("Extend BGA##ftbgaapply")) {
				FineTune::BgaExtendParams ep;
				ep.targetRows           = ft.bgaTargetRows;
				ep.targetCols           = ft.bgaTargetCols;
				ep.side                 = compSide;
				ep.preserveBlankPattern = ft.bgaPreserveBlanks;
				ep.recenterInBody       = ft.bgaRecenterInBody;

				FineTune::BgaExtendResult ext;
				if (const char *err = FineTune::ExtendBgaGrid(pinItems, bodyBounds, ep, ext)) {
					ft.errorMessage = err;
				} else {
					const std::string label = "Fine-tune: extend BGA to " + std::to_string(ep.targetRows) +
					                          "x" + std::to_string(ep.targetCols) + " (to " +
					                          targetLastLbl + ") on " + comp->name;
					applyGeneratedPins(ext.addedPins, false, ext.existingShift, label);
				}
			}
			ImGui::EndDisabled();
		}
	}

	// Generate Grid Pattern (collapsible to keep the dialog compact)
	if (ImGui::CollapsingHeader("Generate Grid Pattern##ftgridhdr")) {
		ImGui::SetNextItemWidth(DPIF(64.f));
		ImGui::DragInt("Rows##ftgridrows", &ft.gridRows, 1, 1, FineTune::kMaxGridDim);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(DPIF(64.f));
		ImGui::DragInt("Cols##ftgridcols", &ft.gridCols, 1, 1, FineTune::kMaxGridDim);

		LengthInputs::DragMm("Grid pitch (mm)##ftgridpitch", ft.pitch, 1.f, 1.f, 500.f);
		LengthInputs::DragMm("Grid padding (mm)##ftgridpad", ft.padding, 0.5f, 0.f, 200.f);
		LengthInputs::DragMm("Pad diameter (mm)##ftgriddiam", ft.gridDiameterMils, 0.5f,
		                     FineTune::kMinPadRadiusMils * 2.f, FineTune::kMaxPadRadiusMils * 2.f);
		ImGui::Checkbox("Replace existing pins##ftgridreplace", &ft.replaceExistingOnGrid);

		if (ImGui::Button("Generate Grid##ftgengrid")) {
			FineTune::GridParams gp;
			gp.rows            = ft.gridRows;
			gp.cols            = ft.gridCols;
			gp.pitchMils       = ft.pitch;
			gp.paddingMils     = ft.padding;
			gp.padDiameterMils = ft.gridDiameterMils;
			gp.side            = (comp->board_side == kBoardSideBottom) ? 1 : 0;

			std::vector<std::string> existingNums;
			existingNums.reserve(comp->pins.size());
			for (const auto &p : comp->pins) existingNums.push_back(p->original_number);

			std::vector<FineTune::PinItem> generated;
			if (const char *err = FineTune::GenerateGridPins(bodyBounds, gp, existingNums,
			                                                 ft.replaceExistingOnGrid, generated)) {
				ft.errorMessage = err;
			} else {
				const std::string label = std::string("Fine-tune: ") +
				                          (ft.replaceExistingOnGrid ? "replace with " : "add ") +
				                          std::to_string(gp.rows) + "x" + std::to_string(gp.cols) +
				                          " grid on " + comp->name;
				applyGeneratedPins(generated, ft.replaceExistingOnGrid, {0.f, 0.f}, label);
			}
		}
	}

	ImGui::Dummy(ImVec2(controlsWidth, 0.f));
	ImGui::PopItemWidth();
	ImGui::EndGroup();

	// ── Footer & Escape handling ──────────────────────────────────
	ImGui::Separator();
	bool closeRequested = ImGui::Button("Done##ftdone", ImVec2(DPIF(88.f), 0.f));
	if (!escapeConsumed && !io.WantTextInput && keybindings.isPressed("CloseDialog")) {
		closeRequested = true;
	}
	if (closeRequested) {
		restoreDragStart();
		if (ft.sizeEditing) {
			std::vector<BoardState::UserComponentPin> afterPads;
			for (const auto &before : ft.sizeEditBefore) {
				for (const auto &p : comp->pins) {
					if (p->original_number == before.number) {
						afterPads.push_back(MakePadRecord(comp->original_name, *p));
						break;
					}
				}
			}
			commitPinUpdates(ft.sizeEditBefore, afterPads, "Fine-tune: resize pin(s) on " + comp->name);
			ft.sizeEditing = false;
			ft.sizeEditBefore.clear();
		}
		ft.marqueeActive = false;
		ft.hasFrozenView = false;
		ft.panning = false;
		ft.show = false;
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndPopup();
}
