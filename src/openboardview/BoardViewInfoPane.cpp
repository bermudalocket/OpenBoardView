#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "LengthInputs.h"
#include "NetColor.h"
#include "utils.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

#include <SDL.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <map>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <vector>

static std::vector<std::string> ManufacturerNames(const BoardState &state) {
	static const char *const common[] = {
	    "Analog Devices", "AVX", "Bourns", "Broadcom", "Diodes Incorporated", "Infineon",
	    "Intel", "KEMET", "KYOCERA AVX", "Littelfuse", "Maxim Integrated", "Microchip",
	    "Molex", "Monolithic Power Systems", "Murata", "Nexperia", "Nichicon", "NXP",
	    "onsemi", "Panasonic", "Renesas", "ROHM", "Samsung Electro-Mechanics",
	    "Skyworks", "STMicroelectronics", "Taiyo Yuden", "TDK", "TE Connectivity",
	    "Texas Instruments", "Toshiba", "Vishay", "Würth Elektronik", "Yageo"
	};
	auto alphabetical = [](const std::string &a, const std::string &b) { return SDL_strcasecmp(a.c_str(), b.c_str()) < 0; };
	std::set<std::string, decltype(alphabetical)> names(alphabetical);
	for (const auto &entry : state.componentSources)
		if (!entry.second.manufacturer.empty()) names.insert(entry.second.manufacturer);
	for (const auto &part : state.bomParts)
		if (!part.metadata.source.manufacturer.empty()) names.insert(part.metadata.source.manufacturer);
	names.insert(std::begin(common), std::end(common));
	return {names.begin(), names.end()};
}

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

std::pair<float, float> BoardView::ComponentFootprintSize(const Component &part) const {
	if (part.outline_done) {
		const auto outline = ComponentDisplayOutline(part);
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
	if (part.pins.empty()) return {0.f, 0.f};
	float minX = FLT_MAX, maxX = -FLT_MAX, minY = FLT_MAX, maxY = -FLT_MAX;
	for (const auto &pin : part.pins) {
		if (!pin) continue;
		float radius = std::max(0.f, pin->diameter);
		minX = std::min(minX, pin->position.x - radius);
		maxX = std::max(maxX, pin->position.x + radius);
		minY = std::min(minY, pin->position.y - radius);
		maxY = std::max(maxY, pin->position.y + radius);
	}
	return minX == FLT_MAX ? std::make_pair(0.f, 0.f) : std::make_pair(maxX - minX, maxY - minY);
}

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

void BoardView::RebuildSizeBuckets() {
	auto &buckets = m_sizeBuckets;
	buckets.clear();
	for (const auto &component : m_board->Components()) {
		if (!component) continue;
		auto size = ComponentFootprintSize(*component);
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
			snprintf(label, sizeof(label), "Other (%.3f x %.3f mm)", size.first * LengthInputs::MmPerMil, size.second * LengthInputs::MmPerMil);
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
}

void BoardView::ShowComponentsBySize() {
	const auto &presets = config.quickResizeButtons;
	if (m_sizeBucketsDirty || !std::equal(presets.begin(), presets.end(), m_sizeBucketPresets.begin(), m_sizeBucketPresets.end(),
	    [](const QuickResizeButton &a, const QuickResizeButton &b) {
		    return a.label == b.label && a.width == b.width && a.height == b.height && a.pinCount == b.pinCount;
	    })) {
		RebuildSizeBuckets();
		m_sizeBucketPresets = presets;
		m_sizeBucketsDirty = false;
	}
	for (const auto &bucket : m_sizeBuckets) {
		if (!bucket.standard) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.55f, 0.55f, 1.f));
		char header[128];
		snprintf(header, sizeof(header), "%s (%zu)###%s", bucket.label.c_str(), bucket.components.size(), bucket.label.c_str());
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
							DoResizeComponents(bucket.components, preset.width, preset.height, package, bucket.label);
						}
					}
					ImGui::EndCombo();
				}
				ImGui::PopID();
			}
		}
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(bucket.components.size()));
		while (clipper.Step()) {
			for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
				const auto &component = bucket.components[row];
				ImGui::PushID(component->original_name.c_str());
				if (ImGui::SmallButton(component->name.c_str())) {
					ClearAllHighlights();
					m_partHighlighted.push_back(component);
					component->visualmode = component->CVMSelected;
					if (!BoardElementIsVisible(component)) FlipBoard();
					if (component->centerpoint.x || component->centerpoint.y)
						SetTarget(component->centerpoint.x, component->centerpoint.y);
					else if (!component->pins.empty())
						SetTarget(component->pins[0]->position.x, component->pins[0]->position.y);
					m_needsRedraw = true;
				}
				auto currentSize = ComponentFootprintSize(*component);
				if (bucket.standard &&
				    !ComponentSizeMatches(currentSize.first, currentSize.second, bucket.width, bucket.height, 0.003f)) {
					ImGui::SameLine();
					std::string resizeLabel = "Set " + bucket.label;
					if (ImGui::SmallButton(resizeLabel.c_str())) {
						DoResizeComponents({component}, bucket.width, bucket.height, "", component->name);
				}
				}
				ImGui::PopID();
			}
		}
	}
}

