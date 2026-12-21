#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "NetColor.h"
#include "KiCadSymbol.h"
#include "GUI/DPI.h"
#include "imgui/misc/cpp/imgui_stdlib.h"
#include "utils.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <sstream>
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
	using NetOriginalIndex = std::unordered_map<std::string, const Net *>;

	bool IsUnconnectedNet(const Net &net) {
		return net.original_name == "UNCONNECTED" && net.name == "UNCONNECTED";
	}

	const std::string &PinOwner(const Pin &pin, const Component &part) {
		return pin.original_component_name.empty() ? part.original_name : pin.original_component_name;
	}

	void WritePinFields(std::ostream &out, const Pin &pin, const std::string &owner,
	                    const BoardState &state, const NetIndex &nets, const NetOriginalIndex *originalNets = nullptr) {
		const std::string key = owner + ":" + pin.original_number;
		out << "\"original_number\": " << JsonString{pin.original_number}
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
		const auto findNet = [&](const std::string &original) -> const Net * {
			const auto it = originalNets->find(original);
			return it == originalNets->end() ? nullptr : it->second;
		};
		const Net *base = originalNets && pin.has_revision_net ? findNet(pin.board_net_before_revision) : pin.net;
		const auto net = nets.find(base);
		if (net == nets.end() || IsUnconnectedNet(*base)) out << "null";
		else out << JsonString{net->second};
		if (originalNets) {
			const char *separator = ", \"revision_nets\": {";
			bool hasOverrides = false;
			for (const auto &revision : state.revisions) {
				const auto assigned = state.GetRevisionPinNet(revision, key);
				if (assigned.empty()) continue;
				const auto target = findNet(assigned);
				const auto entry = nets.find(target);
				if (entry == nets.end()) continue;
				out << separator << JsonString{revision} << ": ";
				if (IsUnconnectedNet(*target)) out << "null";
				else out << JsonString{entry->second};
				separator = ", ";
				hasOverrides = true;
			}
			if (hasOverrides) out << '}';
		}
		if (state.pinEmpty.count(key)) out << ", \"dnp\": true";
		SavedString(out, "function", state.pinFunctions, key);
		SavedString(out, "datasheet_description", state.datasheetPinDescriptions, key);
	}

	std::vector<std::string> OriginalNetNames(const Net &net) {
		// The viewer can pick a different survivor when replaying a merge on load.
		auto names = net.merged_original_names;
		names.push_back(net.original_name);
		std::sort(names.begin(), names.end());
		return names;
	}

	void WriteNetColor(std::ostream &out, const BoardState &state, const std::string &original) {
		auto color = state.netColors.find(original);
		if (color == state.netColors.end() || color->second == 0u) return;
		out << ", \"color\": " << JsonString{ABGRToHexString(color->second)};
	}

	void WriteNetFields(std::ostream &out, const Net &net, const BoardState &state,
	                    const std::vector<std::string> &names) {
		const std::string &original = names.front();
		out << "\"original_name\": " << JsonString{original}
		    << ", \"name\": " << JsonString{net.name} << ", \"custom_name\": ";
		if (original == net.name) out << "null";
		else out << JsonString{net.name};
		out << ", \"ground\": " << net.is_ground << ", \"analog_ground\": " << net.is_analog_ground
		    << ", \"power\": " << net.is_power;
		if (IsUnconnectedNet(net)) out << ", \"unconnected\": true";
		WriteNetVoltage(out, state, original);
		WriteNetColor(out, state, original);
		if (names.size() > 1) {
			out << ", \"merged_nets\": [";
			const char *separator = "";
			for (auto it = names.begin() + 1; it != names.end(); ++it) {
				out << separator << "{\"original_name\": " << JsonString{*it};
				SavedString(out, "custom_name", state.netRenames, *it);
				WriteNetVoltage(out, state, *it);
				WriteNetColor(out, state, *it);
				out << '}';
				separator = ", ";
			}
			out << ']';
		}
	}

	void WriteDiodeDirection(std::ostream &out, const Component &part, int anodeIndex) {
		const auto &anode = part.pins[anodeIndex]->number;
		const auto &cathode = part.pins[1 - anodeIndex]->number;
		out << "{\"anode_pin\": " << JsonString{anode} << ", \"cathode_pin\": " << JsonString{cathode};
		if (anode == cathode)
			out << ", \"anode_pin_index\": " << anodeIndex << ", \"cathode_pin_index\": " << (1 - anodeIndex);
		out << '}';
	}

	void WriteComponentFields(std::ostream &out, const Component &part, const BoardState &state,
	                          int status, const std::string &value) {
		const auto &original = part.original_name;
		out << "      \"original_refdes\": " << JsonString{original} << ", \"refdes\": " << JsonString{part.name}
		    << ", \"type\": " << JsonString{TypeName(part.component_type)}
		    << ", \"dnp\": " << (status == BoardState::kRevisionEmpty);
		if (status == BoardState::COPPER_BYPASSED) out << ", \"copper_bypassed\": true";
		OptionalString(out, "manufacturer", part.manufacturer);
		OptionalString(out, "manufacturer_code", part.PartNumber());
		OptionalString(out, "ic_name", part.ic_name);
		OptionalString(out, "top_mark", part.top_mark);
		OptionalString(out, "revision", part.revision);
		if (SupportsComponentValue(part.component_type)) OptionalString(out, MeasurementField(part.component_type), value);
		const int anodeIndex = DiodeAnodeIndex(part.component_type, value);
		if (anodeIndex >= 0 && part.pins.size() == 2) {
			out << ", \"diode_direction\": ";
			WriteDiodeDirection(out, part, anodeIndex);
		}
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
	}

	void WritePackage(std::ostream &out, const BoardState &state, const std::string &original) {
		const auto package = state.componentPackages.find(original);
		if (package != state.componentPackages.end() && !package->second.empty())
			out << ",\n      \"package\": {\"name\": " << JsonString{package->second} << '}';
	}

	const Net *SubgraphNet(const Pin &pin) {
		// Use the live net assignment. A pin that was NC in the file can be rewired.
		const Net *net = pin.net;
		if (!net || net->original_name == "UNCONNECTED" || SDL_strcasecmp(net->name.c_str(), "NC") == 0) return nullptr;
		return net;
	}

	bool IsSubgraphLink(const Component &part, int status) {
		const auto type = part.component_type;
		if (part.pins.size() != 2 || type == kComponentTypeIC) return false;
		return status == BoardState::COPPER_BYPASSED || IsInductorType(type) || IsDiodeType(type) ||
		       type == kComponentTypeResistor || type == kComponentTypeCapacitor || type == kComponentTypeFuse ||
		       IsFilterType(type) || type == kComponentTypeCrystal;
	}

	const char *SupplyBranchHint(EComponentType type) {
		if (type == kComponentTypeResistor) return "possible_pull_up";
		if (type == kComponentTypeCapacitor) return "capacitive_shunt_to_supply";
		if (IsDiodeType(type)) return "possible_supply_clamp";
		return nullptr;
	}

	const char *SubgraphRoleHint(const Component &part) {
		const Net *a = SubgraphNet(*part.pins[0]);
		const Net *b = SubgraphNet(*part.pins[1]);
		if (!a || !b || a == b) return nullptr;
		const auto type = part.component_type;
		if (a->is_ground || b->is_ground) {
			if (a->is_ground && b->is_ground) return "ground_to_ground_link";
			if (type == kComponentTypeCapacitor)
				return a->is_power || b->is_power ? "possible_decoupling_capacitor" : "capacitive_shunt_to_ground";
			if (type == kComponentTypeResistor) return "resistive_shunt_to_ground";
			if (IsDiodeType(type)) return "possible_ground_clamp";
			return "shunt_to_ground";
		}
		if (a->is_power != b->is_power) return SupplyBranchHint(type);
		return nullptr;
	}

	void WriteSubgraphPosition(std::ostream &out, double x, double y, EBoardSide side) {
		out << ", \"pos\": {\"x\": ";
		WriteNumber(out, x);
		out << ", \"y\": ";
		WriteNumber(out, y);
		out << ", \"side\": \"" << (side == kBoardSideBoth ? "both" : side == kBoardSideTop ? "top" : "bottom") << "\"}";
	}

	struct SubgraphComponent {
		int status;
		bool allPins;
		std::unordered_set<const Pin *> reachedPins;
	};

	struct BoardPadReference {
		enum Kind { Missing, ComponentPin, TestPad } kind = Missing;
		std::string component;
		size_t index = 0;
	};

	void WriteBoardPadReference(std::ostream &out, const BoardPadReference &pad) {
		if (pad.kind == BoardPadReference::TestPad) out << "{\"test_pad_index\": " << pad.index << '}';
		else out << "{\"component\": " << JsonString{pad.component} << ", \"pin_index\": " << pad.index << '}';
	}
}

