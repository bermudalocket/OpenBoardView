#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "utils.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <map>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

static std::string ShellQuote(const std::string &value) {
#ifdef _WIN32
	std::string quoted = "\"";
	for (char c : value) {
		if (c == '"') quoted += "\\\"";
		else quoted += c;
	}
	quoted += "\"";
	return quoted;
#else
	std::string quoted = "'";
	for (char c : value) {
		if (c == '\'') quoted += "'\\''";
		else quoted += c;
	}
	quoted += "'";
	return quoted;
#endif
}

static bool ExtractDatasheetPins(const std::string &path, const std::shared_ptr<Component> &component,
                                 BoardState &state) {
	if (!component || component->pins.size() == 0) return false;
	std::map<std::string, std::string> pinNumbers;
	for (const auto &pin : component->pins) {
		if (!pin->original_number.empty()) pinNumbers[pin->original_number] = pin->original_number;
	}
	if (pinNumbers.empty()) return false;
	std::string command = "pdftotext -layout " + ShellQuote(path) + " -";
#ifdef _WIN32
	FILE *pipe = _popen(command.c_str(), "r");
#else
	FILE *pipe = popen(command.c_str(), "r");
#endif
	if (!pipe) return false;
	std::map<std::string, std::string> descriptions;
	std::string currentPin;
	size_t currentPinColumn = 0;
	char buffer[4096];
	while (fgets(buffer, sizeof(buffer), pipe)) {
		std::string rawLine(buffer);
		size_t first = rawLine.find_first_not_of(" \t\r\n");
		if (first == std::string::npos) {
			currentPin.clear();
			continue;
		}
		std::istringstream line(rawLine);
		std::string number;
		line >> number;
		const bool pinRow = pinNumbers.find(number) != pinNumbers.end() &&
		                    (currentPin.empty() || first <= currentPinColumn);
		if (pinRow) {
			currentPin = number;
			currentPinColumn = first;
			std::string description;
			std::getline(line, description);
			while (!description.empty() && (description[0] == ' ' || description[0] == '\t' || description[0] == '-' || description[0] == '|'))
				description.erase(description.begin());
			while (!description.empty() && (description.back() == '\n' || description.back() == '\r' || description.back() == ' ' || description.back() == '\t'))
				description.pop_back();
			if (!description.empty()) descriptions[currentPin] = description;
		} else if (!currentPin.empty() && first > currentPinColumn) {
			std::string continuation = rawLine.substr(first);
			while (!continuation.empty() && (continuation.back() == '\n' || continuation.back() == '\r' || continuation.back() == ' ' || continuation.back() == '\t'))
				continuation.pop_back();
			if (!continuation.empty()) descriptions[currentPin] += " " + continuation;
		}
	}
#ifdef _WIN32
	int status = _pclose(pipe);
#else
	int status = pclose(pipe);
#endif
	if (status != 0 || descriptions.empty()) return false;
	for (const auto &entry : descriptions)
		state.SetDatasheetPinDescription(component->original_name, entry.first, entry.second);
	return true;
}

static std::pair<float, float> InfoPaneComponentSize(const std::shared_ptr<Component> &comp,
                                                     const std::array<ImVec2, 4> &outline) {
	if (comp->outline_done) {
		float axisX = 0.f, axisY = 0.f, axisLen = 0.f;
		for (size_t i = 0; i < outline.size(); ++i) {
			const ImVec2 &a = outline[i];
			const ImVec2 &b = outline[(i + 1) % outline.size()];
			float dx = b.x - a.x, dy = b.y - a.y;
			float len = std::sqrt(dx * dx + dy * dy);
			if (len > axisLen) { axisX = dx; axisY = dy; axisLen = len; }
		}
		if (axisLen >= 0.01f) {
			axisX /= axisLen;
			axisY /= axisLen;
			float minW = FLT_MAX, maxW = -FLT_MAX, minH = FLT_MAX, maxH = -FLT_MAX;
			for (const auto &pt : outline) {
				float w = pt.x * axisX + pt.y * axisY;
				float h = pt.x * -axisY + pt.y * axisX;
				minW = std::min(minW, w); maxW = std::max(maxW, w);
				minH = std::min(minH, h); maxH = std::max(maxH, h);
			}
			return {maxW - minW, maxH - minH};
		}
	}

	// Outlines are generated lazily during board drawing. Estimate from pad positions
	// until one exists, and include pad diameters so single-pin components have a size.
	if (comp->pins.empty()) return {0.f, 0.f};
	float minX = FLT_MAX, maxX = -FLT_MAX, minY = FLT_MAX, maxY = -FLT_MAX;
	for (const auto &pin : comp->pins) {
		if (!pin) continue;
		float radius = std::max(0.f, pin->diameter);
		minX = std::min(minX, pin->position.x - radius);
		maxX = std::max(maxX, pin->position.x + radius);
		minY = std::min(minY, pin->position.y - radius);
		maxY = std::max(maxY, pin->position.y + radius);
	}
	return minX == FLT_MAX ? std::make_pair(0.f, 0.f) : std::make_pair(maxX - minX, maxY - minY);
}

