#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "history.h"
#include "utf8/utf8.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <climits>
#include <memory>
#include <cstdio>
#define DIR_UP 1
#define DIR_DOWN 2
#define DIR_LEFT 3
#define DIR_RIGHT 4
#ifdef ENABLE_SDL2
#include <SDL.h>
#endif

#include "BRDBoard.h"
#include "Board.h"
#include "FileFormats/ADFile.h"
#include "FileFormats/ASCFile.h"
#include "FileFormats/BDVFile.h"
#include "FileFormats/BRD2File.h"
#include "FileFormats/BRDAllegroFile.h"
#include "FileFormats/BRDFile.h"
#include "FileFormats/BVRFile.h"
#include "FileFormats/BVR3File.h"
#include "FileFormats/CADFile.h"
#include "FileFormats/CAEFile.h"
#include "FileFormats/CSTFile.h"
#include "FileFormats/FZFile.h"
#include "FileFormats/GenCADFile.h"
#include "FileFormats/XZZPCBFile.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "annotations.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h" // For ImGui::FocusWindow()
#include "imgui/misc/cpp/imgui_stdlib.h"

#include "NetList.h"
#include "PartList.h"
#include "BoardState.h"
#include "vectorhulls.h"

#if _MSC_VER
#define stricmp _stricmp
#endif

#ifndef _WIN32
#define stricmp strcasecmp
#endif

BoardView::~BoardView() {
	if (m_validBoard) {
		m_board->Nets().clear();
		m_board->Pins().clear();
		m_board->Components().clear();
		m_board->OutlinePoints().clear();
		m_board->OutlineSegments().clear();
		delete m_file;
		delete m_board;
		m_annotations.Close();
		m_boardState.Close();
		m_validBoard = false;
	}
}

void BoardView::ClearAllHighlights(void) {
	m_pinSelected = nullptr;
	FindNet("");
	FindComponent("");
	ResetSearch();
	m_needsRedraw      = true;
	if (m_board != NULL) {
		for (auto part : m_board->Components()) part->visualmode = part->CVMNormal;
	}
	m_partHighlighted.clear();
	m_pinHighlighted.clear();
}

/** UPDATE Logic region
 *
 *
 *
 *
 */

namespace {
	struct StickyTypeEntry {
		const char *label;
		const char *prefix;
	};
	constexpr StickyTypeEntry kStickyTypes[] = {
		{"R",   "R"}, {"C",  "C"}, {"L",  "L"}, {"D",  "D"},
		{"IC",  "U"}, {"Q",  "Q"}, {"Y",  "Y"}, {"FL", "FL"},
		{"TP",  "TP"},
		{"DNP", nullptr},
	};
	constexpr int kNumStickyTypes = std::size(kStickyTypes);
}
