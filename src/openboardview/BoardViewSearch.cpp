#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "imgui/imgui.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {
constexpr size_t kSearchResultLimit = 30;
}

const BoardView::SearchPreview &BoardView::UpdateSearchPreview(int column) {
	auto &preview = m_searchPreviews[column];
	const char *query = m_search[column];
	const auto mode = searcher.mode();
	const bool details = searcher.configSearchDetails();
	if (preview.query == query && preview.mode == mode && preview.components == m_searchComponents &&
	    preview.nets == m_searchNets && preview.details == details &&
	    preview.partVersion == m_partListVersion && preview.netVersion == m_netListVersion &&
	    (!details || preview.detailsVersion == m_searchDetailsVersion)) return preview;

	preview = {};
	preview.query = query;
	preview.mode = mode;
	preview.components = m_searchComponents;
	preview.nets = m_searchNets;
	preview.details = details;
	preview.partVersion = m_partListVersion;
	preview.netVersion = m_netListVersion;
	preview.detailsVersion = m_searchDetailsVersion;
	if (preview.query.empty()) return preview;

	if (preview.components) preview.parts = searcher.parts(query, kSearchResultLimit);
	if (preview.nets) preview.networks = searcher.nets(query, kSearchResultLimit);
	if (!preview.HasMatches()) {
		if (preview.components) preview.suggestedParts = scparts.suggest(query, kSearchResultLimit);
		if (preview.nets) preview.suggestedNets = scnets.suggest(query, kSearchResultLimit);
	}
	return preview;
}

const char *getcname(const std::string &name) {
	return name.c_str();
}

template <class T>
const char *getcname(const T &t) {
	return t->name.c_str();
}

template <class T>
bool BoardView::ShowSearchResults(const std::vector<T> &results, char *search, size_t limit,
                                  void (BoardView::*onSelect)(const char *)) {
	for (size_t i = 0; i < std::min(results.size(), limit); ++i) {
		const char *name = getcname(results[i]);
		ImGui::PushID(static_cast<int>(i));
		const bool selected = ImGui::Selectable(name, false);
		ImGui::PopID();
		if (selected) {
			const std::string selectedName = name;
			(this->*onSelect)(selectedName.c_str());
			snprintf(search, 128, "%s", selectedName.c_str());
			return true;
		}
	}
	return false;
}

void BoardView::SearchColumnGenerate(const std::string &title, const SearchPreview &results, char *search) {
	if (!ImGui::BeginListBox(title.c_str())) return;
	if (results.HasMatches()) {
		ImGui::PushID("parts");
		const bool selected = ShowSearchResults(results.parts, search, kSearchResultLimit, &BoardView::FindComponent);
		ImGui::PopID();
		if (!selected) {
			ImGui::PushID("nets");
			ShowSearchResults(results.networks, search, kSearchResultLimit, &BoardView::FindNet);
			ImGui::PopID();
		}
	} else if (!results.suggestedParts.empty() || !results.suggestedNets.empty()) {
		ImGui::TextUnformatted("Did you mean...");
		const auto reserved = std::min(results.suggestedNets.size(), kSearchResultLimit / 2);
		const auto parts = std::min(results.suggestedParts.size(), kSearchResultLimit - reserved);
		ImGui::PushID("parts");
		const bool selected = ShowSearchResults(results.suggestedParts, search, parts, &BoardView::FindComponent);
		ImGui::PopID();
		if (!selected) {
			ImGui::PushID("nets");
			ShowSearchResults(results.suggestedNets, search, kSearchResultLimit - parts, &BoardView::FindNet);
			ImGui::PopID();
		}
	}
	ImGui::EndListBox();
}

