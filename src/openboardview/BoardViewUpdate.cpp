#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "BoardViewStickyTypes.h"
#include "Board.h"
#include "BoardState.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "LengthInputs.h"
#include "NetList.h"
#include "PartList.h"
#include "annotations.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#ifdef ENABLE_SDL2
#include <SDL.h>
#endif

namespace {
bool IsBallGridPackage(const BoardState &state, const Component &part, const std::string &package) {
	for (size_t i = 0; i + 2 < package.size(); ++i) {
		if ((package[i] == 'B' || package[i] == 'b') &&
		    (package[i + 1] == 'G' || package[i + 1] == 'g') &&
		    (package[i + 2] == 'A' || package[i + 2] == 'a')) return true;
	}
	for (const auto &bga : state.userBGAs)
		if (bga.name == part.original_name) return true;

	// Many board files supply ball identifiers without a package designation.
	return !part.pins.empty() && std::all_of(part.pins.begin(), part.pins.end(), [](const std::shared_ptr<Pin> &pin) {
		const auto &number = pin->use_board_pad_name && !pin->original_name.empty()
		    ? pin->original_name : pin->original_number;
		const auto digit = number.find_first_not_of("ABCDEFGHJKLMNPRTUVWY");
		return digit != 0 && digit != std::string::npos && number[digit] >= '1' && number[digit] <= '9' &&
		    number.find_first_not_of("0123456789", digit) == std::string::npos;
	});
}

struct PackageResizeHandles {
	std::array<ImVec2, 4> corners;
	int hot = -1;
	bool visible = false;
	bool preview = false;
	ImVec2 previewSize;

	// Even handles are corners. Each odd handle bisects the following edge.
	static constexpr int handleCount = 8;
	ImVec2 Position(int handle) const {
		const auto &a = corners[handle / 2];
		if (handle % 2 == 0) return a;
		const auto &b = corners[(handle / 2 + 1) % 4];
		return {(a.x + b.x) * .5f, (a.y + b.y) * .5f};
	}

	ImGuiMouseCursor Cursor(int handle) const {
		const ImVec2 p = Position(handle), opposite = Position((handle + 4) % handleCount);
		const float dx = p.x - opposite.x, dy = p.y - opposite.y;
		if (handle % 2 == 1) {
			// Snap the edge normal to the nearest available resize cursor (45-degree steps).
			const float tangent = 0.41421356f; // tan(22.5 degrees)
			if (std::fabs(dy) <= std::fabs(dx) * tangent) return ImGuiMouseCursor_ResizeEW;
			if (std::fabs(dx) <= std::fabs(dy) * tangent) return ImGuiMouseCursor_ResizeNS;
		}
		return dx * dy >= 0.f ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW;
	}

	bool HandleInput(BoardView &view) {
		if (view.m_partHighlighted.size() != 1 || view.IsPlacingComponent() || view.m_componentMoveActive ||
		    view.m_padMoveActive || view.m_stickyAlignPins || view.m_stickyDeletePin ||
		    view.m_stickyQuickResolve || view.m_stickySetNet || view.m_padConnectionStart ||
		    view.m_stickyTypeIdx >= 0 || view.m_dragging_token != 0)
			return false;
		const auto part = view.m_partHighlighted.front();
		if (!part || part->is_dummy() || !view.BoardElementIsVisible(part) || !view.ComponentOutlineIsValid(*part))
			return false;

		visible = true;
		corners = view.ComponentDisplayOutline(*part);
		for (auto &point : corners) point = view.CoordToScreen(point.x, point.y);
		const float radius = DPIF(5.f);
		ImGui::PushID(part.get());
		ImGui::PushID("resize");
		const ImVec2 mouse = ImGui::GetMousePos();
		float closest = FLT_MAX;
		// Small footprints have overlapping hit boxes. Prefer the nearest handle until a drag starts.
		for (int i = 0; i < handleCount; ++i) {
			if (ImGui::GetActiveID() == ImGui::GetID(i)) {
				hot = i;
				break;
			}
			const ImVec2 p = Position(i);
			const float dx = mouse.x - p.x, dy = mouse.y - p.y;
			const float distance = dx * dx + dy * dy;
			if (std::fabs(dx) <= radius && std::fabs(dy) <= radius && distance < closest) {
				closest = distance;
				hot = i;
			}
		}
		bool consumed = false;
		if (hot >= 0) {
			const ImVec2 p = Position(hot);
			const ImRect hit(ImVec2(p.x - radius, p.y - radius), ImVec2(p.x + radius, p.y + radius));
			const ImGuiID id = ImGui::GetID(hot);
			const bool wasActive = ImGui::GetActiveID() == id;
			bool hovered = false, held = false;
			if (ImGui::ItemAdd(hit, id, nullptr, ImGuiItemFlags_NoNav))
				ImGui::ButtonBehavior(hit, id, &hovered, &held, ImGuiButtonFlags_MouseButtonLeft);
			consumed = held || wasActive;
			if (hovered || consumed) ImGui::SetMouseCursor(Cursor(hot));
			if (consumed) {
				if (!wasActive) view.m_packageResizeCancelled = false;
				if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::GetIO().AppFocusLost) view.m_packageResizeCancelled = true;
				const ImVec2 drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
				if (!view.m_packageResizeCancelled && (drag.x != 0.f || drag.y != 0.f))
					Resize(view, part, drag, held);
			} else if (hovered) {
				ImGui::SetItemTooltip(hot % 2 ? "Drag to resize this dimension" : "Drag to resize the package");
			} else {
				hot = -1;
			}
		}
		ImGui::PopID();
		ImGui::PopID();
		return consumed;
	}

