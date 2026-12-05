#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "imgui/misc/cpp/imgui_stdlib.h"
#include "utils.h"

#include <SDL.h>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <unordered_set>

namespace {
	constexpr double kMillimetersPerMil = 0.0254;

	struct JsonString {
		const std::string &value;
	};

	int Utf8Length(const char *text, const char *end) {
		const unsigned char first = text[0];
		if (first < 0xc2 || first > 0xf4) return 0;
		const int length = first < 0xe0 ? 2 : (first < 0xf0 ? 3 : 4);
		if (end - text < length) return 0;
		const unsigned char second = text[1];
		if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
		    (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return 0;
		for (int i = 1; i < length; ++i)
			if ((static_cast<unsigned char>(text[i]) & 0xc0) != 0x80) return 0;
		return length;
	}

	std::ostream &operator<<(std::ostream &out, JsonString string) {
		const char *hex = "0123456789abcdef";
		out.put('"');
		const char *end = string.value.data() + string.value.size();
		for (const char *p = string.value.data(); p < end;) {
			unsigned char c = *p;
			if (c == '"' || c == '\\') {
				out.put('\\');
				out.put(*p++);
			} else if (c < 0x20) {
				out << "\\u00" << hex[c >> 4] << hex[c & 0xf];
				++p;
			} else if (c < 0x80) {
				out.put(*p++);
			} else {
				int length = Utf8Length(p, end);
				if (length) {
					out.write(p, length);
					p += length;
				} else {
					out << "\\ufffd";
					++p;
				}
			}
		}
		return out.put('"');
	}

	void WriteNumber(std::ostream &out, double value) {
		if (std::isfinite(value)) out << value;
		else out << "null";
	}

	void WritePosition(std::ostream &out, double x, double y) {
		out << "{\"x\": ";
		WriteNumber(out, x * kMillimetersPerMil);
		out << ", \"y\": ";
		WriteNumber(out, y * kMillimetersPerMil);
		out << '}';
	}

	void WritePosition(std::ostream &out, const Point &point) {
		WritePosition(out, point.x, point.y);
	}

	void OptionalString(std::ostream &out, const char *field, const std::string &value) {
		if (!value.empty()) out << ", \"" << field << "\": " << JsonString{value};
	}

	using StringMap = std::unordered_map<std::string, std::string>;

	void SavedString(std::ostream &out, const char *field, const StringMap &values, const std::string &key) {
		auto value = values.find(key);
		if (value != values.end()) OptionalString(out, field, value->second);
	}

	const char *SideName(EBoardSide side) {
		if (side == kBoardSideTop) return "top";
		if (side == kBoardSideBottom) return "bottom";
		return "both";
	}

	std::string TypeName(EComponentType type) {
		std::string name = GetTypeEntry(type).displayName;
		for (char &c : name) {
			if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
			else if (c == ' ') c = '_';
		}
		return name;
	}

	const char *MeasurementField(EComponentType type) {
		switch (type) {
			case kComponentTypeResistor: return "resistance";
			case kComponentTypeCapacitor: return "capacitance";
			case kComponentTypeInductor:
			case kComponentTypeRFInductor: return "inductance";
			default: return "value";
		}
	}

	std::string IndexKey(const std::string &original, std::unordered_set<std::string> &used) {
		std::string key = original;
		for (unsigned int suffix = 2; !used.insert(key).second; ++suffix)
			key = original + "#" + std::to_string(suffix);
		return key;
	}

	void WriteNetVoltage(std::ostream &out, const BoardState &state, const std::string &original) {
		auto voltage = state.netVoltages.find(original);
		if (voltage == state.netVoltages.end()) return;
		const NetVoltageEntry &entry = voltage->second;
		if (entry.has_expected) {
			out << ", \"expected_voltage_v\": ";
			WriteNumber(out, entry.expected);
		}
		if (entry.has_actual) {
			out << ", \"actual_voltage_v\": ";
			WriteNumber(out, entry.actual);
		}
	}

	const char *RevisionStateName(int state) {
		switch (state) {
			case BoardState::kRevisionPopulated: return "populated";
			case BoardState::kRevisionEmpty: return "empty";
			case BoardState::kRevisionAbsent: return "absent";
			default: return nullptr;
		}
	}

	using NetIndex = std::unordered_map<const Net *, std::string>;

	bool IsUnconnectedNet(const Net &net) {
		return net.original_name == "UNCONNECTED" && net.name == "UNCONNECTED";
	}

	void WritePin(std::ostream &out, const Pin &pin, const std::string &owner, EBoardSide side,
	              const BoardState &state, const NetIndex &nets) {
		const std::string key = owner + ":" + pin.original_number;
		out << "{\"original_number\": " << JsonString{pin.original_number}
		    << ", \"number\": " << JsonString{pin.number}
		    << ", \"original_name\": " << JsonString{pin.original_name.empty() ? pin.original_number : pin.original_name}
		    << ", \"name\": " << JsonString{pin.name}
		    << ", \"side\": \"" << SideName(side) << "\"";
		OptionalString(out, "original_refdes", owner);
		OptionalString(out, "original_net_name", pin.original_net_name);
		out << ", \"net\": ";
		auto net = nets.find(pin.net);
		if (net == nets.end() || IsUnconnectedNet(*pin.net)) out << "null";
		else out << JsonString{net->second};
		out << ", \"position\": ";
		WritePosition(out, pin.position);
		out << ", \"pad_radius\": ";
		WriteNumber(out, pin.diameter * kMillimetersPerMil);
		if (state.pinEmpty.count(key)) out << ", \"dnp\": true";
		SavedString(out, "function", state.pinFunctions, key);
		SavedString(out, "datasheet_description", state.datasheetPinDescriptions, key);
		out << '}';
	}
}

void BoardView::WriteBoardJSON(std::ostream &out) {
	out.imbue(std::locale::classic());
	out << std::boolalpha << std::setprecision(12);
	const auto &state = m_boardState;

	out << "{\n  \"schema_version\": 1,\n  \"units\": \"mm\",\n  \"revisions\": [";
	const char *separator = "";
	for (const auto &rev : state.revisions) {
		out << separator << JsonString{rev};
		separator = ", ";
	}
	out << "],\n  \"outline\": {\n    \"points\": [";
	separator = "";
	for (const auto &point : m_board->OutlinePoints()) {
		out << separator;
		WritePosition(out, *point);
		separator = ", ";
	}
	out << "],\n    \"segments\": [";
	separator = "";
	for (const auto &segment : m_board->OutlineSegments()) {
		out << separator << '[';
		WritePosition(out, segment.first);
		out << ", ";
		WritePosition(out, segment.second);
		out << ']';
		separator = ", ";
	}
	out << "]\n  },\n  \"nets\": {";

	NetIndex nets;
	std::unordered_set<std::string> keys;
	separator = "\n";
	for (const auto &net : m_board->Nets()) {
		// The viewer can pick a different survivor when replaying a merge on load.
		auto originalNames = net->merged_original_names;
		originalNames.push_back(net->original_name);
		std::sort(originalNames.begin(), originalNames.end());
		const std::string &original = originalNames.front();
		const std::string key = IndexKey(original, keys);
		nets.emplace(net.get(), key);
		out << separator << "    " << JsonString{key}
		    << ": {\"original_name\": " << JsonString{original}
		    << ", \"name\": " << JsonString{net->name} << ", \"custom_name\": ";
		if (original == net->name) out << "null";
		else out << JsonString{net->name};
		out << ", \"ground\": " << net->is_ground << ", \"analog_ground\": " << net->is_analog_ground
		    << ", \"power\": " << net->is_power;
		if (IsUnconnectedNet(*net)) out << ", \"unconnected\": true";
		WriteNetVoltage(out, state, original);
		if (originalNames.size() > 1) {
			out << ", \"merged_nets\": [";
			const char *next = "";
			for (auto it = originalNames.begin() + 1; it != originalNames.end(); ++it) {
				const auto &name = *it;
				out << next << "{\"original_name\": " << JsonString{name};
				SavedString(out, "custom_name", state.netRenames, name);
				WriteNetVoltage(out, state, name);
				out << '}';
				next = ", ";
			}
			out << ']';
		}
		out << '}';
		separator = ",\n";
	}
	out << (nets.empty() ? "}," : "\n  },") << "\n  \"components\": {";

	std::unordered_set<std::string> userComponents;
	for (const auto &part : state.userComponents) userComponents.insert(part.name);
	std::unordered_map<std::string, const BoardState::UserBGA *> userBGAs;
	for (const auto &part : state.userBGAs) userBGAs.emplace(part.name, &part);

	keys.clear();
	separator = "\n";
	for (const auto &part : m_board->Components()) {
		if (part->is_dummy()) continue;
		PrepareComponentGeometry(part);
		const std::string &original = part->original_name;
		auto bga = userBGAs.find(original);
		bool userPlaced = userComponents.count(original) || bga != userBGAs.end();
		const char *source = bga != userBGAs.end() ? "user_bga" : (userPlaced ? "user_component" : "board_file");
		out << separator << "    " << JsonString{IndexKey(original, keys)} << ": {\n"
		    << "      \"original_refdes\": " << JsonString{original} << ", \"refdes\": " << JsonString{part->name}
		    << ", \"type\": " << JsonString{TypeName(part->component_type)} << ", \"source\": \"" << source << "\",\n"
		    << "      \"side\": \"" << SideName(part->board_side) << "\", \"mount_type\": " << JsonString{part->mount_type_str()}
		    << ", \"dnp\": " << (state.GetComponentState(original, "") == BoardState::kRevisionEmpty);
		OptionalString(out, "manufacturer_code", part->mfgcode);
		OptionalString(out, "ic_name", part->ic_name);
		OptionalString(out, "top_mark", part->top_mark);
		OptionalString(out, "revision", part->revision);
		SavedString(out, "datasheet", state.componentDatasheets, original);
		OptionalString(out, MeasurementField(part->component_type), state.GetAssignedComponentMeasurement(original, ""));
		auto transistor = state.transistorDetails.find(original);
		if (transistor != state.transistorDetails.end()) {
			const auto &details = transistor->second;
			OptionalString(out, "transistor_subtype", details.subtype);
			if (details.IsPreBiasedBJT()) {
				OptionalString(out, "transistor_r1", details.r1);
				OptionalString(out, "transistor_r2", details.r2);
			}
		}

		const char *next = "";
		for (const auto &revision : state.revisions) {
			const auto &value = state.GetAssignedComponentMeasurement(original, revision);
			if (value.empty()) continue;
			if (!*next) out << ",\n      \"revision_values\": {";
			out << next << JsonString{revision} << ": " << JsonString{value};
			next = ", ";
		}
		if (*next) out << '}';

		next = "";
		for (const auto &revision : state.revisions) {
			const char *name = RevisionStateName(state.GetRevisionComponentState(revision, original));
			if (!name) continue;
			if (!*next) out << ",\n      \"revision_states\": {";
			out << next << JsonString{revision} << ": \"" << name << '"';
			next = ", ";
		}
		if (*next) out << '}';

		out << ",\n      \"position\": ";
		if (part->outline_done || !part->pins.empty()) WritePosition(out, part->centerpoint.x, part->centerpoint.y);
		else out << "null";
		out << ", \"package\": {";
		const bool validOutline = ComponentOutlineIsValid(*part);
		const auto outline = ComponentDisplayOutline(*part);
		auto size = state.componentSizes.find(original);
		const bool savedSize = size != state.componentSizes.end() && part->saved_size_applied &&
		    size->second.w > 0.f && size->second.h > 0.f &&
		    std::isfinite(size->second.w) && std::isfinite(size->second.h);
		double width = 0.0, height = 0.0;
		if (savedSize) {
			width = size->second.w;
			height = size->second.h;
		} else if (validOutline) {
			width = std::hypot(double(outline[1].x) - outline[0].x, double(outline[1].y) - outline[0].y);
			height = std::hypot(double(outline[2].x) - outline[1].x, double(outline[2].y) - outline[1].y);
			if (width < height) std::swap(width, height);
		}
		out << "\"width\": ";
		if (width > 0.0) WriteNumber(out, width * kMillimetersPerMil);
		else out << "null";
		out << ", \"height\": ";
		if (height > 0.0) WriteNumber(out, height * kMillimetersPerMil);
		else out << "null";
		if (savedSize) out << ", \"size_source\": \"saved\"";
		else if (validOutline) out << ", \"size_source\": \"outline\"";
		SavedString(out, "name", state.componentPackages, original);
		auto shape = TestPadPackageOutline(*part);
		if (shape != BoardState::kDefaultTestPadOutline)
			out << ", \"outline_shape\": \"" << (shape == BoardState::kTestPadOutlineCircle ? "circle" : "square") << '"';
		if (validOutline) {
			out << ", \"outline\": [";
			next = "";
			for (const auto &point : outline) {
				out << next;
				WritePosition(out, point.x, point.y);
				next = ", ";
			}
			out << ']';
		}
		if (bga != userBGAs.end()) {
			const auto &grid = *bga->second;
			out << ", \"ball_grid\": {\"rows\": " << grid.rows << ", \"columns\": " << grid.cols << ", \"pitch\": ";
			WriteNumber(out, grid.pitch * kMillimetersPerMil);
			out << '}';
		}
		out << "},\n      \"pins\": [";
		next = "\n";
		for (const auto &pin : part->pins) {
			const std::string &owner = pin->original_component_name.empty() ? original : pin->original_component_name;
			out << next << "        ";
			WritePin(out, *pin, owner, userPlaced ? part->board_side : pin->board_side, state, nets);
			next = ",\n";
		}
		out << (part->pins.empty() ? "]" : "\n      ]") << "\n    }";
		separator = ",\n";
	}
	out << (keys.empty() ? "}," : "\n  },") << "\n  \"test_pads\": [";
	separator = "\n";
	for (const auto &pin : m_board->Pins()) {
		if (pin->component && !pin->component->is_dummy()) continue;
		out << separator << "    ";
		WritePin(out, *pin, pin->original_component_name, pin->board_side, state, nets);
		separator = ",\n";
	}
	if (*separator == ',') out << "\n  ";
	out << "],\n  \"annotations\": [";
	separator = "\n";
	for (const auto &annotation : m_annotations.annotations) {
		out << separator << "    {\"note\": " << JsonString{annotation.note}
		    << ", \"side\": \"" << SideName(static_cast<EBoardSide>(annotation.side)) << "\"";
		OptionalString(out, "refdes", annotation.part);
		OptionalString(out, "pin", annotation.pin);
		OptionalString(out, "net_name", annotation.net);
		out << ", \"position\": ";
		WritePosition(out, annotation.x, annotation.y);
		out << ", \"label_position\": ";
		WritePosition(out, annotation.lx, annotation.ly);
		out << ", \"label_alignment\": " << annotation.align << '}';
		separator = ",\n";
	}
	if (*separator == ',') out << "\n  ";
	out << "]\n}\n";
}

void BoardView::SaveBoardJSON() {
	const auto target = filesystem::u8path(m_boardExportPath);
	if (!check_fileext(target, ".json")) {
		m_boardExportStatus = "Enter a file path ending in .json.";
		return;
	}

	std::error_code error;
	const auto status = filesystem::symlink_status(target, error);
	if (error && error != std::errc::no_such_file_or_directory) {
		m_boardExportStatus = "Could not check the destination. " + error.message();
		return;
	}
	if (filesystem::exists(status)) {
		if (!filesystem::is_regular_file(status)) {
			m_boardExportStatus = "Choose a regular file for the export.";
			return;
		}
		if (!m_boardExportConfirmOverwrite) {
			m_boardExportConfirmOverwrite = true;
			m_boardExportStatus = "A file already exists at this path.";
			return;
		}
	}

	// Write beside the destination and rename only after the complete file has been closed.
	// Creating the staging directory reserves it exclusively on all supported platforms.
	const auto staging = target.parent_path() / (".openboardview-export-" + std::to_string(SDL_GetPerformanceCounter()));
	if (!filesystem::create_directory(staging, error)) {
		m_boardExportStatus = "Could not create a file in the destination folder.";
		if (error) m_boardExportStatus += " " + error.message();
		return;
	}
	const auto temporary = staging / "board.json";
	ofstream file(temporary, std::ios::binary);
	if (file) {
		WriteBoardJSON(file);
		file.close();
	}
	if (file) filesystem::rename(temporary, target, error);

	m_boardExportConfirmOverwrite = false;
	if (!file) m_boardExportStatus = "Could not write the JSON file.";
	else if (error) m_boardExportStatus = "Could not save the JSON file. " + error.message();
	else m_boardExportStatus = "JSON file saved.";

	filesystem::remove(temporary, error);
	filesystem::remove(staging, error);
}

void BoardView::BoardExportDialog() {
	if (!ImGui::BeginPopupModal("Export Board as JSON", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
	ImGui::SetNextItemWidth(DPI(470));
	if (ImGui::InputText("File path", &m_boardExportPath)) {
		m_boardExportStatus.clear();
		m_boardExportConfirmOverwrite = false;
	}
	if (!m_boardExportStatus.empty()) {
		ImGui::PushTextWrapPos(DPI(470));
		ImGui::TextUnformatted(m_boardExportStatus.c_str());
		ImGui::PopTextWrapPos();
	}
	if (ImGui::Button(m_boardExportConfirmOverwrite ? "Overwrite" : "Export") && m_validBoard) SaveBoardJSON();
	ImGui::SameLine();
	if (ImGui::Button("Close") || keybindings.isPressed("CloseDialog")) ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}