void BoardView::SearchComponent(void) {
	bool dummy = true;
	ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x/2, DPI(100)), 0, ImVec2(0.5f, 0.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	if (ImGui::BeginPopupModal("Search for Component / Network",
	                           &dummy,
	                           ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
		//		char cs[128];
		const char *first_button[] = {m_search[0], m_search[1], m_search[2]};

		bool search_params_changed = m_showSearch; //treat initiail popup reopening similar to later search option changes
		if (m_showSearch) {
			m_showSearch       = false;
			//			fprintf(stderr, "Tooltips disabled\n");
		}

		// Column 1, implied.
		//
		//
		if (ImGui::Button("Search")) {
			// FindComponent(first_button);
			SearchCompound(first_button[0]);
			SearchCompoundNoClear(first_button[1]);
			SearchCompoundNoClear(first_button[2]);
			CenterZoomSearchResults();
			ImGui::CloseCurrentPopup();
		} // search button

		ImGui::SameLine();
		if (ImGui::Button("Reset")) {
			FindComponent("");
			ResetSearch();
		} // reset button

		ImGui::SameLine();
		if (ImGui::Button("Exit") || keybindings.isPressed("CloseDialog")) {
			FindComponent("");
			ResetSearch();
			ImGui::CloseCurrentPopup();
		} // exit button

		ImGui::SameLine();
		//		ImGui::Dummy(ImVec2(DPI(200), 1));
		//		ImGui::SameLine();
		ImGui::PushItemWidth(-1);
		ImGui::Text("ENTER: Search, ESC: Exit, TAB: next field");

		{
			ImGui::Separator();
			search_params_changed |= ImGui::Checkbox("Components", &m_searchComponents);

			ImGui::SameLine();
			search_params_changed |= ImGui::Checkbox("Nets", &m_searchNets);

			ImGui::SameLine();
			search_params_changed |= ImGui::Checkbox("Including details", &searcher.configSearchDetails());

			ImGui::Text(" Search mode: ");
			ImGui::SameLine();
			if (ImGui::RadioButton("Substring", searcher.isMode(SearchMode::Sub))) {
				search_params_changed = true;
				searcher.setMode(SearchMode::Sub);
			}
			ImGui::SameLine();
			if (ImGui::RadioButton("Prefix", searcher.isMode(SearchMode::Prefix))) {
				search_params_changed = true;
				searcher.setMode(SearchMode::Prefix);
			}
			ImGui::SameLine();
			ImGui::PushItemWidth(-1);
			if (ImGui::RadioButton("Whole", searcher.isMode(SearchMode::Whole))) {
				search_params_changed = true;
				searcher.setMode(SearchMode::Whole);
			}
			ImGui::PopItemWidth();
		}

		ImGui::Separator();

		ImGui::Columns(3);

		for (int i = 0; i < 3; i++) {
			std::string ui_number   = std::to_string(i + 1); // visual UI number is 1-based unlike 0-based indexing
			std::string title       = "Item #" + ui_number;
			std::string searchLabel = "##search" + ui_number;
			ImGui::Text("%s", title.c_str());

			ImGui::PushItemWidth(-1);

			const auto &preview = m_searchPreviews[i];
			const bool miss = m_search[i][0] && preview.query == m_search[i] && !preview.HasMatches();
			if (miss) ImGui::PushStyleColor(ImGuiCol_FrameBg, 0xFF6666FF);
			const bool textChanged = ImGui::InputText(searchLabel.c_str(), m_search[i], sizeof(m_search[i]),
			    ImGuiInputTextFlags_CharsNoBlank | (m_search[i][0] ? ImGuiInputTextFlags_AutoSelectAll : 0));
			if (miss) ImGui::PopStyleColor();
			if (ImGui::IsItemActivated()) {
				// user activates another column
				m_active_search_column = i;
				search_params_changed  = true;
			}

			bool this_column_active = i == m_active_search_column;

			if (textChanged || (search_params_changed && this_column_active)) SearchCompound(m_search[i]);

			ImGui::PopItemWidth();

			if (!ImGui::IsItemDeactivated() && this_column_active &&
			    ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsAnyItemActive() &&
			    !ImGui::IsMouseClicked(0)) {
				ImGui::SetKeyboardFocusHere(-1);
			} // set keyboard focus back to active colun input-text after other type of element was clicked

			ImGui::PushItemWidth(-1);
			const auto &results = UpdateSearchPreview(i);
			if (!results.query.empty()) SearchColumnGenerate("##SC" + ui_number, results, m_search[i]);
			ImGui::PopItemWidth();
			if (i == 1)
				ImGui::PushItemWidth(DPI(500));
			else if (i == 2)
				ImGui::PopItemWidth();

			ImGui::NextColumn();
		}

		ImGui::PopItemWidth();

		ImGui::Columns(1); // reset back to single column mode
		ImGui::Separator();

		// Enter and Esc close the search:
		if (keybindings.isPressed("Accept")) {
			// SearchCompound(first_button);
			// SearchCompoundNoClear(first_button2);
			// SearchCompoundNoClear(first_button3);
			SearchCompound(m_search[0]);
			SearchCompoundNoClear(m_search[1]);
			SearchCompoundNoClear(m_search[2]);
			CenterZoomSearchResults();
			ImGui::CloseCurrentPopup();
		} // response to keyboard ENTER

		ImGui::EndPopup();
	}
	ImGui::PopStyleVar();
}

void BoardView::ResetSearch() {
	for (int i = 0; i < 3; i++) m_search[i][0] = '\0';
	m_active_search_column = 0;
	m_searchPreviews = {};
}
