#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "imgui/imgui.h"

int BoardView::ConfigParse(void) {
	ImGuiStyle &style = ImGui::GetStyle();

	config.readFromConfig(obvconfig);

	setDPI(config.dpi);

	style.AntiAliasedLines = !config.slowCPU;
	style.AntiAliasedFill  = !config.slowCPU;

	// Modern dark theme
	ImGui::StyleColorsDark();
	auto &c = style.Colors;
	c[ImGuiCol_WindowBg]             = ImVec4(0.11f, 0.12f, 0.14f, 1.00f);
	c[ImGuiCol_ChildBg]              = ImVec4(0.11f, 0.12f, 0.14f, 1.00f);
	c[ImGuiCol_MenuBarBg]            = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
	c[ImGuiCol_PopupBg]              = ImVec4(0.13f, 0.14f, 0.17f, 0.97f);
	c[ImGuiCol_Border]               = ImVec4(0.26f, 0.28f, 0.35f, 1.00f);
	c[ImGuiCol_FrameBg]              = ImVec4(0.18f, 0.20f, 0.25f, 1.00f);
	c[ImGuiCol_FrameBgHovered]       = ImVec4(0.26f, 0.45f, 0.72f, 0.35f);
	c[ImGuiCol_FrameBgActive]        = ImVec4(0.26f, 0.45f, 0.72f, 0.60f);
	c[ImGuiCol_TitleBg]              = ImVec4(0.11f, 0.12f, 0.14f, 1.00f);
	c[ImGuiCol_TitleBgActive]        = ImVec4(0.16f, 0.30f, 0.52f, 1.00f);
	c[ImGuiCol_ScrollbarBg]          = ImVec4(0.09f, 0.10f, 0.12f, 1.00f);
	c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.28f, 0.30f, 0.38f, 1.00f);
	c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.36f, 0.50f, 0.72f, 1.00f);
	c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.45f, 0.62f, 0.88f, 1.00f);
	c[ImGuiCol_Button]               = ImVec4(0.22f, 0.38f, 0.62f, 0.55f);
	c[ImGuiCol_ButtonHovered]        = ImVec4(0.26f, 0.48f, 0.78f, 0.85f);
	c[ImGuiCol_ButtonActive]         = ImVec4(0.18f, 0.38f, 0.70f, 1.00f);
	c[ImGuiCol_Header]               = ImVec4(0.22f, 0.38f, 0.62f, 0.45f);
	c[ImGuiCol_HeaderHovered]        = ImVec4(0.26f, 0.48f, 0.78f, 0.70f);
	c[ImGuiCol_HeaderActive]         = ImVec4(0.18f, 0.38f, 0.70f, 1.00f);
	c[ImGuiCol_Separator]            = ImVec4(0.28f, 0.30f, 0.38f, 1.00f);
	c[ImGuiCol_SeparatorHovered]     = ImVec4(0.26f, 0.48f, 0.78f, 0.70f);
	c[ImGuiCol_SeparatorActive]      = ImVec4(0.26f, 0.48f, 0.78f, 1.00f);
	c[ImGuiCol_CheckMark]            = ImVec4(0.45f, 0.80f, 1.00f, 1.00f);
	c[ImGuiCol_Tab]                  = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
	c[ImGuiCol_TabHovered]           = ImVec4(0.26f, 0.48f, 0.78f, 0.70f);
	c[ImGuiCol_TabActive]            = ImVec4(0.22f, 0.38f, 0.62f, 1.00f);
	c[ImGuiCol_Tab]                  = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
	style.WindowRounding    = 6.0f;
	style.FrameRounding     = 4.0f;
	style.PopupRounding     = 4.0f;
	style.ScrollbarRounding = 4.0f;
	style.GrabRounding      = 4.0f;
	style.TabRounding       = 4.0f;
	style.ChildRounding     = 4.0f;
	style.FramePadding      = ImVec2(6.0f, 3.0f);
	style.ItemSpacing       = ImVec2(8.0f, 4.0f);
	style.ScrollbarSize     = 12.0f;
	style.GrabMinSize       = 8.0f;
	style.WindowBorderSize  = 1.0f;
	style.FrameBorderSize   = 0.0f;

	m_info_surface.x = DPIF(config.infoPanelWidth); // Convert to DPI-dependent value
	backgroundImage.enabled = config.showBackgroundImage;

	m_colors.readFromConfig(obvconfig);
	keybindings.readFromConfig(obvconfig);

	return 0;
}
