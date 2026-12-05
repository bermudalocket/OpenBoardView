#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "GUI/DPI.h"
#include "imgui/misc/cpp/imgui_stdlib.h"
#include "utils.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <unordered_set>

namespace {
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

	void OptionalString(std::ostream &out, const char *field, const std::string &value) {
		if (!value.empty()) out << ", \"" << field << "\": " << JsonString{value};
	}

	using StringMap = std::unordered_map<std::string, std::string>;

	void SavedString(std::ostream &out, const char *field, const StringMap &values, const std::string &key) {
		auto value = values.find(key);
		if (value != values.end()) OptionalString(out, field, value->second);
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
			case BoardState::COPPER_BYPASSED: return "copper_bypassed";
			default: return nullptr;
		}
	}

	using NetIndex = std::unordered_map<const Net *, std::string>;

	bool IsUnconnectedNet(const Net &net) {
		return net.original_name == "UNCONNECTED" && net.name == "UNCONNECTED";
	}

	void WritePin(std::ostream &out, const Pin &pin, const std::string &owner,
	              const BoardState &state, const NetIndex &nets) {
		const std::string key = owner + ":" + pin.original_number;
		out << "{\"original_number\": " << JsonString{pin.original_number}
		    << ", \"number\": " << JsonString{pin.number}
		    << ", \"original_name\": " << JsonString{pin.original_name.empty() ? pin.original_number : pin.original_name}
		    << ", \"name\": " << JsonString{pin.name};
		OptionalString(out, "original_refdes", owner);
		OptionalString(out, "original_net_name", pin.original_net_name);
		const double maxVoltage = state.GetPinMaxVoltage(owner, pin.original_number);
		if (maxVoltage > 0.0) {
			out << ", \"max_voltage_v\": ";
			WriteNumber(out, maxVoltage);
		}
		out << ", \"net\": ";
		auto net = nets.find(pin.net);
		if (net == nets.end() || IsUnconnectedNet(*pin.net)) out << "null";
		else out << JsonString{net->second};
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

	out << "{\n  \"schema_version\": 2,\n  \"revisions\": [";
	const char *separator = "";
	for (const auto &rev : state.revisions) {
		out << separator << JsonString{rev};
		separator = ", ";
	}
	out << "],\n  \"nets\": {";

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

	keys.clear();
	separator = "\n";
	for (const auto &part : m_board->Components()) {
		if (part->is_dummy()) continue;
		const std::string &original = part->original_name;
		const int boardStatus = state.GetComponentState(original, "");
		out << separator << "    " << JsonString{IndexKey(original, keys)} << ": {\n"
		    << "      \"original_refdes\": " << JsonString{original} << ", \"refdes\": " << JsonString{part->name}
		    << ", \"type\": " << JsonString{TypeName(part->component_type)}
		    << ", \"dnp\": " << (boardStatus == BoardState::kRevisionEmpty);
		if (boardStatus == BoardState::COPPER_BYPASSED) out << ", \"copper_bypassed\": true";
		OptionalString(out, "manufacturer", part->manufacturer);
		OptionalString(out, "manufacturer_code", part->PartNumber());
		OptionalString(out, "ic_name", part->ic_name);
		OptionalString(out, "top_mark", part->top_mark);
		OptionalString(out, "revision", part->revision);
		OptionalString(out, MeasurementField(part->component_type), state.GetAssignedComponentMeasurement(original, ""));
		OptionalString(out, "tolerance", state.GetComponentTolerance(original));
		const double maxVoltage = state.GetComponentMaxVoltage(original);
		if (maxVoltage > 0.0) {
			out << ", \"max_voltage_v\": ";
			WriteNumber(out, maxVoltage);
		}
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

		const auto package = state.componentPackages.find(original);
		if (package != state.componentPackages.end() && !package->second.empty())
			out << ",\n      \"package\": {\"name\": " << JsonString{package->second} << '}';
		out << ",\n      \"pins\": [";
		next = "\n";
		for (const auto &pin : part->pins) {
			const std::string &owner = pin->original_component_name.empty() ? original : pin->original_component_name;
			out << next << "        ";
			WritePin(out, *pin, owner, state, nets);
			next = ",\n";
		}
		out << (part->pins.empty() ? "]" : "\n      ]") << "\n    }";
		separator = ",\n";
	}
	out << (keys.empty() ? "}," : "\n  },") << "\n  \"test_pads\": [";
	separator = "\n";
	for (const auto &pin : m_board->Pins()) {
		if (pin->GetComponent() && !pin->GetComponent()->is_dummy()) continue;
		out << separator << "    ";
		WritePin(out, *pin, pin->original_component_name, state, nets);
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