	void Resize(BoardView &view, const std::shared_ptr<Component> &part, ImVec2 drag, bool held) {
		const int edge = part->ResizeWidthEdge();
		const ImVec2 a = corners[edge], b = corners[(edge + 1) % 4], d = corners[(edge + 3) % 4];
		ImVec2 u(b.x - a.x, b.y - a.y), v(d.x - a.x, d.y - a.y);
		const float width = std::hypot(u.x, u.y), height = std::hypot(v.x, v.y);
		if (width <= 0.f || height <= 0.f) return;
		u = ImVec2(u.x / width, u.y / width);
		v = ImVec2(v.x / height, v.y / height);
		// Handle directions in package coordinates, starting at the width edge's first corner.
		static const ImVec2 directions[] = {{-1,-1}, {0,-1}, {1,-1}, {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}};
		const ImVec2 direction = directions[(hot - 2 * edge + handleCount) % handleCount];
		const float dx = direction.x * (drag.x * u.x + drag.y * u.y);
		const float dy = direction.y * (drag.x * v.x + drag.y * v.y);
		// Like a preset resize, keep the package center fixed. Clamp at one mil when crossing it.
		const float w = std::max(std::min(view.m_scale, width), width + 2.f * dx);
		const float h = std::max(std::min(view.m_scale, height), height + 2.f * dy);
		const ImVec2 center((corners[0].x + corners[2].x) * .5f, (corners[0].y + corners[2].y) * .5f);
		for (int n = 0; n < 4; ++n) {
			const float x = (n == 1 || n == 2 ? .5f : -.5f) * w;
			const float y = (n >= 2 ? .5f : -.5f) * h;
			corners[(edge + n) % 4] = ImVec2(center.x + u.x * x + v.x * y, center.y + u.y * x + v.y * y);
		}
		preview = held;
		previewSize = ImVec2(w / view.m_scale, h / view.m_scale);
		if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && (w != width || h != height)) {
			const auto package = view.m_boardState.componentPackages.find(part->original_name);
			const std::string name = package == view.m_boardState.componentPackages.end() ? "" : package->second;
			if (!view.DoResizeComponents({part}, previewSize.x, previewSize.y, name, part->name,
			    IsBallGridPackage(view.m_boardState, *part, name)))
				view.m_undoRedoError = "Could not save the size of " + part->name + ".";
		}
	}

	void Draw(ImDrawList *draw) const {
		if (!visible) return;
		const ImU32 color = IM_COL32(75, 190, 255, 255);
		if (preview) {
			draw->AddQuad(corners[0], corners[1], corners[2], corners[3], color, DPIF(2.f));
			ImGui::SetTooltip("%.3f × %.3f mm", previewSize.x * LengthInputs::MmPerMil, previewSize.y * LengthInputs::MmPerMil);
		}
		const float r = DPIF(3.5f);
		for (int i = 0; i < handleCount; ++i) {
			const ImVec2 p = Position(i), lo(p.x - r, p.y - r), hi(p.x + r, p.y + r);
			draw->AddRectFilled(lo, hi, i == hot ? IM_COL32_WHITE : color);
			draw->AddRect(lo, hi, IM_COL32(20, 40, 55, 255));
		}
	}
};
}

