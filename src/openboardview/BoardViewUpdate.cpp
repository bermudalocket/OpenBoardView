#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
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
	struct StickyTypeEntry { const char *label; const char *prefix; };
	constexpr StickyTypeEntry kStickyTypes[] = {
		{"R", "R"}, {"C", "C"}, {"L", "L"}, {"D", "D"}, {"IC", "U"},
		{"Q", "Q"}, {"Y", "Y"}, {"FL", "FL"}, {"TP", "TP"}, {"DNP", nullptr},
	};
	constexpr int kNumStickyTypes = sizeof(kStickyTypes) / sizeof(kStickyTypes[0]);
}

void BoardView::Update() {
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

	{
		ImGuiStyle &ms = ImGui::GetStyle();
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ms.FramePadding.x, ms.FramePadding.y + 4.0f));
	}
	if (ImGui::BeginMainMenuBar()) {
		// Restore original FramePadding after BeginMainMenuBar has captured the
		// taller bar height — items inside use the original padding, not the expanded one.
		ImGui::PopStyleVar();
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x,
		                                                        ImGui::GetStyle().FramePadding.y - 4.0f));
		m_menu_height = ImGui::GetWindowHeight();

		/*
		 * Create these dialogs, but they're not actually
		 * visible until they're called up by the respective
		 * flags.
		 */
		SearchComponent();
		ContextMenu();
		RenameDialog();
		ICDetailsDialog();
		MeasurementDialog();
		QuickEditDialog();
		VoltageDialog();
		CxnExportDialog();
		FineTuneDialog();
		AddComponentDialog();
		RevisionDialog();

		bool exportBoard = false;
		if (ImGui::BeginMenu("File v")) {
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

			if (ImGui::MenuItem("Add Component...")) {
				if (m_validBoard) {
					m_addComponentRevision = m_boardState.activeRevision;
					m_showAddComponentDialog = true;
				}
			}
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
		if (exportBoard) {
			m_boardExportPath = m_lastFileOpenName + ".json";
			m_boardExportStatus.clear();
			m_boardExportConfirmOverwrite = false;
			ImGui::OpenPopup("Export Board as JSON");
		}
		BoardExportDialog();
		if (m_validBoard) {
			if (ImGui::Button("Add Component")) {
				m_addComponentRevision = m_boardState.activeRevision;
				m_showAddComponentDialog = true;
			}
			AddComponentDialog();
		}
		if (m_validBoard && ImGui::BeginMenu(m_boardState.activeRevision.empty() ? "Revision: All" :
		                                      ("Revision: " + m_boardState.activeRevision).c_str())) {
			if (ImGui::MenuItem("All revisions", nullptr, m_boardState.activeRevision.empty())) {
				m_boardState.SetActiveRevision("");
				m_needsRedraw = true;
			}
			for (const auto &revision : m_boardState.revisions) {
				if (ImGui::MenuItem(revision.c_str(), nullptr, m_boardState.activeRevision == revision)) {
					m_boardState.SetActiveRevision(revision);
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
			MenuItemWithCheckbox("Net List", keybindings.getKeyNames("NetList"), m_showNetList);
			MenuItemWithCheckbox("Part List", keybindings.getKeyNames("PartList"), m_showPartList);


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
					if (ImGui::MenuItem(kStickyTypes[i].label, nullptr, m_stickyTypeIdx == i))
						m_stickyTypeIdx = (m_stickyTypeIdx == i) ? -1 : i;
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

		// ── undo/redo ───────────────────────────────────────────────────────
		ImGui::SameLine();
		ImGui::Dummy(ImVec2(DPI(8), 1));
		ImGui::SameLine();
		ImGui::TextDisabled("|");
		ImGui::SameLine();
		ImGui::Dummy(ImVec2(DPI(4), 1));
		ImGui::SameLine();
		centerFrameItem();
		ImGui::BeginDisabled(m_undoStack.empty());
		if (ImGui::Button("Undo")) Undo();
		ImGui::EndDisabled();
		if (!m_undoStack.empty() && ImGui::IsItemHovered())
			ImGui::SetTooltip("Undo: %s", m_undoStack.back().label.c_str());
		ImGui::SameLine();
		centerFrameItem();
		ImGui::BeginDisabled(m_redoStack.empty());
		if (ImGui::Button("Redo")) Redo();
		ImGui::EndDisabled();
		if (!m_redoStack.empty() && ImGui::IsItemHovered())
			ImGui::SetTooltip("Redo: %s", m_redoStack.back().label.c_str());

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
			Zoom(m_board_surface.x / 2, m_board_surface.y / 2, -config.zoomFactor);
		}
		ImGui::SameLine();
		centerFrameItem();
		if (ImGui::Button(" + ##zoom")) {
			Zoom(m_board_surface.x / 2, m_board_surface.y / 2, config.zoomFactor);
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

		if (m_addComponentMode) {
			ImGui::SameLine();
			ImGui::Dummy(ImVec2(DPI(4), 1));
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "[click to place: %s]", m_addComponentNameBuf);
			ImGui::SameLine();
			centerFrameItem();
			if (ImGui::SmallButton("cancel##addcomp")) m_addComponentMode = false;
		}

		if (m_addBGAMode) {
			ImGui::SameLine();
			ImGui::Dummy(ImVec2(DPI(4), 1));
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f),
			    "[click to place BGA: %s  %dx%d @ %.0fmil]",
			    m_addComponentNameBuf, m_addBGARows, m_addBGACols, m_addBGAPitch);
			ImGui::SameLine();
			centerFrameItem();
			if (ImGui::SmallButton("cancel##addbga")) m_addBGAMode = false;
		}

		if (m_validBoard && (!m_partHighlighted.empty() || m_pinSelected)) {
			ImGui::SameLine();
			ImGui::Dummy(ImVec2(DPI(4), 1));
			ImGui::SameLine();
			centerFrameItem();
			if (ImGui::Button("Cxn Map")) {
				auto part   = m_pinSelected ? m_pinSelected->component : m_partHighlighted[0];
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

		if (m_showContextMenu && m_file && config.showAnnotations) {
			ImGui::OpenPopup("Annotations");
		}

		if (m_showRenameDialog && m_file) {
			ImGui::OpenPopup("Rename##rendiag");
			m_showRenameDialog = false;
		}

		if (m_showMeasurementDialog && m_file) {
			ImGui::OpenPopup("Set Measurement##measdiag");
			m_showMeasurementDialog = false;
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
		if (boardSettings.render()) m_needsRedraw = true;

		if (m_showSearch && m_file) {
			ImGui::OpenPopup("Search for Component / Network");
		}

		if (ImGui::BeginPopupModal("Error opening file")) {
			ImGui::Text("There was an error opening the file: %s", m_lastFileOpenName.c_str());
			if (!m_error_msg.empty()) {
				ImGui::Text("%s", m_error_msg.c_str());
			}
			if (m_file && !m_file->error_msg.empty()) {
				ImGui::Text("%s", m_file->error_msg.c_str());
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

		ImGui::PopStyleVar(); // inner FramePadding restore
		ImGui::EndMainMenuBar();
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
	if (m_file && m_board && m_pinSelected) {
		auto pin = m_pinSelected;
		if (pin->net) {
			ImGui::Text("Part: %s   Pin: %s   Net: %s   Probe: %d   (%s.)",
			            pin->component->name.c_str(),
			            pin->name.c_str(),
			            pin->net->name.c_str(),
			            pin->net->number,
			            pin->component->mount_type_str().c_str());
		} else {
			ImGui::Text("Part: %s   Pin: %s   (%s.)",
			            pin->component->name.c_str(),
			            pin->name.c_str(),
			            pin->component->mount_type_str().c_str());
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
			ImGui::Text("Position: %0.3f\", %0.3f\" (%0.2f, %0.2fmm)", pos.x / 1000, pos.y / 1000, pos.x * 0.0254, pos.y * 0.0254);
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
	if (!config.showInfoPanel) {
		m_board_surface = ImVec2(io.DisplaySize.x, io.DisplaySize.y - (m_status_height + m_menu_height));
	} else {
		m_board_surface = ImVec2(io.DisplaySize.x - m_info_surface.x, io.DisplaySize.y - (m_status_height + m_menu_height));
	}
	/*
	 * Drawing surface, where the actual PCB/board is plotted out
	 */
	ImGui::SetNextWindowPos(ImVec2(0, m_menu_height));
	if (io.DisplaySize.x != m_lastWidth || io.DisplaySize.y != m_lastHeight) {
		//		m_lastWidth   = io.DisplaySize.x;
		//		m_lastHeight  = io.DisplaySize.y;
		m_lastWidth   = m_board_surface.x;
		m_lastHeight  = m_board_surface.y;
		m_needsRedraw = true;
	}

	ImGui::SetNextWindowSize(m_board_surface);

	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, m_colors.backgroundColor);

	ImGui::Begin("surface", nullptr, draw_surface_flags);
	if (m_validBoard) {
		HandleInput();
		backgroundImage.render(*ImGui::GetWindowDrawList(),
			CoordToScreen(backgroundImage.x0(), backgroundImage.y0()),
			CoordToScreen(backgroundImage.x1(), backgroundImage.y1()),
			m_rotation);
		DrawBoard();
		if (m_componentMoveActive && m_componentMoving && m_componentMoveSpacingSnap &&
		    m_componentMoveSpacingFirst && m_componentMoveSpacingSecond) {
			ImDrawList *guide = ImGui::GetWindowDrawList();
			const float offset = 14.f / m_scale;
			const float tick = 5.f / m_scale;
			std::shared_ptr<Component> ordered[3] = {
			    m_componentMoveSpacingFirst, m_componentMoving, m_componentMoveSpacingSecond};
			std::sort(ordered, ordered + 3, [this](const std::shared_ptr<Component> &a, const std::shared_ptr<Component> &b) {
				return m_componentMoveAxis == 1 ? a->centerpoint.x < b->centerpoint.x : a->centerpoint.y < b->centerpoint.y;
			});
			if (m_componentMoveAxis == 1) {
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
		} else if (m_componentMoveActive && m_componentMoving && m_componentMoveSnapTarget) {
			ImDrawList *guide = ImGui::GetWindowDrawList();
			ImVec2 a, b;
			float guideValue = m_componentMoveEdgeSnap ? m_componentMoveSnapGuideValue : m_componentMoveSnapValue;
			if (m_componentMoveAxis == 1) {
				a = CoordToScreen(guideValue, m_componentMoving->centerpoint.y);
				b = CoordToScreen(guideValue, m_componentMoveSnapTarget->centerpoint.y);
			} else {
				a = CoordToScreen(m_componentMoving->centerpoint.x, guideValue);
				b = CoordToScreen(m_componentMoveSnapTarget->centerpoint.x, guideValue);
			}
			guide->AddLine(a, b, IM_COL32(255, 220, 70, 230), 1.5f);
			if (m_componentMoveEdgeSnap)
				guide->AddText(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), IM_COL32(255, 220, 70, 255), "edge align");
		}
		// Draw a small board-axis move gizmo for the selected component.
		if (!m_componentMoveActive && m_partHighlighted.size() == 1 && m_partHighlighted[0] &&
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
		if (m_stickyBoxSelecting) {
			ImDrawList *sdraw = ImGui::GetWindowDrawList();
			ImVec2 bmin(std::min(m_stickyBoxStart.x, m_stickyBoxCurrent.x), std::min(m_stickyBoxStart.y, m_stickyBoxCurrent.y));
			ImVec2 bmax(std::max(m_stickyBoxStart.x, m_stickyBoxCurrent.x), std::max(m_stickyBoxStart.y, m_stickyBoxCurrent.y));
			sdraw->AddRectFilled(bmin, bmax, IM_COL32(255, 178, 51, 40));
			sdraw->AddRect(bmin, bmax, IM_COL32(255, 178, 51, 255));
		}
		if (m_componentMoveActive && m_componentMoving) {
			ImGui::SetNextWindowBgAlpha(0.75f);
			ImGui::SetNextWindowPos(ImVec2(DPIF(20), DPIF(20) + m_menu_height));
			ImGui::Begin("##moveoverlay", nullptr,
			    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
			    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
			    ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove);
			ImGui::Text("Moving: %s", m_componentMoving->name.c_str());
			ImGui::SameLine();
			if (ImGui::Button("Done##movedone")) {
				CommitComponentMove();
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("↺ CCW")) {
				RotateComponentBy(m_componentMoving, -90.f);
				m_componentMoveRotation -= 90.f;
				m_needsRedraw = true;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("↻ CW")) {
				RotateComponentBy(m_componentMoving, 90.f);
				m_componentMoveRotation += 90.f;
				m_needsRedraw = true;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Cancel##movecancel")) {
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
			}
			ImGui::End();
		}
		if (m_padMoveActive && m_padMoving && m_padMoveComp) {
			ImGui::SetNextWindowBgAlpha(0.75f);
			ImGui::SetNextWindowPos(ImVec2(DPIF(20), DPIF(20) + m_menu_height));
			ImGui::Begin("##padmoveoverlay", nullptr,
			    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
			    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
			    ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove);
			ImGui::Text("Moving pad %s — click to place, snap=5", m_padMoving->number.c_str());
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
	ImGui::PopStyleVar();

	// Overlay
	RenderOverlay();
	ComponentRepairDialog();

	ImGui::PopStyleVar();

	ImGui::PopFont();

	HandlePDFBridgeSelection();

} // main menu bar