void BoardView::ShowInfoPane(void) {
	if (!config.showInfoPanel) {
		if (m_dragging_token == 2) m_dragging_token = 0;
		return;
	}

	const ImGuiIO &io = ImGui::GetIO();
	const float left = io.DisplaySize.x - m_info_surface.x;
	const float bottom = m_menu_height + m_info_surface.y;
	ImGui::SetNextWindowPos(ImVec2(left, m_menu_height));
	ImGui::SetNextWindowSize(m_info_surface);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::Begin("Info Panel",
	             NULL,
	             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
	                 ImGuiWindowFlags_NoSavedSettings);

	if (m_dragging_token == 0 && ImGui::IsWindowHovered() && io.MousePos.x < left + DPIF(12.f)) {
		ImDrawList *draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(ImVec2(left, m_menu_height),
		                    ImVec2(left + DPIF(12.f), bottom),
		                    ImColor(0x88888888));
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
	}

	if (ImGui::IsMouseDragging(0)) {
		const ImVec2 start = io.MouseClickedPos[0];
		if (m_dragging_token == 0 && start.x >= left && start.x < left + DPIF(12.f) &&
		    start.y >= m_menu_height && start.y < bottom)
			m_dragging_token = 2;
		if (m_dragging_token == 2) {
			const float delta = ImGui::GetMouseDragDelta().x;
			ImGui::ResetMouseDragDelta();
			if (delta != 0.f && std::abs(delta) < 500.f) {
				config.infoPanelWidth = static_cast<int>(std::round(IDPIF(m_info_surface.x - delta)));
				m_needsRedraw = true;
			}
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		}
	} else if (!ImGui::IsMouseDown(0) && m_dragging_token == 2) {
		config.infoPanelWidth = static_cast<int>(std::round(IDPIF(m_info_surface.x)));
		obvconfig.WriteInt("infoPanelWidth", config.infoPanelWidth);
		m_dragging_token = 0;
	}

	if (ImGui::BeginTabBar("##infoTabs")) {
		if (ImGui::BeginTabItem("Component Info")) {
			if (ImGui::BeginChild("##componentInfo")) ShowComponentInfo();
			ImGui::EndChild();
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("BOM")) {
			if (ImGui::BeginChild("##bom")) ShowBOMPane();
			ImGui::EndChild();
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	ImGui::End();
	ImGui::PopStyleVar();
}

void BoardView::ShowComponentInfo() {
	auto part = m_componentInfo.component.lock();
	const bool hasSelection = !m_partHighlighted.empty();
	if (hasSelection) {
		if (!contains(part, m_partHighlighted)) part = m_partHighlighted.back();
		if (m_partHighlighted.size() > 1) {
			ImGui::SetNextItemWidth(-1.f);
			if (ImGui::BeginCombo("##inspectedComponent", part->name.c_str())) {
				for (const auto &candidate : m_partHighlighted) {
					ImGui::PushID(candidate->original_name.c_str());
					if (ImGui::Selectable(candidate->name.c_str(), part == candidate)) part = candidate;
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
		}
		if (m_componentInfo.component.lock() != part) {
			m_componentInfo = {};
			m_componentInfo.component = part;
			ImGui::SetScrollY(0.f);
		}
		ImGui::PushID(part->original_name.c_str());
		ShowComponentDetails(part);
		ShowComponentPins(part);
		ImGui::PopID();
	} else {
		m_componentInfo = {};
	}

	if (!m_board) {
		ImGui::TextUnformatted("No board currently loaded.");
	} else if (!hasSelection || ImGui::CollapsingHeader("Board information")) {
		ImGui::Columns(2);
		ImGui::Text("Pins: %zu", m_board->Pins().size());
		ImGui::Text("Parts: %zu", m_board->Components().size());
		ImGui::NextColumn();
		ImGui::Text("Nets: %zu", m_board->Nets().size());
		ImGui::TextWrapped("Size: %.2f x %.2f mm", m_boardWidth * LengthInputs::MmPerMil, m_boardHeight * LengthInputs::MmPerMil);
		ImGui::Columns(1);
		if (ImGui::SmallButton("Resize Board...")) OpenResizeBoardDialog();
		ImGui::Separator();
		if (ImGui::Checkbox("Zoom on selected net", &config.infoPanelCenterZoomNets)) {
			obvconfig.WriteBool("infoPanelCenterZoomNets", config.infoPanelCenterZoomNets);
		}
		if (ImGui::Checkbox("Select all parts on net", &config.infoPanelSelectPartsOnNet)) {
			obvconfig.WriteBool("infoPanelSelectPartsOnNet", config.infoPanelSelectPartsOnNet);
		}
	}
}

void BoardView::ShowComponentDetails(const std::shared_ptr<Component> &part) {
	const auto &original = part->original_name;
	const bool focus = ImGui::SmallButton(part->name.c_str());
	ImGui::SameLine();
	const bool zoom = ImGui::SmallButton("Zoom");
	if (focus || zoom) {
		if (!BoardElementIsVisible(part)) FlipBoard(1);
		const auto outline = ComponentDisplayOutline(*part);
		const float ratio = std::max(std::abs(outline[2].x - outline[0].x) * m_scale / m_board_surface.x,
		                             std::abs(outline[2].y - outline[0].y) * m_scale / m_board_surface.y);
		if (ratio > 1.f || (zoom && ratio > 0.f)) m_scale /= config.partZoomScaleOutFactor * ratio;
		if (part->centerpoint.x || part->centerpoint.y || part->pins.empty())
			SetTarget(part->centerpoint.x, part->centerpoint.y);
		else
			SetTarget(part->pins.front()->position.x, part->pins.front()->position.y);
		m_needsRedraw = true;
	}
	ImGui::TextWrapped("%s · %s", GetTypeEntry(part->component_type).displayName, part->mount_type_str().c_str());
	if (part->component_type == kComponentTypeIC) ShowKiCadExportControl(*part);
	if (!part->is_dummy()) {
		if (ImGui::Button("Export Subgraph")) {
			const std::string json = BuildSubgraphJSON(part);
			m_componentInfo.subgraphExportStatus = SDL_SetClipboardText(json.c_str()) == 0
			    ? "Subgraph JSON copied." : "Could not copy subgraph JSON to the clipboard.";
		}
		ImGui::SetItemTooltip("Copy nearby circuit connectivity as JSON.");
		if (m_componentInfo.subgraphExportStatus) ImGui::TextWrapped("%s", m_componentInfo.subgraphExportStatus);
	}
	if (!part->is_dummy() && part->component_type != kComponentTypeTestPad) ShowBOMControls(part);
	const auto type = part->component_type;
	auto package = m_boardState.componentPackages.find(original);
	if (package != m_boardState.componentPackages.end()) ImGui::TextWrapped("Package %s", package->second.c_str());
	if (part->is_dummy() || type == kComponentTypeTestPad) return;

	auto field = [&](ComponentTextEditor &editor, const char *label, const char *hint, const std::string &saved,
	                 const std::string &scope, const std::function<bool(const std::string &)> &save,
	                 const std::vector<std::string> *suggestions = nullptr) {
		editor.Sync({original, scope}, saved);
		if (TextFieldWithApply(label, hint, editor.draft, saved, true, editor.error, suggestions)) {
			if (save(editor.draft)) editor = {};
			else editor.error = "Could not save this field.";
		}
		if (editor.error) ImGui::TextWrapped("%s", editor.error);
	};

	if (SupportsComponentValue(type)) {
		const auto &revision = m_boardState.activeRevision;
		const auto &boardValue = m_boardState.GetAssignedComponentMeasurement(original, "");
		const char *valueLabel = "Value";
		std::string valueHint;
		switch (type) {
			case kComponentTypeResistor: valueLabel = "Resistance"; valueHint = "e.g. 10 kΩ"; break;
			case kComponentTypeCapacitor: valueLabel = "Capacitance"; valueHint = "e.g. 100 nF"; break;
			case kComponentTypeInductor:
			case kComponentTypeRFInductor: valueLabel = "Inductance"; valueHint = "e.g. 2.2 µH"; break;
			case kComponentTypeFerriteBead: valueLabel = "Impedance"; valueHint = "e.g. 600 Ω at 100 MHz"; break;
			case kComponentTypeFuse: valueLabel = "Current rating"; valueHint = "e.g. 2 A"; break;
			case kComponentTypeCrystal: valueLabel = "Frequency"; valueHint = "e.g. 32 MHz"; break;
			default: break;
		}
		if (!revision.empty()) {
			ImGui::TextDisabled("Value for %s", revision.c_str());
			if (!boardValue.empty()) valueHint = "Board default: " + boardValue;
		}
		field(m_componentInfo.value, valueLabel, valueHint.c_str(), m_boardState.GetAssignedComponentMeasurement(original, revision), revision,
		    [&](const std::string &value) { return ChangeComponentValue(*part, revision, NormalizeMeasurement(value, type)); });
	}
	if (m_componentInfo.manufacturerNames.empty() || m_componentInfo.sourceVersion != m_searchDetailsVersion ||
	    m_componentInfo.bomCount != m_boardState.bomParts.size()) {
		m_componentInfo.manufacturerNames = ManufacturerNames(m_boardState);
		m_componentInfo.sourceVersion = m_searchDetailsVersion;
		m_componentInfo.bomCount = m_boardState.bomParts.size();
	}
	field(m_componentInfo.manufacturer, "Manufacturer", "e.g. Murata", part->manufacturer, "",
	    [&](const std::string &value) { return ChangeComponentSource(part, {value, part->part_number}); },
	    &m_componentInfo.manufacturerNames);
	field(m_componentInfo.partNumber, "Part number", part->mfgcode.c_str(), part->part_number, "",
	    [&](const std::string &value) { return ChangeComponentSource(part, {part->manufacturer, value}); });
	if (type == kComponentTypeIC || !part->ic_name.empty()) {
		field(m_componentInfo.name, "Name", "", part->ic_name, "",
		    [&](const std::string &value) { return ChangeComponentICDetails(original, {value, part->top_mark}); });
	}
	if (type == kComponentTypeIC || type == kComponentTypeTransistor || IsDiodeType(type) || !part->top_mark.empty()) {
		field(m_componentInfo.topMark, "Top mark", "", part->top_mark, "",
		    [&](const std::string &value) { return ChangeComponentICDetails(original, {part->ic_name, value}); });
	}
	RenderComponentProperties(*part, m_componentInfo.properties, true);
}

void BoardView::ShowComponentPins(const std::shared_ptr<Component> &part) {
	ImGui::SeparatorText("Pins");
	ImGui::Text("%zu", part->pins.size());
	ImGui::SameLine();
	if (ImGui::SmallButton("Copy pins")) {
		std::string toCopy = "Number,Name";
		for (const auto &pin : part->pins)
			toCopy += "\n" + pin->name + "," + (pin->net ? pin->net->name : "");
		ImGui::SetClipboardText(toCopy.c_str());
	}

	// Collect any currently multi-selected nets that belong to this component
	std::vector<std::string> selectedPartNets;
	if (!m_selectedNets.empty()) {
		std::set<std::string> partNetSet;
		for (const auto &pin : part->pins) {
			if (pin && pin->net && !pin->net->original_name.empty())
				partNetSet.insert(pin->net->original_name);
		}
		for (const auto &orig : m_selectedNets) {
			if (partNetSet.count(orig)) selectedPartNets.push_back(orig);
		}
	}

	if (part->pins.size() >= 2) {
		ImGui::SameLine();
		if (ImGui::SmallButton(selectedPartNets.size() >= 2 ? "Gradient...##partgrad" : "Auto-color...##partgrad")) {
			if (selectedPartNets.size() >= 2)
				OpenAutoColorNetsDialog(selectedPartNets, part);
			else
				OpenAutoColorNetsDialog({}, part);
		}
		ImGui::SetItemTooltip(selectedPartNets.size() >= 2
		    ? "Auto-color the selected nets on this component with a gradient"
		    : "Auto-color this component's nets with a gradient");
	}
	if (!selectedPartNets.empty()) {
		ImGui::SameLine();
		if (ImGui::SmallButton("Color...##partcol")) OpenNetColorDialog(selectedPartNets);
		ImGui::SetItemTooltip("Assign a custom color to the selected net(s)");
	}

	static const Component *s_pinAnchorComp = nullptr;
	static int s_pinAnchorIdx = -1;
	if (s_pinAnchorComp != part.get()) {
		s_pinAnchorComp = part.get();
		s_pinAnchorIdx = -1;
	}

	const ImGuiIO &io = ImGui::GetIO();
	const float rows = static_cast<float>(std::min<size_t>(part->pins.size(), 20));
	if (rows > 0.f && ImGui::BeginListBox("##pins", ImVec2(-FLT_MIN, rows * ImGui::GetTextLineHeightWithSpacing() + 8.f))) {
		for (int i = 0; i < static_cast<int>(part->pins.size()); ++i) {
			const auto &pin = part->pins[i];
			const bool hasNet = pin && pin->net && !pin->net->original_name.empty();
			const auto colorIt = hasNet ? m_boardState.netColors.find(pin->net->original_name) : m_boardState.netColors.end();
			const bool hasColor = colorIt != m_boardState.netColors.end() && colorIt->second != 0u;
			const std::string label = (hasColor ? "    " : "") + pin->name + "  " + (pin->net ? pin->net->name : "");
			const bool isSelected = (pin == m_pinSelected) || (hasNet && IsNetSelected(pin->net->original_name));

			ImGui::PushID(pin.get());
			const float swatchSize = ImGui::GetTextLineHeight() * 0.78f;
			const float rowStartX = ImGui::GetCursorScreenPos().x;
			const float rowStartY = ImGui::GetCursorScreenPos().y;
			if (ImGui::Selectable(label.c_str(), isSelected)) {
				if (io.KeyShift && s_pinAnchorIdx >= 0 && s_pinAnchorIdx < static_cast<int>(part->pins.size())) {
					std::vector<std::string> next;
					if (io.KeyCtrl) next = m_selectedNets;
					const int step = s_pinAnchorIdx <= i ? 1 : -1;
					for (int idx = s_pinAnchorIdx; ; idx += step) {
						const auto &p = part->pins[idx];
						if (p && p->net && !p->net->original_name.empty())
							next.push_back(p->net->original_name);
						if (idx == i) break;
					}
					SetSelectedNets(next, false);
					if (!contains(part, m_partHighlighted)) m_partHighlighted.push_back(part);
					part->visualmode = part->CVMSelected;
				} else if (io.KeyCtrl && hasNet) {
					if (m_selectedNets.empty() && m_pinSelected && m_pinSelected->net &&
					    m_pinSelected->net->original_name != pin->net->original_name) {
						m_selectedNets.push_back(m_pinSelected->net->original_name);
					}
					s_pinAnchorIdx = i;
					ToggleSelectedNet(pin->net->original_name, false);
					if (!contains(part, m_partHighlighted)) m_partHighlighted.push_back(part);
					part->visualmode = part->CVMSelected;
				} else {
					s_pinAnchorIdx = i;
					ClearAllHighlights();
					m_partHighlighted.push_back(pin->GetComponent());
					part->visualmode = part->CVMSelected;
					if (pin->net && !pin->net->is_ground && pin->type != Pin::kPinTypeNotConnected &&
					    pin->type != Pin::kPinTypeUnkown) {
						m_pinSelected = pin;
						if (config.infoPanelCenterZoomNets)
							CenterZoomNet(*pin->net, config.infoPanelSelectPartsOnNet);
					}
				}
			}
			if (hasColor) {
				ImDrawList *dl = ImGui::GetWindowDrawList();
				const float padY = (ImGui::GetTextLineHeight() - swatchSize) * 0.5f;
				const ImVec2 p0(rowStartX + 1.f, rowStartY + padY);
				const ImVec2 p1(p0.x + swatchSize, p0.y + swatchSize);
				dl->AddRectFilled(p0, p1, RingColorForNetColor(colorIt->second), 2.f);
				dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 160), 2.f);
			}
			if (hasNet && ImGui::BeginPopupContextItem("part_pin_net_ctx")) {
				if (selectedPartNets.size() > 1 && IsNetSelected(pin->net->original_name)) {
					ImGui::Text("%zu nets selected", selectedPartNets.size());
					ImGui::Separator();
					if (ImGui::MenuItem("Set color for selected...")) OpenNetColorDialog(selectedPartNets);
					if (ImGui::MenuItem("Auto-color gradient...")) OpenAutoColorNetsDialog(selectedPartNets, part);
					bool anyCol = false;
					for (const auto &orig : selectedPartNets) {
						if (m_boardState.netColors.count(orig)) { anyCol = true; break; }
					}
					if (anyCol && ImGui::MenuItem("Clear colors on selected")) ClearNetColorsWithUndo(selectedPartNets);
					ImGui::Separator();
				}
				ImGui::TextUnformatted(pin->net->name.c_str());
				if (ImGui::MenuItem(hasColor ? "Edit net color..." : "Set net color..."))
					OpenNetColorDialog({pin->net->original_name}, pin->net->name);
				if (hasColor && ImGui::MenuItem("Clear net color"))
					ClearNetColorsWithUndo({pin->net->original_name});
				ImGui::EndPopup();
			}
			ImGui::PopID();
			ImGui::Separator();
		}
		ImGui::EndListBox();
	}

	if (m_pinSelected && m_pinSelected->GetComponent() == part && m_pinSelected->net) {
		const auto &net = *m_pinSelected->net;
		const auto voltage = m_boardState.netVoltages.find(net.original_name);
		if (voltage != m_boardState.netVoltages.end()) {
			const auto &entry = voltage->second;
			if (entry.has_expected || entry.has_actual) ImGui::TextWrapped("Net %s", net.name.c_str());
			if (entry.has_expected) ImGui::Text("Expected: %g V", entry.expected);
			if (entry.has_actual) ImGui::Text("Actual: %g V", entry.actual);
			if (entry.has_expected && entry.has_actual) {
				const float reference = std::abs(entry.expected);
				const float difference = std::abs(entry.actual - entry.expected);
				const bool mismatch = reference > 0.001f ? difference / reference > config.voltageTolerance : difference > 0.05f;
				if (mismatch)
					ImGui::TextDisabled("MISMATCH (tol %.0f%%)", config.voltageTolerance * 100.f);
				else
					ImGui::TextDisabled("OK");
			}
		}
	}

	if (ImGui::CollapsingHeader("Datasheet")) {
		if (ImGui::Button("Attach datasheet PDF")) {
			const filesystem::path path = show_file_picker();
			if (!path.empty() && m_boardState.SetComponentDatasheet(part->original_name, path.string())) {
				if (!ExtractDatasheetPins(path.string(), part, m_boardState))
					SDL_Log("Could not extract pin descriptions from %s; install pdftotext and use a text based datasheet.", path.string().c_str());
			}
		}
		auto datasheet = m_boardState.componentDatasheets.find(part->original_name);
		if (datasheet != m_boardState.componentDatasheets.end()) ImGui::TextWrapped("%s", datasheet->second.c_str());
		static bool wholeWordsOnly = true;
		static bool caseSensitive = false;
		if (ImGui::SmallButton("PDF Search")) pdfBridge.DocumentSearch(part->name, wholeWordsOnly, caseSensitive);
		ImGui::Checkbox("Whole words only", &wholeWordsOnly);
		ImGui::Checkbox("Case sensitive", &caseSensitive);
	}
}