void BoardView::WriteBoardJSON(std::ostream &out) {
	out.imbue(std::locale::classic());
	out << std::boolalpha << std::setprecision(12);
	const auto &state = m_boardState;
	std::map<BoardState::PadIdentity, BoardPadReference> connectedPads;
	for (const auto &connection : state.padConnections) {
		connectedPads.emplace(connection.first, BoardPadReference{});
		connectedPads.emplace(connection.second, BoardPadReference{});
	}
	// Resolve stable pad identities to their exact locations in the exported arrays.
	const auto registerPad = [&](const Pin &pin, const Component &owner, const std::string *component, size_t index) {
		if (connectedPads.empty()) return;
		const auto match = connectedPads.find(PadIdentityFor(pin, owner));
		if (match == connectedPads.end()) return;
		auto &reference = match->second;
		reference.kind = component ? BoardPadReference::ComponentPin : BoardPadReference::TestPad;
		if (component) reference.component = *component;
		reference.index = index;
	};

	out << "{\n  \"schema_version\": 2,\n  \"revisions\": [";
	const char *separator = "";
	for (const auto &rev : state.revisions) {
		out << separator << JsonString{rev};
		separator = ", ";
	}
	out << "],\n  \"nets\": {";

	NetIndex nets;
	NetOriginalIndex originalNets;
	std::unordered_set<std::string> keys;
	separator = "\n";
	for (const auto &net : m_board->Nets()) {
		const auto names = OriginalNetNames(*net);
		const std::string key = IndexKey(names.front(), keys);
		nets.emplace(net.get(), key);
		for (const auto &name : names) originalNets.emplace(name, net.get());
		out << separator << "    " << JsonString{key} << ": {";
		WriteNetFields(out, *net, state, names);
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
		const std::string key = IndexKey(original, keys);
		out << separator << "    " << JsonString{key} << ": {\n";
		const auto &boardValue = state.GetAssignedComponentMeasurement(original, "");
		WriteComponentFields(out, *part, state, boardStatus, boardValue);

		const char *next = "";
		if (SupportsComponentValue(part->component_type)) {
			for (const auto &revision : state.revisions) {
				const auto &value = state.GetAssignedComponentMeasurement(original, revision);
				if (value.empty()) continue;
				if (!*next) out << ",\n      \"revision_values\": {";
				out << next << JsonString{revision} << ": " << JsonString{value};
				next = ", ";
			}
			if (*next) out << '}';
		}

		const int boardAnode = DiodeAnodeIndex(part->component_type, boardValue);
		if (boardAnode >= 0 && part->pins.size() == 2) {
			next = "";
			for (const auto &revision : state.revisions) {
				const auto &value = state.GetAssignedComponentMeasurement(original, revision);
				if (value.empty()) continue;
				const int anodeIndex = DiodeAnodeIndex(part->component_type, value);
				if (anodeIndex == boardAnode) continue;
				if (!*next) out << ",\n      \"revision_diode_directions\": {";
				out << next << JsonString{revision} << ": ";
				WriteDiodeDirection(out, *part, anodeIndex);
				next = ", ";
			}
			if (*next) out << '}';
		}

		next = "";
		for (const auto &revision : state.revisions) {
			const char *name = RevisionStateName(state.GetRevisionComponentState(revision, original));
			if (!name) continue;
			if (!*next) out << ",\n      \"revision_states\": {";
			out << next << JsonString{revision} << ": \"" << name << '"';
			next = ", ";
		}
		if (*next) out << '}';

		WritePackage(out, state, original);
		out << ",\n      \"pins\": [";
		next = "\n";
		size_t pinIndex = 0;
		for (const auto &pin : part->pins) {
			registerPad(*pin, *part, &key, pinIndex++);
			out << next << "        {";
			WritePinFields(out, *pin, PinOwner(*pin, *part), state, nets, &originalNets);
			out << '}';
			next = ",\n";
		}
		out << (part->pins.empty() ? "]" : "\n      ]") << "\n    }";
		separator = ",\n";
	}
	out << (keys.empty() ? "}," : "\n  },") << "\n  \"test_pads\": [";
	separator = "\n";
	size_t testPadIndex = 0;
	for (const auto &pin : m_board->Pins()) {
		const auto owner = pin->GetComponent();
		if (owner && !owner->is_dummy()) continue;
		if (owner) registerPad(*pin, *owner, nullptr, testPadIndex);
		++testPadIndex;
		out << separator << "    {";
		WritePinFields(out, *pin, owner ? PinOwner(*pin, *owner) : pin->original_component_name, state, nets, &originalNets);
		out << '}';
		separator = ",\n";
	}
	if (*separator == ',') out << "\n  ";
	out << "],\n  \"pad_connections\": [";
	separator = "\n";
	for (const auto &connection : state.padConnections) {
		const auto &first = connectedPads.at(connection.first);
		const auto &second = connectedPads.at(connection.second);
		if (first.kind == BoardPadReference::Missing || second.kind == BoardPadReference::Missing) continue;
		out << separator << "    {\"first\": ";
		WriteBoardPadReference(out, first);
		out << ", \"second\": ";
		WriteBoardPadReference(out, second);
		out << '}';
		separator = ",\n";
	}
	if (*separator == ',') out << "\n  ";
	out << "]\n}\n";
}