void BoardView::Update() {
	if (m_closeBoardPopups) {
		ImGui::ClosePopupsOverWindow(nullptr, false);
		m_closeBoardPopups = false;
	}

	bool open_file = false;
	char *preset_filename = NULL;
	ImGuiIO &io           = ImGui::GetIO();

	// Window is probably minimized, do not attempt to draw anything as our code will not handle screen size of 0 properly and crash (ocornut/imgui@bb2529d)
	if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) {
		return;
	}

	// Set global font size and scale with user-defined DPI
	// Do not use DPIF() here as we do not want to apply display_scale, it is already applied through style.FontScaleDpi
	ImGui::PushFont(nullptr, (config.fontSize * getDPI()) / 100.0f);

	/**
	 * ** FIXME
	 * This should be handled in the keyboard section, not here
	 */
	if (keybindings.isPressed("Open")) {
		open_file = true;
		// the dialog will likely eat our WM_KEYUP message for CTRL and O:
		io.AddKeyEvent(ImGuiKey_RightCtrl, false);
		io.AddKeyEvent(ImGuiKey_LeftCtrl, false);
		io.AddKeyEvent(ImGuiKey_O, false);

	}

	if (keybindings.isPressed("Quit")) {
		m_wantsQuit = true;
	}

	if (!io.WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
		if (keybindings.isPressed("PartList")) m_sidebarView = SidebarView::Parts;
		else if (keybindings.isPressed("NetList")) m_sidebarView = SidebarView::Nets;
	}

	{
		ImGuiStyle &ms = ImGui::GetStyle();
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ms.FramePadding.x, ms.FramePadding.y + 4.0f));
	}
	m_hoveredDaughterboardOutline = 0;
	if (ImGui::BeginMainMenuBar()) {
		// Restore original FramePadding after BeginMainMenuBar has captured the
		// taller bar height — items inside use the original padding, not the expanded one.
		ImGui::PopStyleVar();
		m_menu_height = ImGui::GetWindowHeight();

		/*
		 * Create these dialogs, but they're not actually
		 * visible until they're called up by the respective
		 * flags.
		 */
		SearchComponent();
		ContextMenu();
		RenameDialog();
		VoltageDialog();
		NetColorDialog();
		DuplicatePinsDialog();
		CxnExportDialog();
		FineTuneDialog();
		RevisionDialog();

		bool newBoard = false;
		bool exportBoard = false;
		if (ImGui::BeginMenu("File v")) {
			newBoard = ImGui::MenuItem("New Board...");
			if (ImGui::MenuItem("Open", keybindings.getKeyNames("Open").c_str())) {
				open_file = true;
			}
			exportBoard = ImGui::MenuItem("Export Board as JSON...", nullptr, false, m_validBoard);

			/// Generate file history - PLD20160618-2028
			ImGui::Separator();
			{
				int i;
				for (i = 0; i < fhistory.count; i++) {
					std::string history_item(fhistory.Trim_filename(fhistory.history[i], 2));
					history_item += "##History" + std::to_string(i);
					if (ImGui::MenuItem(history_item.c_str())) {
						open_file       = true;
						preset_filename = fhistory.history[i];
					}
				}
			}
			ImGui::Separator();

			if (ImGui::MenuItem("Part/Net Search", keybindings.getKeyNames("Search").c_str())) {
				if (m_validBoard) m_showSearch = true;
			}

			if (ImGui::MenuItem("Add Component...", nullptr, false, m_validBoard && !HasActiveBoardMode()))
				StartAddComponent();
			if (m_validBoard && ImGui::MenuItem("Reference Shapes...")) OpenReferenceShapeWindow();
			if (m_validBoard && ImGui::MenuItem("Resize Board...")) OpenResizeBoardDialog();
			if (m_validBoard && ImGui::MenuItem("Board Revisions...")) m_showRevisionDialog = true;

			ImGui::Separator();

			programPreferences.menuItem();
			colorPreferences.menuItem();
			keyboardPreferences.menuItem();
			boardSettings.menuItem();

			ImGui::Separator();

			if (ImGui::MenuItem("Quit", keybindings.getKeyNames("Quit").c_str())) {
				m_wantsQuit = true;
			}
			ImGui::EndMenu();
		}
		if (newBoard) OpenNewBoardDialog();
		NewBoardDialog();
		if (exportBoard) {
			m_boardExportPath = m_lastFileOpenName + ".json";
			m_boardExportStatus.clear();
			m_boardExportConfirmOverwrite = false;
			ImGui::OpenPopup("Export Board as JSON");
		}
		BoardExportDialog();
		if (m_validBoard) {
			ImGui::BeginDisabled(HasActiveBoardMode());
			if (ImGui::Button("Add Component")) StartAddComponent();
			ImGui::EndDisabled();
		}
		AddComponentDialog();
		StickyNetDialog();
		if (m_validBoard) ReferenceShapeControls();
		if (m_validBoard) ResizeBoardDialog();
		if (m_validBoard && ImGui::BeginMenu(m_boardState.activeRevision.empty() ? "Revision: All" :
		                                      ("Revision: " + m_boardState.activeRevision).c_str())) {
			if (ImGui::MenuItem("All revisions", nullptr, m_boardState.activeRevision.empty())) {
				SetActiveBoardRevision("");
				m_needsRedraw = true;
			}
			for (const auto &revision : m_boardState.revisions) {
				if (ImGui::MenuItem(revision.c_str(), nullptr, m_boardState.activeRevision == revision)) {
					SetActiveBoardRevision(revision);
					m_needsRedraw = true;
				}
			}
			ImGui::Separator();
			if (ImGui::MenuItem("Manage revisions...")) m_showRevisionDialog = true;
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("View v")) {
			if (ImGui::MenuItem("Flip board", keybindings.getKeyNames("Flip").c_str())) {
				FlipBoard();
			}
			if (ImGui::MenuItem("Rotate CW", keybindings.getKeyNames("RotateCW").c_str())) {
				Rotate(1);
			}
			if (ImGui::MenuItem("Rotate CCW", keybindings.getKeyNames("RotateCCW").c_str())) {
				Rotate(-1);
			}
			if (ImGui::MenuItem("Reset View", keybindings.getKeyNames("Center").c_str())) {
				CenterView();
			}
			if (ImGui::MenuItem("Mirror Board", keybindings.getKeyNames("Mirror").c_str())) {
				Mirror();
			}
			if (m_validBoard) DaughterboardOutlineMenu();

			ImGui::Separator();
			if (MenuItemWithCheckbox("Show FPS", {}, config.showFPS)) {
				obvconfig.WriteBool("showFPS", config.showFPS);
			}

			if (MenuItemWithCheckbox("Show position", {}, config.showPosition)) {
				obvconfig.WriteBool("showPosition", config.showPosition);
			}

			if (MenuItemWithCheckbox("Show pins", keybindings.getKeyNames("TogglePins"), config.showPins)) {
				obvconfig.WriteBool("showPins", config.showPins);
				m_needsRedraw = true;
			}

			if (MenuItemWithCheckbox("Show net web", {}, config.showNetWeb)) {
				obvconfig.WriteBool("showNetWeb", config.showNetWeb);
				m_needsRedraw = true;
			}

			if (MenuItemWithCheckbox("Show annotations", {}, config.showAnnotations)) {
				obvconfig.WriteBool("showAnnotations", config.showAnnotations);
				m_needsRedraw = true;
			}


			if (MenuItemWithCheckbox("Show parts name", {}, config.showPartName)) {
				obvconfig.WriteBool("showPartName", config.showPartName);
				m_needsRedraw = true;
			}

			if (MenuItemWithCheckbox("Show pins name", {}, config.showPinName)) {
				obvconfig.WriteBool("showPinName", config.showPinName);
				m_needsRedraw = true;
			}

			if (MenuItemWithCheckbox("Show background image", {}, config.showBackgroundImage)) {
				obvconfig.WriteBool("showBackgroundImage", config.showBackgroundImage);
				backgroundImage.enabled = config.showBackgroundImage;
			}

			if (MenuItemWithCheckbox("Fill board", {}, config.boardFill)) {
				obvconfig.WriteBool("boardFill", config.boardFill);
				m_needsRedraw = true;
			}

			if (MenuItemWithCheckbox("Fill parts", {}, config.fillParts)) {
				obvconfig.WriteBool("fillParts", config.fillParts);
				m_needsRedraw = true;
			}

			ImGui::Separator();

			if (MenuItemWithCheckbox("Info Panel", keybindings.getKeyNames("InfoPanel"), config.showInfoPanel)) {
				obvconfig.WriteBool("showInfoPanel", config.showInfoPanel);
			}
			if (ImGui::MenuItem("Part List", keybindings.getKeyNames("PartList").c_str(), m_sidebarView == SidebarView::Parts))
				m_sidebarView = SidebarView::Parts;
			if (ImGui::MenuItem("Net List", keybindings.getKeyNames("NetList").c_str(), m_sidebarView == SidebarView::Nets))
				m_sidebarView = SidebarView::Nets;
			if (ImGui::MenuItem("Components By Size", nullptr, m_sidebarView == SidebarView::ComponentsBySize))
				m_sidebarView = SidebarView::ComponentsBySize;
			if (ImGui::MenuItem("Issues", nullptr, m_sidebarView == SidebarView::Issues))
				m_sidebarView = SidebarView::Issues;


			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Help v##1")) {
			helpControls.menuItem();
			helpAbout.menuItem();

			ImGui::EndMenu();
		}

		// ── sticky set-type menu ──────────────────────────────────────────
		{
			char menuLabel[48];
			if (m_stickyTypeIdx < 0)
				snprintf(menuLabel, sizeof(menuLabel), "Set Type v");
			else
				snprintf(menuLabel, sizeof(menuLabel), "Set Type: %s \xe2\x96\xbe", kStickyTypes[m_stickyTypeIdx].label);
			if (ImGui::BeginMenu(menuLabel)) {
				if (ImGui::MenuItem("Off", nullptr, m_stickyTypeIdx < 0))
					m_stickyTypeIdx = -1;
				ImGui::Separator();
				for (int i = 0; i < kNumStickyTypes; i++) {
					if (ImGui::MenuItem(kStickyTypes[i].label, nullptr, m_stickyTypeIdx == i)) {
						m_stickyTypeIdx = (m_stickyTypeIdx == i) ? -1 : i;
						m_stickyAlignPins = false;
						m_stickyDeletePin = false;
						m_stickyQuickResolve = false;
						m_stickySetNet = false;
						m_padConnectionStart.reset();
					}
				}
				ImGui::EndMenu();
			}
		}

		// Checkbox()/Button() draw their own frame starting at the raw cursor position
		// rather than the text-baseline offset BeginMenu() items use, so within this
		// taller menu bar they'd otherwise render pinned to the top with a gap below.
		// Nudge each one down by half the padding BeginMainMenuBar() added to the bar
		// height, so they sit centered like File/View/Help/Set Type do.
		const float kToolbarFrameYOffset = 8.0f;
		auto centerFrameItem = [&]() { ImGui::SetCursorPosY(ImGui::GetCursorPosY() + kToolbarFrameYOffset); };

		ImGui::SameLine();
		centerFrameItem();
		ImGui::BeginDisabled(!m_validBoard);
		if (ImGui::Checkbox("Align Pins", &m_stickyAlignPins) && m_stickyAlignPins) {
			m_stickyTypeIdx = -1;
			m_stickyDeletePin = false;
			m_stickyQuickResolve = false;
			m_stickySetNet = false;
			m_padConnectionStart.reset();
		}
		ImGui::SetItemTooltip("Click a component with two or more pins or drag a box to align pins. Middle-drag to pan.");
		ImGui::EndDisabled();

		ImGui::SameLine();
		centerFrameItem();
		ImGui::BeginDisabled(!m_validBoard || HasActiveBoardMode());
		if (ImGui::Checkbox("Delete Pin", &m_stickyDeletePin) && m_stickyDeletePin) {
			ClearStickyModes();
			m_stickyDeletePin = true;
		}
		ImGui::SetItemTooltip("Click pins to delete them. Press Esc to exit.");
		ImGui::EndDisabled();

		ImGui::SameLine();
		centerFrameItem();
		ImGui::BeginDisabled(!m_validBoard || HasActiveBoardMode());
		if (ImGui::Checkbox("Quick Resolve", &m_stickyQuickResolve)) {
			m_undoRedoError.clear();
			if (m_stickyQuickResolve) {
				ClearStickyModes();
				m_stickyQuickResolve = true;
			}
		}
		ImGui::SetItemTooltip("Click a pin with a net to resolve its temporary connections. Press Esc to exit.");
		ImGui::EndDisabled();

		ImGui::SameLine();
		centerFrameItem();
		ImGui::BeginDisabled(!m_validBoard || HasActiveBoardMode());
		if (ImGui::Button(m_stickySetNet ? "Stop Set Net" : "Set Net...")) {
			if (m_stickySetNet) m_stickySetNet = false;
			else m_showStickyNetDialog = true;
		}
		ImGui::SetItemTooltip("Choose a net, then click pins to assign it repeatedly.");
		ImGui::EndDisabled();

		// ── undo/redo ───────────────────────────────────────────────────────
		ImGui::SameLine();
		ImGui::Dummy(ImVec2(DPI(8), 1));
		ImGui::SameLine();
		ImGui::TextDisabled("|");
		ImGui::SameLine();
		ImGui::Dummy(ImVec2(DPI(4), 1));
		ImGui::SameLine();
		centerFrameItem();
		ImGui::BeginDisabled(m_undoStack.empty() || m_transformingDaughterboardOutline);
		if (ImGui::Button("Undo")) Undo();
		ImGui::EndDisabled();
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
			const std::string shortcut = keybindings.getKeyNames("Undo");
			if (m_transformingDaughterboardOutline)
				ImGui::SetTooltip("Finish or cancel outline transform to undo");
			else if (!m_undoStack.empty())
				ImGui::SetTooltip("Undo: %s  %s", m_undoStack.back().label.c_str(), shortcut.c_str());
			else
				ImGui::SetTooltip("Nothing to undo  %s", shortcut.c_str());
		}
		ImGui::SameLine();
		centerFrameItem();
		ImGui::BeginDisabled(m_redoStack.empty() || m_transformingDaughterboardOutline);
		if (ImGui::Button("Redo")) Redo();
		ImGui::EndDisabled();
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
			const std::string shortcut = keybindings.getKeyNames("Redo");
			if (m_transformingDaughterboardOutline)
				ImGui::SetTooltip("Finish or cancel outline transform to redo");
			else if (!m_redoStack.empty())
				ImGui::SetTooltip("Redo: %s  %s", m_redoStack.back().label.c_str(), shortcut.c_str());
			else
				ImGui::SetTooltip("Nothing to redo  %s", shortcut.c_str());
		}

		// ── zoom ──────────────────────────────────────────────────────────
		ImGui::SameLine();
		ImGui::Dummy(ImVec2(DPI(12), 1));
		ImGui::SameLine();
		ImGui::TextDisabled("|");
		ImGui::SameLine();
		ImGui::Dummy(ImVec2(DPI(4), 1));
		ImGui::SameLine();
		centerFrameItem();
		if (ImGui::Button(" - ##zoom")) {
			const ImVec2 center = BoardViewportCenter();
			Zoom(center.x, center.y, -config.zoomFactor);
		}
		ImGui::SameLine();
		centerFrameItem();
		if (ImGui::Button(" + ##zoom")) {
			const ImVec2 center = BoardViewportCenter();
			Zoom(center.x, center.y, config.zoomFactor);
		}

		// ── view ──────────────────────────────────────────────────────────
		ImGui::SameLine();
		ImGui::Dummy(ImVec2(DPI(8), 1));
		ImGui::SameLine();
		ImGui::TextDisabled("|");
		ImGui::SameLine();
		ImGui::Dummy(ImVec2(DPI(4), 1));
		ImGui::SameLine();
		centerFrameItem();
		if (ImGui::Button("CCW")) {
			Rotate(-1);
		}
		ImGui::SameLine();
		centerFrameItem();
		if (ImGui::Button("Flip")) {
			FlipBoard();
		}
		ImGui::SameLine();
		centerFrameItem();
		if (ImGui::Button("CW")) {
			Rotate(1);
		}
		ImGui::SameLine();
		centerFrameItem();
		if (ImGui::Button("Reset")) {
			CenterView();
		}
		ImGui::SameLine();
		centerFrameItem();
		if (ImGui::Button("Clear")) {
			ClearAllHighlights();
		}

		if (m_stickyTypeIdx >= 0) {
			ImGui::SameLine();
			ImGui::Dummy(ImVec2(DPI(4), 1));
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "[click to set: %s]", kStickyTypes[m_stickyTypeIdx].label);
		}

		if (m_validBoard && (!m_partHighlighted.empty() || m_pinSelected)) {
			ImGui::SameLine();
			ImGui::Dummy(ImVec2(DPI(4), 1));
			ImGui::SameLine();
			centerFrameItem();
			if (ImGui::Button("Cxn Map")) {
				auto part   = m_pinSelected ? m_pinSelected->GetComponent() : m_partHighlighted[0];
				Net *focus  = m_pinSelected ? m_pinSelected->net : nullptr;
				m_cxnExportRoot     = part;
				m_cxnExportFocusNet = focus;
				m_cxnExportDepth    = 1;
				m_cxnExportJSON     = BuildCxnJSON(part, focus, m_cxnExportDepth);
				m_showCxnExportDialog = true;
			}
		}

		/*
		ImGui::SameLine();
		ImVec2 tz = ImGui::CalcTextSize("Search             ");
		ImGui::PushItemWidth(-tz.x);
		ImGui::Text("Search");
		ImGui::SameLine();
		ImGui::PushItemWidth(-DPI(1));
		if (ImGui::InputText("##ansearch", m_search, 128, 0)) {
		}
		ImGui::PopItemWidth();
		*/

		if (m_showRenameDialog && m_file) {
			ImGui::OpenPopup("Rename##rendiag");
			m_showRenameDialog = false;
		}

		if (m_showVoltageDialog && m_file) {
			ImGui::OpenPopup("Set Voltage##voltdiag");
			m_showVoltageDialog = false;
		}

		if (m_showCxnExportDialog && m_file) {
			ImGui::OpenPopup("Export Connection Map##cxndlg");
			m_showCxnExportDialog = false;
		}

		helpAbout.render();
		helpControls.render();

		programPreferences.render();

		if (colorPreferences.render()) {
			m_needsRedraw = true;
		};

		keyboardPreferences.render();
		if (boardSettings.render()) {
			m_needsRedraw = true;
			m_sizeBucketsDirty = true;
		}

		if (m_showSearch && m_file) {
			ImGui::OpenPopup("Search for Component / Network");
		}

		if (ImGui::BeginPopupModal("Error opening file")) {
			ImGui::Text("There was an error opening the file: %s", m_failedFileOpenName.c_str());
			if (!m_error_msg.empty()) {
				ImGui::Text("%s", m_error_msg.c_str());
			}
			if (ImGui::Button("OK")) {
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		if (m_lastFileOpenWasInvalid) {
			ImGui::OpenPopup("Error opening file");
			m_lastFileOpenWasInvalid = false;
		}

		ImGui::EndMainMenuBar();
	} else {
		ImGui::PopStyleVar();
	}

	if (open_file) {
		filesystem::path filepath;

		if (preset_filename) {
			filepath        = filesystem::u8path(preset_filename);
			preset_filename = NULL;
		} else {
			filepath = show_file_picker(true);

			ImGuiIO &io           = ImGui::GetIO();
			io.MouseDown[0]       = false;
			io.MouseClicked[0]    = false;
			io.MouseClickedPos[0] = ImVec2(0, 0);
		}

		if (!filepath.empty()) {
			LoadFile(filepath);
		}
	}

	ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
	                         ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;

	// ImGui's keyboard navigation is disabled for the boardview area as we use our own key bindings
	ImGuiWindowFlags draw_surface_flags = flags | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus |
		ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavInputs;

	/*
	 * Status footer
	 */
	m_status_height = (DPIF(10.0f) + ImGui::GetFontSize());
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(DPIF(4.0f), DPIF(3.0f)));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::SetNextWindowPos(ImVec2(0, io.DisplaySize.y - m_status_height));
	ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, m_status_height));
	ImGui::Begin("status", nullptr, flags | ImGuiWindowFlags_NoFocusOnAppearing);
	if (!m_undoRedoStatus.empty() && ImGui::GetTime() >= m_undoRedoStatusUntil) {
		m_undoRedoStatus.clear();
		m_undoRedoStatusUntil = 0.0;
	}
	if (IsPlacingReferenceShape()) {
		ImGui::TextUnformatted("Click to place reference shape. Esc or right-click to cancel.");
	} else if (IsPlacingComponent()) {
		ComponentPlacementControls();
	} else if (!m_undoRedoError.empty()) {
		ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.40f, 1.0f), "%s", m_undoRedoError.c_str());
	} else if (m_padConnectionStart) {
		const auto owner = m_padConnectionStart->GetComponent();
		ImGui::Text("Connection from %s pad %s. Click another pad or press Esc to cancel.",
		            owner ? owner->name.c_str() : "", m_padConnectionStart->number.c_str());
	} else if (m_stickyAlignPins) {
		ImGui::TextUnformatted("Align Pins active. Click a component with two or more pins or drag a box.");
	} else if (m_stickyDeletePin) {
		ImGui::TextUnformatted("Delete Pin active. Click pins to delete them. Esc to exit.");
	} else if (m_stickySetNet) {
		ImGui::Text("Set Net: %s. Click pins to assign. Esc to exit.", m_stickyNetOriginal.c_str());
	} else if (m_stickyQuickResolve) {
		ImGui::TextUnformatted("Quick Resolve active. Click a pin with a net. Esc to exit.");
	} else if (!m_undoRedoStatus.empty()) {
		ImGui::TextColored(ImVec4(0.55f, 0.90f, 0.65f, 1.0f), "%s", m_undoRedoStatus.c_str());
	} else if (m_file && m_board && m_selectedNets.size() > 1 && !m_pinSelected) {
		ImGui::Text("%zu nets selected", m_selectedNets.size());
		ImGui::SameLine();
		if (ImGui::SmallButton("Color...##statusnetcol")) OpenNetColorDialog(m_selectedNets);
		ImGui::SameLine();
		if (ImGui::SmallButton("Auto-color...##statusnetauto")) OpenAutoColorNetsDialog(m_selectedNets);
		bool anyColored = false;
		for (const auto &orig : m_selectedNets) {
			if (m_boardState.netColors.count(orig)) { anyColored = true; break; }
		}
		if (anyColored) {
			ImGui::SameLine();
			if (ImGui::SmallButton("Clear colors##statusnetclr")) ClearNetColorsWithUndo(m_selectedNets);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Clear selection##statusnetselclr")) ClearAllHighlights();
	} else if (m_file && m_board && m_pinSelected) {
		auto pin = m_pinSelected;
		if (pin->net) {
			ImGui::Text("Part: %s   Pin: %s   Net: %s   Probe: %d   (%s.)",
			            pin->GetComponent()->name.c_str(),
			            pin->name.c_str(),
			            pin->net->name.c_str(),
			            pin->net->number,
			            pin->GetComponent()->mount_type_str().c_str());
		} else {
			ImGui::Text("Part: %s   Pin: %s   (%s.)",
			            pin->GetComponent()->name.c_str(),
			            pin->name.c_str(),
			            pin->GetComponent()->mount_type_str().c_str());
		}
	} else {
		ImVec2 spos = ImGui::GetMousePos();
		ImVec2 pos  = ScreenToCoord(spos.x, spos.y);
		if (config.showFPS == true) {
			ImGui::Text("FPS: %0.0f ", ImGui::GetIO().Framerate);
			ImGui::SameLine();
		}

		if (debug) {
			ImGui::Text("AnnID:%d ", m_annotation_clicked_id);
			ImGui::SameLine();
		}

		if (config.showPosition == true) {
			ImGui::Text("Position: %.2f, %.2f mm", pos.x * LengthInputs::MmPerMil, pos.y * LengthInputs::MmPerMil);
			ImGui::SameLine();
		}

		{
			if (m_validBoard) {
				ImVec2 s = ImGui::CalcTextSize(fhistory.history[0]);
				ImGui::SameLine(ImGui::GetWindowWidth() - s.x - 20);
				ImGui::Text("%s", fhistory.history[0]);
				ImGui::SameLine();
			}
		}
		ImGui::Text(" ");
	}
	ImGui::End();
	ImGui::PopStyleVar();
	ImGui::PopStyleVar();
	ImGui::PopStyleVar();

	m_menu_height += RenderComponentGeometryWarning();
	UpdateBoardSurface(io.DisplaySize);
	/*
	 * Drawing surface, where the actual PCB/board is plotted out
	 */
	ImGui::SetNextWindowPos(ImVec2(m_sidebar_width, m_menu_height));
	const ImVec4 rect(m_sidebar_width, m_menu_height, m_board_surface.x, m_board_surface.y);
	if (rect.x != m_lastBoardRect.x || rect.y != m_lastBoardRect.y ||
	    rect.z != m_lastBoardRect.z || rect.w != m_lastBoardRect.w) {
		m_lastBoardRect = rect;
		m_needsRedraw = true;
	}

	ImGui::SetNextWindowSize(m_board_surface);

	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, m_colors.backgroundColor);

	ImGui::Begin("surface", nullptr, draw_surface_flags);
	if (m_validBoard) {
		PackageResizeHandles resize;
		if (HandleReferenceShapeInput()) {}
		else if (m_drawingDaughterboardOutline || m_transformingDaughterboardOutline) HandleDaughterboardOutlineInput();
		else if (!resize.HandleInput(*this)) HandleInput();
		backgroundImage.render(*ImGui::GetWindowDrawList(),
			CoordToScreen(backgroundImage.x0(), backgroundImage.y0()),
			CoordToScreen(backgroundImage.x1(), backgroundImage.y1()),
			m_rotation);
		DrawBoard();
		DrawComponentPlacement();
		DrawReferenceShapes();
		DrawDaughterboardOutlines(ImGui::GetWindowDrawList());
		DrawBoardResizePreview(ImGui::GetWindowDrawList());
		if (m_componentMoveActive && m_componentMoving && m_dragging_token == 3) {
			ImDrawList *guide = ImGui::GetWindowDrawList();
			for (const auto &ag : m_componentMoveGuides) {
				const ImVec2 a = (ag.axis == 0) ? CoordToScreen(ag.coord, ag.spanMin)
				                                : CoordToScreen(ag.spanMin, ag.coord);
				const ImVec2 b = (ag.axis == 0) ? CoordToScreen(ag.coord, ag.spanMax)
				                                : CoordToScreen(ag.spanMax, ag.coord);
				const float dx = b.x - a.x;
				const float dy = b.y - a.y;
				const float len = std::hypot(dx, dy);
				if (ag.kind == ComponentSnap::GuideKind::Edge) {
					const ImU32 color = IM_COL32(255, 220, 70, 235);
					guide->AddLine(a, b, color, 1.5f);
					if (len > 1.f) {
						const float tick = DPIF(3.f);
						const float px = -dy / len * tick;
						const float py = dx / len * tick;
						guide->AddLine(ImVec2(a.x - px, a.y - py), ImVec2(a.x + px, a.y + py), color, 1.5f);
						guide->AddLine(ImVec2(b.x - px, b.y - py), ImVec2(b.x + px, b.y + py), color, 1.5f);
					}
				} else {
					const ImU32 color = IM_COL32(95, 220, 255, 235);
					if (len > 1.f) {
						const float ux = dx / len;
						const float uy = dy / len;
						const float dash = DPIF(6.f);
						const float step = dash + DPIF(4.f);
						for (float t = 0.f; t < len; t += step) {
							const float tEnd = std::min(t + dash, len);
							guide->AddLine(ImVec2(a.x + ux * t, a.y + uy * t),
							               ImVec2(a.x + ux * tEnd, a.y + uy * tEnd), color, 1.5f);
						}
					} else {
						guide->AddLine(a, b, color, 1.5f);
					}
					const float dotR = DPIF(2.5f);
					guide->AddCircleFilled(a, dotR, color);
					guide->AddCircleFilled(b, dotR, color);
				}
			}
			for (const auto &sg : m_componentMoveSpacingGuides) {
				if (!sg.first || !sg.second) continue;
				const float offset = 14.f / m_scale;
				const float tick = 5.f / m_scale;
				std::shared_ptr<Component> ordered[3] = {sg.first, m_componentMoving, sg.second};
				std::sort(ordered, ordered + 3, [axis = sg.axis](const std::shared_ptr<Component> &a, const std::shared_ptr<Component> &b) {
					return axis == 0 ? a->centerpoint.x < b->centerpoint.x : a->centerpoint.y < b->centerpoint.y;
				});
				if (sg.axis == 0) {
					float lineY = m_componentMoving->centerpoint.y + offset;
					float firstEdge = ordered[0]->omax.x;
					float middleLow = ordered[1]->omin.x;
					float middleHigh = ordered[1]->omax.x;
					float lastEdge = ordered[2]->omin.x;
					guide->AddLine(CoordToScreen(firstEdge, lineY), CoordToScreen(lastEdge, lineY), IM_COL32(255, 170, 55, 245), 2.f);
					for (float x : {firstEdge, middleLow, middleHigh, lastEdge})
						guide->AddLine(CoordToScreen(x, lineY - tick), CoordToScreen(x, lineY + tick), IM_COL32(255, 190, 80, 245), 2.f);
					guide->AddText(CoordToScreen((firstEdge + lastEdge) * 0.5f, lineY + tick), IM_COL32(255, 190, 80, 255), "equal spacing");
				} else {
					float lineX = m_componentMoving->centerpoint.x + offset;
					float firstEdge = ordered[0]->omax.y;
					float middleLow = ordered[1]->omin.y;
					float middleHigh = ordered[1]->omax.y;
					float lastEdge = ordered[2]->omin.y;
					guide->AddLine(CoordToScreen(lineX, firstEdge), CoordToScreen(lineX, lastEdge), IM_COL32(255, 170, 55, 245), 2.f);
					for (float y : {firstEdge, middleLow, middleHigh, lastEdge})
						guide->AddLine(CoordToScreen(lineX - tick, y), CoordToScreen(lineX + tick, y), IM_COL32(255, 190, 80, 245), 2.f);
					guide->AddText(CoordToScreen(lineX + tick, (firstEdge + lastEdge) * 0.5f), IM_COL32(255, 190, 80, 255), "equal spacing");
				}
			}
			for (const auto &pg : m_componentMovePadGuides) {
				const auto a = CoordToScreen(pg.from.x, pg.from.y);
				const auto b = CoordToScreen(pg.to.x, pg.to.y);
				const ImU32 color = IM_COL32(255, 220, 70, 235);
				guide->AddLine(a, b, color, 1.5f);
				guide->AddCircle(a, DPIF(4.f), color);
				guide->AddCircle(b, DPIF(4.f), color);
				guide->AddText(ImVec2((a.x + b.x) * 0.5f + DPIF(4.f), (a.y + b.y) * 0.5f), color, "pad align");
			}
		}
		// Draw a small board-axis move gizmo for the selected component.
		if (m_stickyTypeIdx < 0 && !IsPlacingComponent() && !m_stickyAlignPins && !m_stickyDeletePin && !m_stickyQuickResolve && !m_stickySetNet && !m_padConnectionStart && !m_componentMoveActive &&
		    m_partHighlighted.size() == 1 && m_partHighlighted[0] &&
		    BoardElementIsVisible(m_partHighlighted[0]) &&
		    !ComponentGeometryIssue(*m_partHighlighted[0])) {
			std::shared_ptr<Component> comp = m_partHighlighted[0];
			ImDrawList *gizmo = ImGui::GetWindowDrawList();
			ImVec2 c = CoordToScreen(comp->centerpoint.x, comp->centerpoint.y);
			ImVec2 x = CoordToScreen(comp->centerpoint.x + 45.f / m_scale, comp->centerpoint.y);
			ImVec2 y = CoordToScreen(comp->centerpoint.x, comp->centerpoint.y + 45.f / m_scale);
			gizmo->AddLine(c, x, IM_COL32(255, 90, 80, 230), 3.f);
			gizmo->AddLine(c, y, IM_COL32(90, 220, 120, 230), 3.f);
			gizmo->AddCircleFilled(x, 4.f, IM_COL32(255, 90, 80, 255));
			gizmo->AddCircleFilled(y, 4.f, IM_COL32(90, 220, 120, 255));
			gizmo->AddText(ImVec2(x.x + 4.f, x.y - 8.f), IM_COL32(255, 120, 110, 255), "X");
			gizmo->AddText(ImVec2(y.x + 4.f, y.y - 8.f), IM_COL32(120, 245, 150, 255), "Y");
		}
		resize.Draw(ImGui::GetWindowDrawList());
		if (m_stickyBoxSelecting) {
			ImDrawList *sdraw = ImGui::GetWindowDrawList();
			ImVec2 bmin(std::min(m_stickyBoxStart.x, m_stickyBoxCurrent.x), std::min(m_stickyBoxStart.y, m_stickyBoxCurrent.y));
			ImVec2 bmax(std::max(m_stickyBoxStart.x, m_stickyBoxCurrent.x), std::max(m_stickyBoxStart.y, m_stickyBoxCurrent.y));
			sdraw->AddRectFilled(bmin, bmax, IM_COL32(255, 178, 51, 40));
			sdraw->AddRect(bmin, bmax, IM_COL32(255, 178, 51, 255));
		}
		if (m_componentMoveActive && m_componentMoving) {
			ImGui::SetNextWindowBgAlpha(0.75f);
			ImGui::SetNextWindowPos(ImVec2(m_sidebar_width + DPIF(20), DPIF(20) + m_menu_height));
			ImGui::Begin("##moveoverlay", nullptr,
			    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
			    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
			    ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove);
			ImGui::Text("Moving: %s (Alt: no snap)", m_componentMoving->name.c_str());
			ImGui::SameLine();
			if (ImGui::Button("Done##movedone")) {
				CommitComponentMove();
			}
			ImGui::SameLine();
			const float cwAngle = ScreenClockwiseToBoardAngle(90.f);
			if (ImGui::SmallButton("↺ CCW")) {
				OrientComponent(m_componentMoving, -cwAngle, false);
				m_componentMoveRotation -= cwAngle;
				ClearComponentMoveSnapState();
				m_needsRedraw = true;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("↻ CW")) {
				OrientComponent(m_componentMoving, cwAngle, false);
				m_componentMoveRotation += cwAngle;
				ClearComponentMoveSnapState();
				m_needsRedraw = true;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Cancel##movecancel")) {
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
			}
			ImGui::End();
		}
		if (m_padMoveActive && m_padMoving && m_padMoveComp) {
			ImGui::SetNextWindowBgAlpha(0.75f);
			ImGui::SetNextWindowPos(ImVec2(m_sidebar_width + DPIF(20), DPIF(20) + m_menu_height));
			ImGui::Begin("##padmoveoverlay", nullptr,
			    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
			    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
			    ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove);
			ImGui::Text("Moving pad %s — click to place, snap=0.127 mm", m_padMoving->number.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("Cancel##padmovecancel")) {
				m_padMoveActive = false;
				m_padMoving.reset();
				m_padMoveComp.reset();
				m_needsRedraw = true;
			}
			ImGui::End();
		}
	}
	ImGui::End();
	ImGui::PopStyleColor();
	ImGui::PopStyleVar(2);

	if (m_drawingDaughterboardOutline || m_transformingDaughterboardOutline) ShowDaughterboardDrawingControls();

	// Overlay
	RenderOverlay();
	ComponentRepairDialog();

	ImGui::PopFont();

	HandlePDFBridgeSelection();

} // main menu bar