struct ComponentSizeBucket {
	std::string label;
	float width;
	float height;
	bool standard;
	std::vector<std::shared_ptr<Component>> components;
};

struct ComponentResizeUndoEntry {
	std::shared_ptr<Component> component;
	float width;
	float height;
	std::string package;
};

static float ComponentSizeDifference(float a, float b) {
	return std::fabs(a - b) / std::max(std::max(a, b), 1.f);
}

static bool ComponentSizeMatches(float width, float height, float targetWidth, float targetHeight, float tolerance) {
	return (ComponentSizeDifference(width, targetWidth) <= tolerance && ComponentSizeDifference(height, targetHeight) <= tolerance) ||
	       (ComponentSizeDifference(width, targetHeight) <= tolerance && ComponentSizeDifference(height, targetWidth) <= tolerance);
}

static bool IsMetricPackagePreset(const std::string &label) {
	static const char *labels[] = {"0201", "0402", "0603", "0805", "1008", "1206", "1210", "2010", "2512"};
	for (const char *candidate : labels) if (label == candidate) return true;
	return false;
}

void BoardView::ShowInfoPane(void) {
	ImGuiIO &io = ImGui::GetIO();
	ImVec2 ds   = io.DisplaySize;

	if (!config.showInfoPanel) return;

	if (m_info_surface.x < DPIF(100)) {
		//	fprintf(stderr,"Too small (%f), set to (%f)\n", width, DPIF(100));
		m_info_surface.x  = DPIF(100) + 1;
		m_board_surface.x = ds.x - m_info_surface.x;
	}

	m_info_surface.y = m_board_surface.y;

	/*
	 * Originally the dialog was to follow the cursor but it proved to be an overkill
	 * to try adjust things to keep it within the bounds of the window so as to not
	 * lose the buttons.
	 *
	 * Now it's kept at a fixed point.
	 */
	ImGui::SetNextWindowPos(ImVec2(ds.x - m_info_surface.x, m_menu_height));
	ImGui::SetNextWindowSize(m_info_surface);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::Begin("Info Panel",
	             NULL,
	             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
	                 ImGuiWindowFlags_NoSavedSettings);

	if ((m_dragging_token == 0) && (io.MousePos.x > m_board_surface.x) && (io.MousePos.x < (m_board_surface.x + DPIF(12.0f)))) {
		ImDrawList *draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(ImVec2(m_board_surface.x, m_menu_height),
		                    ImVec2(m_board_surface.x + DPIF(12.0f), m_board_surface.y + m_menu_height),
		                    ImColor(0x88888888));
		//			DrawHex( draw, io.MousePos, DPIF(10.0f), ImColor(0xFF0000FF) );
	}

	if (ImGui::IsMouseDragging(0)) {
		if ((m_dragging_token == 0) && (io.MouseClickedPos[0].x > m_board_surface.x) &&
		    (io.MouseClickedPos[0].x < (m_board_surface.x + DPIF(20.0f))))
			m_dragging_token = 2; // own it.
		if (m_dragging_token == 2) {
			ImVec2 delta = ImGui::GetMouseDragDelta();
			if ((abs(delta.x) > 500) || (abs(delta.y) > 500)) {
				delta.x = 0;
				delta.y = 0;
			} // If the delta values are crazy just drop them (happens when panning
			// off screen). 500 arbritary chosen
			ImGui::ResetMouseDragDelta();
			m_board_surface.x += delta.x;
			m_info_surface.x = ds.x - m_board_surface.x;
			if (m_board_surface.x < ds.x * 0.66) {
				m_board_surface.x = ds.x * 0.66;
				m_info_surface.x  = ds.x - m_board_surface.x;
			}
			if (delta.x > 0) m_needsRedraw = true;
		}
	} else {
		if (m_dragging_token == 2) {
			config.infoPanelWidth = IDPIF(m_info_surface.x); // Convert back to DPI-independant value
			obvconfig.WriteInt("infoPanelWidth", m_info_surface.x);
		}
		m_dragging_token = 0;
	}

	if (m_board) {
		auto resizeComponents = [this](const std::vector<std::shared_ptr<Component>> &components, float width, float height,
		                              const std::string &package, const std::string &label) {
			std::vector<ComponentResizeUndoEntry> oldStates;
			for (const auto &component : components) {
				if (!component || !component->outline_done) continue;
				auto oldSize = InfoPaneComponentSize(component, component->outline);
				auto packageIt = m_boardState.componentPackages.find(component->original_name);
				oldStates.push_back({component, oldSize.first, oldSize.second,
				                     packageIt == m_boardState.componentPackages.end() ? "" : packageIt->second});
			}
			if (oldStates.empty()) return;
			for (const auto &entry : oldStates) {
				const std::string &original = entry.component->original_name;
				m_boardState.SetComponentPackage(original, package);
				ResizeComponentTo(entry.component, width, height);
				m_boardState.SetComponentSize(original, width, height);
			}
			PushUndo("Resize " + label,
			    [this, oldStates]() {
				    for (const auto &entry : oldStates) {
					    const std::string &original = entry.component->original_name;
					    m_boardState.SetComponentPackage(original, entry.package);
					    ResizeComponentTo(entry.component, entry.width, entry.height);
					    m_boardState.SetComponentSize(original, entry.width, entry.height);
				    }
				    m_needsRedraw = true;
			    },
			    [this, oldStates, width, height, package]() {
				    for (const auto &entry : oldStates) {
					    const std::string &original = entry.component->original_name;
					    m_boardState.SetComponentPackage(original, package);
					    ResizeComponentTo(entry.component, width, height);
					    m_boardState.SetComponentSize(original, width, height);
				    }
				    m_needsRedraw = true;
			    });
			m_needsRedraw = true;
		};
		ImGui::Columns(2);
		ImGui::Text("Pins: %zu", m_board->Pins().size());
		ImGui::Text("Parts: %zu", m_board->Components().size());
		ImGui::NextColumn();
		ImGui::Text("Nets: %zu", m_board->Nets().size());
		ImGui::TextWrapped("Size: %0.2f x %0.2f\"", m_boardWidth / 1000.0f, m_boardHeight / 1000.0f);
		ImGui::Columns(1);
		ImGui::Separator();
		if (ImGui::Checkbox("Zoom on selected net", &config.infoPanelCenterZoomNets)) {
			obvconfig.WriteBool("infoPanelCenterZoomNets", config.infoPanelCenterZoomNets);
		}
		if (ImGui::Checkbox("Select all parts on net", &config.infoPanelSelectPartsOnNet)) {
			obvconfig.WriteBool("infoPanelSelectPartsOnNet", config.infoPanelSelectPartsOnNet);
		}
		ImGui::Separator();
		ImGui::Text("Components by size");
		std::vector<ComponentSizeBucket> buckets;
		for (const auto &component : m_board->Components()) {
			if (!component) continue;
			auto size = InfoPaneComponentSize(component, ComponentDisplayOutline(*component));
			if (size.first <= 0.f || size.second <= 0.f) {
				auto bucket = std::find_if(buckets.begin(), buckets.end(), [](const ComponentSizeBucket &entry) {
					return entry.label == "Unmeasured";
				});
				if (bucket == buckets.end()) {
					buckets.push_back({"Unmeasured", 0.f, 0.f, false, {}});
					bucket = buckets.end() - 1;
				}
				bucket->components.push_back(component);
				continue;
			}

			const QuickResizeButton *nearest = nullptr;
			float nearestDifference = std::numeric_limits<float>::max();
			for (const auto &preset : config.quickResizeButtons) {
				if (!component->outline_done) continue;
				if (!IsMetricPackagePreset(preset.label) || preset.width <= 0.f || preset.height <= 0.f ||
				    (preset.pinCount && component->pins.size() != static_cast<size_t>(preset.pinCount))) continue;
				float difference = std::min(
				    ComponentSizeDifference(size.first, preset.width) + ComponentSizeDifference(size.second, preset.height),
				    ComponentSizeDifference(size.first, preset.height) + ComponentSizeDifference(size.second, preset.width));
				if (difference < nearestDifference) { nearestDifference = difference; nearest = &preset; }
			}
			if (nearest && ComponentSizeMatches(size.first, size.second, nearest->width, nearest->height, 0.06f)) {
				auto bucket = std::find_if(buckets.begin(), buckets.end(), [&](const ComponentSizeBucket &entry) {
					return entry.standard && entry.label == nearest->label;
				});
				if (bucket == buckets.end()) {
					buckets.push_back({nearest->label, nearest->width, nearest->height, true, {}});
					bucket = buckets.end() - 1;
				}
				bucket->components.push_back(component);
				continue;
			}

			// Keep nonstandard geometries grouped when they differ only by small parser rounding.
			auto bucket = std::find_if(buckets.begin(), buckets.end(), [&](const ComponentSizeBucket &entry) {
				return !entry.standard && ComponentSizeMatches(size.first, size.second, entry.width, entry.height, 0.01f);
			});
			if (bucket == buckets.end()) {
				char label[80];
				snprintf(label, sizeof(label), "Other (%.1f x %.1f mil)", size.first, size.second);
				buckets.push_back({label, size.first, size.second, false, {}});
				bucket = buckets.end() - 1;
			}
			bucket->components.push_back(component);
		}
		std::sort(buckets.begin(), buckets.end(), [](const ComponentSizeBucket &a, const ComponentSizeBucket &b) {
			if (a.standard != b.standard) return a.standard;
			if (a.standard) return a.label < b.label;
			if (a.components.size() != b.components.size()) return a.components.size() > b.components.size();
			if (a.width != b.width) return a.width > b.width;
			return a.label < b.label;
		});
		float componentListHeight = std::max(DPIF(100.f), ImGui::GetContentRegionAvail().y * 0.45f);
		bool componentsChildVisible = ImGui::BeginChild("##componentsbysize", ImVec2(0.f, componentListHeight), false);
		if (componentsChildVisible) {
			for (const auto &bucket : buckets) {
				if (!bucket.standard) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.55f, 0.55f, 1.f));
				char header[128];
				snprintf(header, sizeof(header), "%s (%zu)", bucket.label.c_str(), bucket.components.size());
				bool open = ImGui::CollapsingHeader(header);
				if (!bucket.standard) ImGui::PopStyleColor();
				if (!open) continue;
				if (!bucket.standard && bucket.label != "Unmeasured") {
					bool canResizeAll = !bucket.components.empty();
					for (const auto &component : bucket.components)
						canResizeAll = canResizeAll && component->outline_done;
					if (canResizeAll) {
						ImGui::PushID(bucket.label.c_str());
						if (ImGui::BeginCombo("Resize all", "Quick size")) {
							for (const auto &preset : config.quickResizeButtons) {
								if (preset.width <= 0.f || preset.height <= 0.f) continue;
								bool compatible = true;
								for (const auto &component : bucket.components)
									if (preset.pinCount && component->pins.size() != static_cast<size_t>(preset.pinCount)) compatible = false;
								if (!compatible) continue;
								if (ImGui::Selectable(preset.label.c_str())) {
									const std::string package = preset.pinCount == 3 ? "SOT-23-3" : "";
									resizeComponents(bucket.components, preset.width, preset.height, package, bucket.label);
								}
							}
							ImGui::EndCombo();
						}
						ImGui::PopID();
					}
				}
				for (const auto &component : bucket.components) {
					ImGui::PushID(component->original_name.c_str());
					if (ImGui::SmallButton(component->name.c_str())) {
						if (!BoardElementIsVisible(component)) FlipBoard();
						if (component->centerpoint.x || component->centerpoint.y)
							SetTarget(component->centerpoint.x, component->centerpoint.y);
						else if (!component->pins.empty())
							SetTarget(component->pins[0]->position.x, component->pins[0]->position.y);
						m_needsRedraw = true;
					}
					auto currentSize = InfoPaneComponentSize(component, ComponentDisplayOutline(*component));
					if (bucket.standard &&
					    !ComponentSizeMatches(currentSize.first, currentSize.second, bucket.width, bucket.height, 0.003f)) {
						ImGui::SameLine();
						std::string resizeLabel = "Set " + bucket.label;
						if (ImGui::SmallButton(resizeLabel.c_str())) {
							resizeComponents(std::vector<std::shared_ptr<Component>>{component}, bucket.width, bucket.height,
							                 "", component->name);
					}
					}
					ImGui::PopID();
				}
			}
		}
		ImGui::EndChild();
	} else {
		ImGui::Text("No board currently loaded.");
	}

	if (m_partHighlighted.size()) {
		ImGui::Separator();
		ImGui::TextUnformatted((std::to_string(m_partHighlighted.size()) + " parts selected").c_str());

		for (auto part : m_partHighlighted) {

			ImGui::Text(" ");
			{
				const std::string buttonId = "Attach datasheet PDF##" + part->original_name;
				if (ImGui::Button(buttonId.c_str())) {
					const filesystem::path path = show_file_picker();
					if (!path.empty()) {
						if (m_boardState.SetComponentDatasheet(part->original_name, path.string())) {
							if (!ExtractDatasheetPins(path.string(), part, m_boardState))
								SDL_Log("Could not extract pin descriptions from %s; install pdftotext and use a text based datasheet.", path.string().c_str());
						}
					}
				}
				auto datasheet = m_boardState.componentDatasheets.find(part->original_name);
				if (datasheet != m_boardState.componentDatasheets.end()) {
					ImGui::SameLine();
					ImGui::TextWrapped("%s", datasheet->second.c_str());
				}
			}

			if (ImGui::SmallButton(part->name.c_str())) {
				if (!BoardElementIsVisible(part)) FlipBoard();
				if (part->centerpoint.x && part->centerpoint.y) {
					ImVec2 psz;

					/*
					 * Check to see if we need to zoom BACK a bit to fit the part in to view
					 */
					const auto outline = ComponentDisplayOutline(*part);
					psz = ImVec2(abs(outline[2].x - outline[0].x) * m_scale / m_board_surface.x,
					             abs(outline[2].y - outline[0].y) * m_scale / m_board_surface.y);
					if ((psz.x > 1) || (psz.y > 1)) {
						if (psz.x > psz.y) {
							m_scale /= (config.partZoomScaleOutFactor * psz.x);
						} else {
							m_scale /= (config.partZoomScaleOutFactor * psz.y);
						}
					}

					SetTarget(part->centerpoint.x, part->centerpoint.y);
				} else {
					SetTarget(part->pins[0]->position.x, part->pins[0]->position.y);
				}
				m_needsRedraw = 1;
			}
			ImGui::SameLine();
			{
				char bn[128];
				snprintf(bn, sizeof(bn), "Z##%s", part->name.c_str());
				if (ImGui::SmallButton(bn)) {
					if (!BoardElementIsVisible(part)) FlipBoard();
					if (part->centerpoint.x && part->centerpoint.y) {
						ImVec2 psz;

						/*
						 * Check to see if we need to zoom BACK a bit to fit the part in to view
						 */
						const auto outline = ComponentDisplayOutline(*part);
						psz = ImVec2(abs(outline[2].x - outline[0].x) * m_scale / m_board_surface.x,
						             abs(outline[2].y - outline[0].y) * m_scale / m_board_surface.y);
						if (psz.x > psz.y) {
							m_scale /= (config.partZoomScaleOutFactor * psz.x);
						} else {
							m_scale /= (config.partZoomScaleOutFactor * psz.y);
						}

						SetTarget(part->centerpoint.x, part->centerpoint.y);
					} else {
						SetTarget(part->pins[0]->position.x, part->pins[0]->position.y);
					}
					m_needsRedraw = 1;
				}
			}

			ImGui::SameLine();
			ImGui::Text("%zu Pin(s)", part->pins.size());
			ImGui::SameLine();
			{
				char name_and_id[128];
				snprintf(name_and_id, sizeof(name_and_id), "Copy##%s", part->name.c_str());
				if (ImGui::SmallButton(name_and_id)) {
					// std::string speed is no concern here, since button action is not in UI rendering loop
					std::string to_copy = "Number,Name";
					for (const auto &pin : part->pins) {
						to_copy += "\n" + pin->name + "," + (pin->net ? pin->net->name : std::string(""));
					}
					ImGui::SetClipboardText(to_copy.c_str());
				}
			}

			{
				static bool wholeWordsOnly = true;
				static bool caseSensitive = false;
				std::string pdfButtonName = "PDF Search##" + part->name;
				if (ImGui::SmallButton(pdfButtonName.c_str())) {
					pdfBridge.DocumentSearch(part->name, wholeWordsOnly, caseSensitive);
				}
				ImGui::SameLine();
				ImGui::Checkbox("Whole words only", &wholeWordsOnly);
				ImGui::SameLine();
				ImGui::Checkbox("Case sensitive", &caseSensitive);
			}

			if (!part->ic_name.empty()) ImGui::TextWrapped("IC name: %s", part->ic_name.c_str());
			if (!part->top_mark.empty()) ImGui::TextWrapped("Top mark: %s", part->top_mark.c_str());
			if (part->mfgcode.size()) ImGui::TextWrapped("%s", part->mfgcode.c_str());

			const auto &value = m_boardState.GetComponentMeasurement(part->original_name);
			if (!value.empty()) ImGui::Text("Value: %s", FormatMeasurement(value).c_str());
			if (part->component_type == kComponentTypeTransistor) {
				auto it = m_boardState.transistorDetails.find(part->original_name);
				if (it != m_boardState.transistorDetails.end()) {
					const auto &details = it->second;
					const bool preBiased = details.IsPreBiasedBJT();
					ImGui::TextWrapped("Transistor: %s", details.SubtypeLabel());
					if (preBiased && !details.r1.empty()) ImGui::TextWrapped("R1: %s", details.r1.c_str());
					if (preBiased && !details.r2.empty()) ImGui::TextWrapped("R2: %s", details.r2.c_str());
				}
			}

			/*
			 * Generate the pin# and net table
			 */
			ImGui::PushItemWidth(-1);
			std::string str = std::string("##") + part->name;
			ImVec2 listSize;
			int pc = part->pins.size();
			if (pc > 20) pc = 20;
			listSize = ImVec2(m_info_surface.x - DPIF(50), pc * ImGui::GetFontSize() * 1.45);
			if (ImGui::BeginListBox(str.c_str(), listSize)) { //, ImVec2(m_board_surface.x/3 -5, m_board_surface.y/2));
				for (auto pin : part->pins) {
					char ss[1024];
					const char *groundType = pin->net && pin->net->is_ground
					                             ? (pin->net->is_analog_ground ? "[AGND] " : "[GND] ")
					                             : "";
					snprintf(ss, sizeof(ss), "%4s  %s%s", pin->name.c_str(), groundType, pin->net ? pin->net->name.c_str() : "");
					if (ImGui::Selectable(ss, (pin == m_pinSelected))) {
						ClearAllHighlights();

						if ((pin->type == Pin::kPinTypeNotConnected) || (pin->type == Pin::kPinTypeUnkown) || (!pin->net || pin->net->is_ground)) {
							m_partHighlighted.push_back(pin->component);
							// do nothing for now
							//
						} else {
							m_pinSelected = pin;
							for (auto p : m_partHighlighted) {
								pin->component->visualmode = pin->component->CVMNormal;
							};
							m_partHighlighted.push_back(pin->component);
							CenterZoomNet(pin->net->name);
						}
						m_needsRedraw = true;
					}
					ImGui::PushStyleColor(ImGuiCol_Border, 0xffeeeeee);
					ImGui::Separator();
					ImGui::PopStyleColor();
				}
				ImGui::EndListBox();
			}
			ImGui::PopItemWidth();

			// Show voltage info for the selected pin's net
			if (m_pinSelected && m_pinSelected->component == part && m_pinSelected->net) {
				auto vit = m_boardState.netVoltages.find(m_pinSelected->net->original_name);
				if (vit != m_boardState.netVoltages.end()) {
					const auto &ve = vit->second;
					if (ve.has_expected || ve.has_actual) {
						ImGui::Spacing();
						ImGui::Text("Net: %s", m_pinSelected->net->name.c_str());
						if (ve.has_expected) ImGui::Text("  Expected: %gV", ve.expected);
						if (ve.has_actual)   ImGui::Text("  Actual:   %gV", ve.actual);
						if (ve.has_expected && ve.has_actual) {
							bool mismatch;
							if (std::abs(ve.expected) > 0.001f)
								mismatch = std::abs(ve.actual - ve.expected) / std::abs(ve.expected) > config.voltageTolerance;
							else
								mismatch = std::abs(ve.actual - ve.expected) > 0.05f;
							if (mismatch)
								ImGui::TextDisabled("  MISMATCH (tol %.0f%%)", config.voltageTolerance * 100.0f);
							else
								ImGui::TextDisabled("  OK");
						}
					}
				}
			}

		} // for each part in the list
		ImGui::Text(" ");
		ImGui::Separator();
		ImGui::Separator();
		ImGui::Separator();
	}

	ImGui::End();
	ImGui::PopStyleVar();
}