std::string BoardView::BuildSubgraphJSON(const std::shared_ptr<Component> &root) {
	const auto &state = m_boardState;
	std::unordered_map<const Component *, SubgraphComponent> components;
	SharedVector<Component> partOrder{root};
	components.emplace(root.get(), SubgraphComponent{state.GetComponentState(root->original_name, state.activeRevision), true, {}});
	std::unordered_map<const Net *, bool> includedNets;
	std::unordered_set<const Component *> tracedTestPads;
	std::vector<const Net *> pending;
	auto includeNet = [&](const Net *net, bool expand) {
		if (!net) return;
		bool &queued = includedNets[net];
		if (expand && !net->is_ground && !queued) {
			queued = true;
			pending.push_back(net);
		}
	};
	auto pinIsDnp = [&](const Pin &pin, const Component &part) {
		return state.pinEmpty.count(PinOwner(pin, part) + ":" + pin.original_number) != 0;
	};
	for (const auto &pin : root->pins) includeNet(SubgraphNet(*pin), !pinIsDnp(*pin, *root));

	for (size_t i = 0; i < pending.size(); ++i) {
		const Net *net = pending[i];
		for (const auto &pin : net->pins) {
			const auto part = pin->GetComponent();
			if (!part || part == root || part->is_dummy() || SubgraphNet(*pin) != net ||
			    !ComponentIsPresentInActiveRevision(part.get())) continue;

			if (part->component_type == kComponentTypeTestPad) {
				const int status = state.GetComponentState(part->original_name, state.activeRevision);
				const bool added = components.emplace(part.get(), SubgraphComponent{status, true, {}}).second;
				if (added) partOrder.push_back(part);
				// An empty pad can be reached before another, fitted pad on the same TP.
				const bool trace = status != BoardState::kRevisionEmpty && !pinIsDnp(*pin, *part) &&
				                   tracedTestPads.insert(part.get()).second;
				if (added || trace) {
					for (const auto &pad : part->pins)
						includeNet(SubgraphNet(*pad), trace && !pinIsDnp(*pad, *part));
				}
				continue;
			}

			auto existing = components.find(part.get());
			if (existing != components.end()) {
				if (!existing->second.allPins) existing->second.reachedPins.insert(pin.get());
				continue;
			}
			const int status = state.GetComponentState(part->original_name, state.activeRevision);
			const bool link = IsSubgraphLink(*part, status);
			if (link) {
				const auto &other = part->pins[part->pins.front() == pin ? 1 : 0];
				const Net *far = SubgraphNet(*other);
				// A rail's pull-ups and clamps can connect to otherwise unrelated signals.
				// Record that branch from the signal end if the trace reaches it.
				const bool supplyBranch = status != BoardState::COPPER_BYPASSED && far &&
				                          !far->is_ground && net->is_power != far->is_power &&
				                          SupplyBranchHint(part->component_type);
				if (supplyBranch && net->is_power) continue;
				const bool fitted = status != BoardState::kRevisionEmpty &&
				                    !pinIsDnp(*pin, *part) && !pinIsDnp(*other, *part);
				includeNet(far, fitted && !supplyBranch);
			}
			auto added = components.emplace(part.get(), SubgraphComponent{status, link, {}});
			if (!link) added.first->second.reachedPins.insert(pin.get());
			partOrder.push_back(part);
		}
	}

	std::ostringstream out;
	out.imbue(std::locale::classic());
	out << std::boolalpha << std::setprecision(12);
	std::unordered_set<std::string> keys;
	const std::string rootKey = IndexKey(root->original_name, keys);
	out << "{\n  \"schema\": \"openboardview_subgraph\",\n  \"schema_version\": 1,\n  \"geometry_units\": \"mil\",\n  \"root\": " << JsonString{rootKey}
	    << ",\n  \"active_revision\": ";
	if (state.activeRevision.empty()) out << "null";
	else out << JsonString{state.activeRevision};
	out << ",\n  \"scope\": \"Pins refer to nets by key. Endpoint components show only reached pins. "
	       "Test points are passive and the trace follows their populated pins. "
	       "Ground ends a branch. Pull-up, clamp and capacitive branches between signal and power stop at the power rail. "
	       "Role hints are inferred from component type and net names. "
	       "Positions are footprint or pad centers in board coordinates. Footprint width follows the longest edge.\","
	       "\n  \"nets\": {";

	NetIndex nets;
	std::unordered_set<std::string> netKeys;
	const char *separator = "\n";
	for (const auto &net : m_board->Nets()) {
		const auto included = includedNets.find(net.get());
		if (included == includedNets.end()) continue;
		const auto names = OriginalNetNames(*net);
		const auto key = IndexKey(names.front(), netKeys);
		nets.emplace(net.get(), key);
		out << separator << "    " << JsonString{key} << ": {";
		WriteNetFields(out, *net, state, names);
		out << ", \"expanded\": " << included->second << '}';
		separator = ",\n";
	}
	out << (nets.empty() ? "}," : "\n  },") << "\n  \"components\": {";

	separator = "\n";
	for (const auto &part : partOrder) {
		PrepareComponentGeometry(part);
		const auto &entry = components.at(part.get());
		const auto &original = part->original_name;
		const auto key = part == root ? rootKey : IndexKey(original, keys);
		out << separator << "    " << JsonString{key} << ": {\n";
		WriteComponentFields(out, *part, state, entry.status, state.GetComponentMeasurement(original));
		if (ComponentOutlineIsValid(*part)) {
			const auto outline = ComponentDisplayOutline(*part);
			WriteSubgraphPosition(out, (double(outline[0].x) + outline[2].x) * 0.5,
			                           (double(outline[0].y) + outline[2].y) * 0.5, part->board_side);
			const auto size = ComponentFootprintSize(*part);
			out << ", \"dims\": {\"width\": ";
			WriteNumber(out, size.first);
			out << ", \"height\": ";
			WriteNumber(out, size.second);
			out << '}';
		} else {
			out << ", \"pos\": null, \"dims\": null";
		}
		if (entry.status == BoardState::kRevisionEmpty) out << ", \"boundary\": \"dnp\"";
		else if (!entry.allPins) {
			out << ", \"boundary\": \"" << (part->component_type == kComponentTypeIC ? "ic" : "component") << '"';
		}
		if (part->component_type == kComponentTypeCapacitor)
			OptionalString(out, "dielectric", state.GetCapacitorDielectric(original));
		if (IsSubgraphLink(*part, entry.status) && entry.status == BoardState::kRevisionPopulated) {
			const char *hint = SubgraphRoleHint(*part);
			if (hint && !pinIsDnp(*part->pins[0], *part) && !pinIsDnp(*part->pins[1], *part))
				out << ", \"role_hint\": \"" << hint << '"';
		}
		WritePackage(out, state, original);
		out << ",\n      \"pins\": [";
		const char *next = "\n";
		const float testPadDiameter = DefaultTestPadOutlineSize(*part);
		for (const auto &pin : part->pins) {
			if (!entry.allPins && !entry.reachedPins.count(pin.get())) continue;
			out << next << "        {";
			WritePinFields(out, *pin, PinOwner(*pin, *part), state, nets);
			WriteSubgraphPosition(out, pin->position.x, pin->position.y, pin->board_side);
			// Pin::diameter stores the pad radius in board units.
			const double diameter = testPadDiameter > 0.f ? testPadDiameter : 2.0 * pin->diameter;
			out << ", \"dims\": ";
			if (diameter > 0 && std::isfinite(diameter)) {
				out << "{\"diameter\": ";
				WriteNumber(out, diameter);
				out << '}';
			} else out << "null";
			out << '}';
			next = ",\n";
		}
		out << (*next == ',' ? "\n      ]" : "]") << "\n    }";
		separator = ",\n";
	}
	out << "\n  }\n}\n";
	return out.str();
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

void KiCadSymbol::Write(std::ostream &out) const {
	out.imbue(std::locale::classic());
	out << "{\"reference\":" << JsonString{reference} << ",\"value\":" << JsonString{value}
	    << ",\"width\":" << width << ",\"height\":" << height << ",\"pin_length\":" << pinLength << ",\"pins\":[";
	for (size_t i = 0; i < pins.size(); ++i) {
		const auto &pin = pins[i];
		if (i) out << ',';
		out << "{\"number\":" << JsonString{pin.number} << ",\"name\":" << JsonString{pin.name}
		    << ",\"x\":" << pin.x << ",\"y\":" << pin.y << ",\"right\":" << (pin.right ? "true" : "false") << '}';
	}
	out << "]}";
}
