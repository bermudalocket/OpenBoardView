#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "ComponentTypes.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "GUI/widgets.h"
#include "imgui/imgui.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {
	std::string NormalizeMeasurement(const std::string &value, EComponentType type) {
		std::string normalized = value;
		for (char &ch : normalized) if (ch == 'K') ch = 'k';

		if (type == kComponentTypeCapacitor && normalized.size() > 1) {
			auto canonicalizePrefix = [](char ch) -> char {
				switch (static_cast<char>(std::tolower(static_cast<unsigned char>(ch)))) {
					case 'p': return 'p';
					case 'n': return 'n';
					case 'u': return 'u';
					case 'm': return 'm';
					default: return '\0';
				}
			};

			char &last = normalized.back();
			if (std::tolower(static_cast<unsigned char>(last)) == 'f' && normalized.size() > 2) {
				char prefix = canonicalizePrefix(normalized[normalized.size() - 2]);
				if (prefix) {
					normalized[normalized.size() - 2] = prefix;
					last = 'F';
				}
			} else {
				char prefix = canonicalizePrefix(last);
				if (prefix) {
					last = prefix;
					normalized += 'F';
				}
			}
		}
		return normalized;
	}
}

void BoardView::RenameDialog() {
	if (ImGui::BeginPopupModal("Rename##rendiag", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		if (m_renameType == "net") {
			ImGui::Text("Rename Net");
		} else if (m_renameType == "pin") {
			ImGui::Text("Rename Pin (%s)", m_renamePinCompOriginal.c_str());
		} else if (m_renameType == "pinfunction") {
			ImGui::Text("Set Ball Function (%s)", m_renamePinCompOriginal.c_str());
		} else {
			ImGui::Text("Rename Component (REFDES)");
		}
		ImGui::Text("Original: %s", m_renameOriginal.c_str());
		ImGui::SetNextItemWidth(300);
		if (ImGui::IsWindowAppearing()) {
			bool already_renamed = (strcmp(m_renameBuf, m_renameOriginal.c_str()) != 0);
			if (!already_renamed) {
				const char *clip = ImGui::GetClipboardText();
				if (clip && clip[0]) {
					strncpy(m_renameBuf, clip, sizeof(m_renameBuf) - 1);
					m_renameBuf[sizeof(m_renameBuf) - 1] = '\0';
				}
			}
			ImGui::SetKeyboardFocusHere();
		}
		bool commit = ImGui::InputText("New name##rendiaginput", m_renameBuf, sizeof(m_renameBuf),
		                               ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::Spacing();

		std::string renameType = m_renameType, original = m_renameOriginal, pinComp = m_renamePinCompOriginal;
		auto doRename = [this, renameType, original, pinComp](const std::string &alias) {
			if (renameType == "net")             DoRenameNet(original, alias);
			else if (renameType == "pin")        DoRenamePin(pinComp, original, alias);
			else if (renameType == "pinfunction") DoSetPinFunction(pinComp, original, alias);
			else                                 DoRenameComponent(original, alias);
		};
		std::string oldAlias;
		if (renameType == "net") {
			auto it = m_boardState.netRenames.find(original);
			oldAlias = (it != m_boardState.netRenames.end()) ? it->second : "";
		} else if (renameType == "pin") {
			auto it = m_boardState.pinRenames.find(pinComp + ":" + original);
			oldAlias = (it != m_boardState.pinRenames.end()) ? it->second : "";
		} else if (renameType == "pinfunction") {
			auto it = m_boardState.pinFunctions.find(pinComp + ":" + original);
			oldAlias = (it != m_boardState.pinFunctions.end()) ? it->second : "";
		} else {
			auto it = m_boardState.componentRenames.find(original);
			oldAlias = (it != m_boardState.componentRenames.end()) ? it->second : "";
		}

		if (ImGui::Button("Apply") || commit) {
			std::string newAlias = m_renameBuf;
			if (renameType == "net") {
				auto absorbed = DoRenameNet(original, newAlias);
				PushUndo("Rename " + original + " -> " + newAlias,
				    [this, original, oldAlias, absorbed]() { UndoRenameNet(original, oldAlias, absorbed); },
				    [this, original, newAlias]() { DoRenameNet(original, newAlias); });
			} else {
				doRename(newAlias);
				PushUndo("Rename " + original + " -> " + newAlias,
				    [doRename, oldAlias]() { doRename(oldAlias); },
				    [doRename, newAlias]() { doRename(newAlias); });
			}
			m_needsRedraw = true;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Revert to Original")) {
			if (renameType == "net") {
				auto absorbed = DoRenameNet(original, "");
				PushUndo("Revert " + original + " to original",
				    [this, original, oldAlias, absorbed]() { UndoRenameNet(original, oldAlias, absorbed); },
				    [this, original]() { DoRenameNet(original, ""); });
			} else {
				doRename("");
				PushUndo("Revert " + original + " to original",
				    [doRename, oldAlias]() { doRename(oldAlias); },
				    [doRename]() { doRename(""); });
			}
			m_needsRedraw = true;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

void BoardView::ICDetailsDialog() {
	if (m_showICDetailsDialog) {
		ImGui::OpenPopup("IC Name and Top Mark");
		m_showICDetailsDialog = false;
	}
	if (!ImGui::BeginPopupModal("IC Name and Top Mark", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
	ImGui::Text("Component: %s", m_icDetailsOriginal.c_str());
	ImGui::SetNextItemWidth(320.f);
	bool commit = ImGui::InputText("IC name##icdetails", m_icNameBuf, sizeof(m_icNameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
	ImGui::SetNextItemWidth(320.f);
	commit = ImGui::InputText("Top mark##icdetails", m_icTopMarkBuf, sizeof(m_icTopMarkBuf), ImGuiInputTextFlags_EnterReturnsTrue) || commit;
	ImGui::Spacing();
	std::string original = m_icDetailsOriginal;
	auto oldIt = m_boardState.componentICDetails.find(original);
	std::string oldName = oldIt == m_boardState.componentICDetails.end() ? "" : oldIt->second.name;
	std::string oldTopMark = oldIt == m_boardState.componentICDetails.end() ? "" : oldIt->second.topMark;
	if (ImGui::Button("Apply") || commit) {
		std::string name = m_icNameBuf;
		std::string topMark = m_icTopMarkBuf;
		DoSetComponentICDetails(original, name, topMark);
		PushUndo("Set IC details: " + original,
		    [this, original, oldName, oldTopMark]() { DoSetComponentICDetails(original, oldName, oldTopMark); },
		    [this, original, name, topMark]() { DoSetComponentICDetails(original, name, topMark); });
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Clear")) {
		DoSetComponentICDetails(original, "", "");
		PushUndo("Clear IC details: " + original,
		    [this, original, oldName, oldTopMark]() { DoSetComponentICDetails(original, oldName, oldTopMark); },
		    [this, original]() { DoSetComponentICDetails(original, "", ""); });
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}

void BoardView::OpenComponentValueDialog(const Component &component) {
	m_measurementCompOriginal = component.original_name;
	m_measurementRevision = m_boardState.activeRevision;
	m_measurementValue = m_boardState.GetAssignedComponentMeasurement(m_measurementCompOriginal, m_measurementRevision);
	m_measurementSaveFailed = false;
	m_showMeasurementDialog = true;
}

bool BoardView::RenderComponentValueScope(std::string &revision) {
	if (m_boardState.revisions.empty()) return false;
	bool changed = false;
	ImGui::SetNextItemWidth(DPI(190));
	if (ImGui::BeginCombo("Value for", revision.empty() ? "Board default" : revision.c_str())) {
		if (ImGui::Selectable("Board default##default_value", revision.empty()) && !revision.empty()) {
			revision.clear();
			changed = true;
		}
		for (const auto &name : m_boardState.revisions) {
			ImGui::PushID(name.c_str());
			if (ImGui::Selectable(name.c_str(), name == revision) && name != revision) {
				revision = name;
				changed = true;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	return changed;
}

void BoardView::MeasurementDialog() {
	if (!ImGui::BeginPopupModal("Set Measurement##measdiag", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

	const Component *comp = nullptr;
	if (m_board) {
		for (const auto &candidate : m_board->Components()) {
			if (candidate->original_name == m_measurementCompOriginal) {
				comp = candidate.get();
				break;
			}
		}
	}
	if (!comp) {
		ImGui::TextDisabled("Component is no longer available.");
		if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	ImGui::Text("Component: %s", comp->name.c_str());
	if (RenderComponentValueScope(m_measurementRevision)) {
		m_measurementValue = m_boardState.GetAssignedComponentMeasurement(m_measurementCompOriginal, m_measurementRevision);
		m_measurementSaveFailed = false;
	}
	ImGui::TextDisabled("e.g. 10k, 100nF, 1N4148, 3.3V");
	const std::string &boardValue = m_boardState.GetAssignedComponentMeasurement(m_measurementCompOriginal, "");
	std::string hint;
	if (!m_measurementRevision.empty() && !boardValue.empty()) hint = "Board default: " + boardValue;
	ImGui::SetNextItemWidth(DPI(300));
	if (ImGui::IsWindowAppearing()) {
		if (m_measurementValue.empty() && hint.empty()) {
			const char *clip = ImGui::GetClipboardText();
			if (clip && clip[0]) m_measurementValue = clip;
		}
		ImGui::SetKeyboardFocusHere();
	}
	const bool commit = ImGui::InputTextWithHint("Value##measdiaginput", hint.c_str(), &m_measurementValue,
	                                           ImGuiInputTextFlags_EnterReturnsTrue);
	ImGui::Spacing();
	const bool apply = ImGui::Button("Apply") || commit;
	ImGui::SameLine();
	const bool clear = ImGui::Button(m_measurementRevision.empty() ? "Clear" : "Use board default");
	if (apply || clear) {
		const std::string next = clear ? "" : NormalizeMeasurement(m_measurementValue, comp->component_type);
		m_measurementSaveFailed = !ChangeComponentValue(*comp, m_measurementRevision, next);
		if (!m_measurementSaveFailed) ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
	if (m_measurementSaveFailed) ImGui::TextUnformatted("Could not save the value.");
	ImGui::EndPopup();
}

void BoardView::VoltageDialog() {
	if (ImGui::BeginPopupModal("Set Voltage##voltdiag", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::Text("Net: %s", m_voltageDialogNetDisplay.c_str());
		ImGui::Spacing();

		ImGui::SetNextItemWidth(160);
		ImGui::InputText("Expected (V)##expinput", m_voltageExpectedBuf, sizeof(m_voltageExpectedBuf));
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160);
		ImGui::InputText("Actual (V)##actinput", m_voltageActualBuf, sizeof(m_voltageActualBuf));
		ImGui::Spacing();

		float tol = config.voltageTolerance * 100.0f;
		ImGui::SetNextItemWidth(200);
		if (ImGui::SliderFloat("Tolerance %%##voltol", &tol, 0.5f, 50.0f, "%.1f%%")) {
			config.voltageTolerance = tol / 100.0f;
			obvconfig.WriteFloat("voltageTolerance", config.voltageTolerance);
		}
		ImGui::Spacing();

		std::string voltOriginal = m_voltageDialogNetOriginal;
		auto oldVoltIt = m_boardState.netVoltages.find(voltOriginal);
		NetVoltageEntry oldVolt = (oldVoltIt != m_boardState.netVoltages.end()) ? oldVoltIt->second : NetVoltageEntry{};
		bool hadVolt = oldVoltIt != m_boardState.netVoltages.end();
		auto applyVolt = [this, voltOriginal](bool present, NetVoltageEntry v) {
			if (!present) m_boardState.RemoveNetVoltage(voltOriginal);
			else          m_boardState.SetNetVoltage(voltOriginal, v.has_expected, v.expected, v.has_actual, v.actual);
		};
		if (ImGui::Button("Apply")) {
			NetVoltageEntry newVolt;
			newVolt.has_expected = (m_voltageExpectedBuf[0] != '\0');
			newVolt.has_actual   = (m_voltageActualBuf[0] != '\0');
			newVolt.expected     = newVolt.has_expected ? (float)atof(m_voltageExpectedBuf) : 0.0f;
			newVolt.actual       = newVolt.has_actual   ? (float)atof(m_voltageActualBuf)   : 0.0f;
			applyVolt(true, newVolt);
			PushUndo("Set voltage: " + voltOriginal,
			    [applyVolt, hadVolt, oldVolt]() { applyVolt(hadVolt, oldVolt); },
			    [applyVolt, newVolt]() { applyVolt(true, newVolt); });
			m_needsRedraw = true;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Clear")) {
			applyVolt(false, {});
			PushUndo("Clear voltage: " + voltOriginal,
			    [applyVolt, hadVolt, oldVolt]() { applyVolt(hadVolt, oldVolt); },
			    [applyVolt]() { applyVolt(false, {}); });
			m_needsRedraw = true;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) {
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

static std::string cxnJsonEscape(const std::string &s) {
	std::string r;
	for (char c : s) {
		switch (c) {
			case '"':  r += "\\\""; break;
			case '\\': r += "\\\\"; break;
			case '\n': r += "\\n";  break;
			case '\r': r += "\\r";  break;
			default:   r += c;
		}
	}
	return r;
}

// A 2-pin passive is functionally see-through (a stuffing resistor, a ferrite bead, a
// fuse) -- the real destination is whatever sits on its other pin. IC/connector/etc.
// peers are informative on their own, so we don't chase through those.
static bool IsPassiveShunt(const std::shared_ptr<Component> &c) {
	if (!c || c->pins.size() != 2) return false;
	switch (c->component_type) {
		case kComponentTypeResistor:
		case kComponentTypeInductor:
		case kComponentTypeRFInductor:
		case kComponentTypeFerriteBead:
		case kComponentTypeFuse:
		case kComponentTypeEMIFilter:
			return true;
		default:
			return false;
	}
}

std::string BoardView::BuildCxnJSON(std::shared_ptr<Component> root, Net *focusNet, int depth) {
	std::string j;

	// Follows a chain of consecutive passive shunts (stuffing resistors, ferrites, fuses)
	// starting from `shunt`'s far pin, up to `depth` hops, and returns the name of the net
	// at the far end. A shunt is just wire -- the net it leads to is what's informative,
	// not the shunt's peers -- so we report that net name directly rather than its peers.
	std::function<std::string(const std::shared_ptr<Component> &, Net *, std::vector<Component *> &, int)> resolveThroughNet;
	resolveThroughNet = [&](const std::shared_ptr<Component> &shunt, Net *arrivedNet, std::vector<Component *> &visited, int hopsLeft) -> std::string {
		std::shared_ptr<Pin> otherPin;
		for (auto &p : shunt->pins) {
			if (p->net != arrivedNet) { otherPin = p; break; }
		}
		if (!otherPin || !otherPin->net) return "";
		Net *otherNet = otherPin->net;
		if (otherNet->is_ground || otherNet->is_power || hopsLeft <= 0) return otherNet->name;

		// If this net's only other occupant is itself a shunt, keep chasing;
		// otherwise otherNet is the destination.
		std::shared_ptr<Component> nextShunt;
		int otherCount = 0;
		for (auto &np : otherNet->pins) {
			if (np->component == shunt) continue;
			if (np->component->is_dummy()) continue;
			if (ComponentIsEmpty(np->component->original_name)) continue;
			bool seen = false;
			for (auto *v : visited) if (v == np->component.get()) { seen = true; break; }
			if (seen) continue;
			otherCount++;
			if (IsPassiveShunt(np->component)) nextShunt = np->component;
		}
		if (otherCount == 1 && nextShunt) {
			visited.push_back(shunt.get());
			std::string result = resolveThroughNet(nextShunt, otherNet, visited, hopsLeft - 1);
			visited.pop_back();
			if (!result.empty()) return result;
		}
		return otherNet->name;
	};

	// One pin's peer, formatted per the minimal schema: a passive shunt becomes
	// { refdes, value?, to }; anything else (an IC, connector, ...) becomes { refdes, ball }.
	auto emitPeer = [&](const std::shared_ptr<Component> &peer, const std::string &peerPinName, Net *net) -> std::string {
		std::string s = "{ \"refdes\": \"" + cxnJsonEscape(peer->name) + "\"";
		if (IsPassiveShunt(peer)) {
			const auto &value = m_boardState.GetComponentMeasurement(peer->original_name);
			if (!value.empty()) s += ", \"value\": \"" + cxnJsonEscape(value) + "\"";
			std::vector<Component *> visited = {root.get(), peer.get()};
			std::string toNet = resolveThroughNet(peer, net, visited, depth - 1);
			if (!toNet.empty()) s += ", \"to\": \"" + cxnJsonEscape(toNet) + "\"";
		} else {
			s += ", \"ball\": \"" + cxnJsonEscape(peerPinName) + "\"";
		}
		s += " }";
		return s;
	};

	j += "{\n";
	j += "  \"refdes\": \"" + cxnJsonEscape(root->name) + "\",\n";
	j += "  \"pins\": {\n";

	bool firstPin = true;
	for (auto &pin : root->pins) {
		if (focusNet && pin->net != focusNet) continue;
		if (!pin->net) continue;
		if (pin->net->is_ground) continue; // terminal, not interesting
		if (pin->type == Pin::kPinTypeNotConnected || pin->type == Pin::kPinTypeUnkown) continue;

		Net *net = pin->net;
		std::string entry;

		if (net->is_power) {
			// Rails fan out to nearly everything on the board -- just name the rail.
			entry = "{ \"to\": \"" + cxnJsonEscape(net->name) + "\" }";
		} else {
			std::vector<std::pair<std::shared_ptr<Component>, std::string>> peers;
			for (auto &np : net->pins) {
				if (np->component == root) continue;
				if (np->component->is_dummy()) continue;
				if (ComponentIsEmpty(np->component->original_name)) continue;
				peers.push_back({np->component, np->name});
			}
			if (peers.empty()) continue; // dead end -- nothing to report

			if (peers.size() == 1) {
				entry = emitPeer(peers[0].first, peers[0].second, net);
			} else {
				entry = "[ ";
				for (size_t i = 0; i < peers.size(); ++i) {
					if (i > 0) entry += ", ";
					entry += emitPeer(peers[i].first, peers[i].second, net);
				}
				entry += " ]";
			}
		}

		if (!firstPin) j += ",\n";
		firstPin = false;
		j += "    \"" + cxnJsonEscape(pin->name) + "\": " + entry;
	}

	j += "\n  }\n}";
	return j;
}

void BoardView::CxnExportDialog(void) {
	ImGuiIO &io = ImGui::GetIO();
	ImVec2 center(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
	ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(700, 570), ImGuiCond_Appearing);
	ImGui::SetNextWindowSizeConstraints(ImVec2(500, 400), ImVec2(FLT_MAX, FLT_MAX));

	if (!ImGui::BeginPopupModal("Export Connection Map##cxndlg", nullptr, 0))
		return;

	if (!m_cxnExportRoot) {
		ImGui::Text("No component selected.");
		if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	// Header
	ImGui::Text("Connection map: %s", m_cxnExportRoot->name.c_str());
	if (!m_cxnExportRoot->mfgcode.empty()) {
		ImGui::SameLine();
		ImGui::TextDisabled("(%s)", m_cxnExportRoot->mfgcode.c_str());
	}
	if (m_cxnExportFocusNet) {
		ImGui::SameLine();
		ImGui::TextDisabled("  pin net: %s", m_cxnExportFocusNet->name.c_str());
	}
	ImGui::Separator();

	// ── Depth slider ──────────────────────────────────────────────────
	{
		ImGui::AlignTextToFramePadding();
		ImGui::Text("Depth:");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(200.0f);
		if (ImGui::SliderInt("##cxndepth", &m_cxnExportDepth, 1, 4)) {
			m_cxnExportJSON = BuildCxnJSON(m_cxnExportRoot, m_cxnExportFocusNet, m_cxnExportDepth);
		}

		// ── Connection diagram ─────────────────────────────────────────
		struct DiagNode { Component *comp; std::string label; int col, row; };
		struct DiagEdge { int from, to; std::string label; };
		std::vector<DiagNode> nodes;
		std::vector<DiagEdge> edges;
		std::vector<Component *> visited;

		nodes.push_back({m_cxnExportRoot.get(), m_cxnExportRoot->name, 0, 0});
		visited.push_back(m_cxnExportRoot.get());

		const int kMaxPerCol = 20;

		for (int d = 0; d < m_cxnExportDepth; d++) {
			int nodeCount  = (int)nodes.size();
			int nextColRows = 0;
			for (int ni = 0; ni < nodeCount; ni++) {
				if (nodes[ni].col != d) continue;
				Component *comp = nodes[ni].comp;
				for (auto &pin : comp->pins) {
					if (!pin->net) continue;
					if (pin->net->is_ground) continue;
					if (m_cxnExportFocusNet && d == 0 && pin->net != m_cxnExportFocusNet) continue;
					for (auto &np : pin->net->pins) {
						bool seen = false;
						for (auto *v : visited) if (v == np->component.get()) { seen = true; break; }
						if (seen) continue;
						if (np->component->is_dummy()) continue;
						if (nextColRows >= kMaxPerCol) continue;
						int newIdx = (int)nodes.size();
						nodes.push_back({np->component.get(), np->component->name, d + 1, nextColRows++});
						visited.push_back(np->component.get());
						std::string lbl = pin->name + " " + pin->net->name;
						bool dup = false;
						for (auto &e : edges) if (e.from == ni && e.to == newIdx) { e.label += "  " + lbl; dup = true; break; }
						if (!dup) edges.push_back({ni, newIdx, lbl});
					}
				}
			}
		}

		// Layout
		const float boxPadX = 8.0f, boxPadY = 3.0f, rowGap = 5.0f;
		float fontH = ImGui::GetFontSize();
		float boxH  = fontH + boxPadY * 2.0f;
		int numCols = m_cxnExportDepth + 1;

		std::vector<int> colRowCount(numCols, 0);
		for (auto &n : nodes) if (n.col < numCols) colRowCount[n.col]++;

		std::vector<float> colW(numCols, 50.0f);
		for (auto &n : nodes) {
			if (n.col >= numCols) continue;
			float tw = ImGui::CalcTextSize(n.label.c_str()).x;
			colW[n.col] = std::max(colW[n.col], tw + boxPadX * 2.0f);
		}

		float colGap = 50.0f;
		for (auto &e : edges) {
			float tw = ImGui::CalcTextSize(e.label.c_str()).x;
			if (tw + 10.0f > colGap) colGap = tw + 10.0f;
		}

		std::vector<float> colX(numCols, 0.0f);
		for (int c = 1; c < numCols; c++)
			colX[c] = colX[c - 1] + colW[c - 1] + colGap;

		float totalW = colX[numCols - 1] + colW[numCols - 1] + 10.0f;
		int maxRows  = 0;
		for (int r : colRowCount) if (r > maxRows) maxRows = r;
		float totalH = maxRows > 0 ? maxRows * (boxH + rowGap) - rowGap + 10.0f : 50.0f;

		auto getY = [&](const DiagNode &n) -> float {
			if (n.col >= numCols) return 0;
			float colH  = colRowCount[n.col] * (boxH + rowGap) - rowGap;
			float startY = (totalH - colH) * 0.5f + 5.0f;
			return startY + n.row * (boxH + rowGap);
		};

		// Fill whatever room the (resizable) popup gives us, so the diagram and JSON
		// panes grow along with the window instead of staying capped at a fixed size.
		ImVec2 availRegion = ImGui::GetContentRegionAvail();
		float reserve = ImGui::GetFrameHeightWithSpacing() + 8.0f; // trailing Spacing() + button row
		float viewH  = std::max(availRegion.y - reserve, 165.0f);
		float avail  = availRegion.x;
		float leftW  = avail * 0.55f;
		float rightW = avail - leftW - ImGui::GetStyle().ItemSpacing.x;
		ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.11f, 0.11f, 1.0f));
		ImGui::BeginChild("##cxncanvas", ImVec2(leftW, viewH), false, ImGuiWindowFlags_HorizontalScrollbar);
		ImGui::PopStyleColor();

		ImVec2 origin    = ImGui::GetCursorScreenPos();
		ImDrawList *draw = ImGui::GetWindowDrawList();
		ImGui::Dummy(ImVec2(totalW, totalH));

		const ImU32 fills[] = {
		    IM_COL32(40,  85, 165, 255),
		    IM_COL32(25, 115,  55, 255),
		    IM_COL32(135, 55, 155, 255),
		    IM_COL32(155, 90,  15, 255),
		    IM_COL32(125, 25,  25, 255),
		};
		const ImU32 colBorder  = IM_COL32(200, 200, 200, 100);
		const ImU32 colLine    = IM_COL32(130, 130, 130, 160);
		const ImU32 colText    = IM_COL32(240, 240, 240, 255);
		const ImU32 colEdgeTxt = IM_COL32(200, 185,  80, 210);

		for (auto &e : edges) {
			if (e.from >= (int)nodes.size() || e.to >= (int)nodes.size()) continue;
			auto &fn = nodes[e.from];
			auto &tn = nodes[e.to];
			float fx = origin.x + colX[fn.col] + colW[fn.col];
			float fy = origin.y + getY(fn) + boxH * 0.5f;
			float tx = origin.x + colX[tn.col];
			float ty = origin.y + getY(tn) + boxH * 0.5f;
			draw->AddLine(ImVec2(fx, fy), ImVec2(tx, ty), colLine, 1.0f);
			float elw  = ImGui::CalcTextSize(e.label.c_str()).x;
			float midX = (fx + tx) * 0.5f;
			// Anchor to the target's row rather than the from/to midpoint: when one root
			// pin fans out to many rows in the next column, averaging with the (fixed)
			// source y compresses every label toward the center and they pile up on
			// top of each other. Anchoring to ty keeps each label's spacing identical
			// to the row spacing of the boxes it labels.
			float midY = ty - fontH - 1.0f;
			draw->AddText(ImVec2(midX - elw * 0.5f, midY), colEdgeTxt, e.label.c_str());
		}

		for (auto &n : nodes) {
			if (n.col >= numCols) continue;
			float x = origin.x + colX[n.col];
			float y = origin.y + getY(n);
			float w = colW[n.col];
			ImU32 fill = fills[std::min(n.col, 4)];
			draw->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + boxH), fill, 3.0f);
			draw->AddRect(ImVec2(x, y), ImVec2(x + w, y + boxH), colBorder, 3.0f);
			float tw = ImGui::CalcTextSize(n.label.c_str()).x;
			draw->AddText(ImVec2(x + (w - tw) * 0.5f, y + boxPadY), colText, n.label.c_str());
		}

		if (nodes.size() == 1 && m_cxnExportDepth > 0) {
			const char *msg = "No external connections";
			float tw = ImGui::CalcTextSize(msg).x;
			draw->AddText(ImVec2(origin.x + totalW * 0.5f - tw * 0.5f, origin.y + totalH * 0.5f - fontH * 0.5f),
			    IM_COL32(150, 150, 150, 200), msg);
		}

		ImGui::EndChild();

		ImGui::SameLine();

		ImGui::BeginGroup();
		ImGui::Text("JSON:");
		ImGui::SetNextItemWidth(rightW);
		ImGui::InputTextMultiline("##cxnjson", &m_cxnExportJSON, ImVec2(rightW, viewH - ImGui::GetFrameHeightWithSpacing()), ImGuiInputTextFlags_ReadOnly);
		ImGui::EndGroup();
	}

	ImGui::Spacing();

	if (ImGui::Button("Copy to Clipboard")) {
		ImGui::SetClipboardText(m_cxnExportJSON.c_str());
	}
	ImGui::SameLine();
	if (ImGui::Button("Close") || keybindings.isPressed("CloseDialog")) {
		m_cxnExportRoot     = nullptr;
		m_cxnExportFocusNet = nullptr;
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndPopup();
}

void BoardView::FineTuneDialog(void) {
	if (!m_showFineTuneDialog) return;

	std::shared_ptr<Component> comp;
	if (m_board) {
		for (auto &c : m_board->Components()) {
			if (c->original_name == m_fineTuneCompOriginal) { comp = c; break; }
		}
	}
	if (!comp) {
		m_showFineTuneDialog = false;
		return;
	}

	ImGuiIO &io = ImGui::GetIO();
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
	ImGui::OpenPopup("Fine-Tune Component##finetune");
	if (!ImGui::BeginPopupModal("Fine-Tune Component##finetune", &m_showFineTuneDialog, ImGuiWindowFlags_AlwaysAutoResize)) return;

	ImGui::Text("Component: %s  (%zu pins)", comp->name.c_str(), comp->pins.size());
	ImGui::Separator();

	auto isSelected = [&](const std::string &num) {
		return std::find(m_fineTuneSelectedPins.begin(), m_fineTuneSelectedPins.end(), num) != m_fineTuneSelectedPins.end();
	};

	// ── board-space <-> screen-space transform, fit comp->omin..omax with margin ──
	const ImVec2 canvasSize(420.f, 420.f);
	float bw = std::max(1.f, comp->omax.x - comp->omin.x);
	float bh = std::max(1.f, comp->omax.y - comp->omin.y);
	float margin = std::max(bw, bh) * 0.3f + 20.f;
	ImVec2 viewMin(comp->omin.x - margin, comp->omin.y - margin);
	ImVec2 viewMax(comp->omax.x + margin, comp->omax.y + margin);
	float viewW = viewMax.x - viewMin.x, viewH = viewMax.y - viewMin.y;
	float scale = std::min(canvasSize.x / viewW, canvasSize.y / viewH);
	// center the (possibly non-square) view box within the canvas
	ImVec2 fitOffset((canvasSize.x - viewW * scale) * 0.5f, (canvasSize.y - viewH * scale) * 0.5f);

	ImGui::BeginChild("##finetunepreview", canvasSize, true);
	ImVec2 canvasOrigin = ImGui::GetCursorScreenPos();
	ImDrawList *draw    = ImGui::GetWindowDrawList();

	// Mirror X to match the main canvas: CoordToScreen() flips X whenever the bottom
	// side is being viewed (m_current_side), so a component's pins appear left-right
	// reversed there relative to this dialog's always-unmirrored local view unless we
	// mirror here too -- otherwise dragging a pin to "look right" in the preview leaves
	// it backwards on the real board.
	auto toScreen = [&](ImVec2 b) -> ImVec2 {
		float bx = m_current_side ? (viewMin.x + viewMax.x - b.x) : b.x;
		return ImVec2(canvasOrigin.x + fitOffset.x + (bx - viewMin.x) * scale,
		              canvasOrigin.y + fitOffset.y + (b.y - viewMin.y) * scale);
	};

	// Body outline
	draw->AddRect(toScreen(comp->omin), toScreen(comp->omax), 0xff888888, 0.f, 0, 1.5f);

	// Symmetry guides
	if (m_fineTuneShowVSym) {
		float sx = toScreen(comp->centerpoint).x;
		draw->AddLine(ImVec2(sx, canvasOrigin.y), ImVec2(sx, canvasOrigin.y + canvasSize.y), 0x80ff8800, 1.f);
	}
	if (m_fineTuneShowHSym) {
		float sy = toScreen(comp->centerpoint).y;
		draw->AddLine(ImVec2(canvasOrigin.x, sy), ImVec2(canvasOrigin.x + canvasSize.x, sy), 0x80ff8800, 1.f);
	}

	// Live drag handling
	bool isDragging = !m_fineTuneDraggingPin.empty();
	std::shared_ptr<Pin> dragPin;
	if (isDragging) {
		for (auto &p : comp->pins) {
			if (p->original_number == m_fineTuneDraggingPin) { dragPin = p; break; }
		}
		if (!dragPin) { m_fineTuneDraggingPin.clear(); isDragging = false; }
	}

	if (isDragging && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
		ImVec2 mouse = ImGui::GetMousePos();
		ImVec2 mouseDelta(mouse.x - m_fineTuneDragStartMouse.x, mouse.y - m_fineTuneDragStartMouse.y);
		// Board-space X runs opposite to screen-space X under the mirror applied by toScreen above.
		float dragXSign = m_current_side ? -1.f : 1.f;
		ImVec2 candidate(m_fineTuneDragStartBoardPos.x + dragXSign * mouseDelta.x / scale,
		                  m_fineTuneDragStartBoardPos.y + mouseDelta.y / scale);

		// Snap candidate to any other pin's X/Y within the threshold, drawing a guide line when it does
		bool snappedX = false, snappedY = false;
		for (auto &p : comp->pins) {
			if (p->original_number == m_fineTuneDraggingPin) continue;
			if (!snappedX && std::abs(p->position.x - candidate.x) < m_fineTuneSnapDelta) {
				candidate.x = p->position.x;
				snappedX    = true;
				float sx = toScreen(ImVec2(candidate.x, 0)).x;
				draw->AddLine(ImVec2(sx, canvasOrigin.y), ImVec2(sx, canvasOrigin.y + canvasSize.y), 0xff00ddff, 1.5f);
			}
			if (!snappedY && std::abs(p->position.y - candidate.y) < m_fineTuneSnapDelta) {
				candidate.y = p->position.y;
				snappedY    = true;
				float sy = toScreen(ImVec2(0, candidate.y)).y;
				draw->AddLine(ImVec2(canvasOrigin.x, sy), ImVec2(canvasOrigin.x + canvasSize.x, sy), 0xff00ddff, 1.5f);
			}
		}

		float dx = candidate.x - dragPin->position.x;
		float dy = candidate.y - dragPin->position.y;
		if (dx != 0.f || dy != 0.f) {
			// Move the dragged pin plus every other currently-selected pin by the same delta
			for (auto &p : comp->pins) {
				bool moveThis = (p->original_number == m_fineTuneDraggingPin) || isSelected(p->original_number);
				if (!moveThis) continue;
				p->position.x += dx;
				p->position.y += dy;
			}
		}
	} else if (isDragging) {
		// Mouse released: persist final positions
		for (auto &p : comp->pins) {
			bool moved = (p->original_number == m_fineTuneDraggingPin) || isSelected(p->original_number);
			if (!moved) continue;
			BoardState::UserComponentPin ucp;
			ucp.comp_name = comp->original_name;
			ucp.number    = p->original_number;
			ucp.x         = p->position.x;
			ucp.y         = p->position.y;
			ucp.diameter  = p->diameter;
			m_boardState.AddUserComponentPin(ucp);
		}
		m_fineTuneDraggingPin.clear();
	}

	// Draw pins + hit-test clicks
	for (auto &p : comp->pins) {
		ImVec2 spos  = toScreen(ImVec2(p->position.x, p->position.y));
		float srad   = std::max(3.f, p->diameter * 0.5f * scale);
		bool sel     = isSelected(p->original_number);
		bool dragged = (p->original_number == m_fineTuneDraggingPin);
		uint32_t col = dragged ? 0xff00ddff : (sel ? 0xff00ff00 : 0xffcccccc);
		draw->AddCircleFilled(spos, srad, col & 0x66ffffff);
		draw->AddCircle(spos, srad, col, 16, dragged ? 2.5f : 1.5f);
		draw->AddText(ImVec2(spos.x + srad + 2, spos.y - 6), 0xffffffff, p->name.c_str());

		ImVec2 mouse = ImGui::GetMousePos();
		float dist2  = (mouse.x - spos.x) * (mouse.x - spos.x) + (mouse.y - spos.y) * (mouse.y - spos.y);
		if (ImGui::IsWindowHovered() && dist2 < std::max(srad * srad, 36.f) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			if (io.KeyCtrl) {
				if (sel)
					m_fineTuneSelectedPins.erase(std::remove(m_fineTuneSelectedPins.begin(), m_fineTuneSelectedPins.end(), p->original_number), m_fineTuneSelectedPins.end());
				else
					m_fineTuneSelectedPins.push_back(p->original_number);
			} else {
				m_fineTuneSelectedPins.assign(1, p->original_number);
				m_fineTuneDraggingPin       = p->original_number;
				m_fineTuneDragStartMouse    = mouse;
				m_fineTuneDragStartBoardPos = ImVec2(p->position.x, p->position.y);
			}
		}
	}

	ImGui::EndChild();

	// ── Controls ──────────────────────────────────────────────────
	ImGui::Text("Selected: %zu pin(s)", m_fineTuneSelectedPins.size());
	ImGui::SameLine();
	if (ImGui::Button("Select All Pins##ftselectall")) {
		m_fineTuneSelectedPins.clear();
		for (auto &p : comp->pins) m_fineTuneSelectedPins.push_back(p->original_number);
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(m_fineTuneSelectedPins.empty());
	if (ImGui::Button("Delete Selected##ftdeletesel")) {
		for (auto &num : m_fineTuneSelectedPins) m_boardState.RemoveUserComponentPin(comp->original_name, num);
		auto &pins = comp->pins;
		pins.erase(std::remove_if(pins.begin(), pins.end(),
		    [&](const std::shared_ptr<Pin> &p) { return isSelected(p->original_number); }), pins.end());
		auto &boardPins = m_board->Pins();
		boardPins.erase(std::remove_if(boardPins.begin(), boardPins.end(),
		    [&](const std::shared_ptr<Pin> &p) { return p->component == comp && isSelected(p->original_number); }), boardPins.end());
		m_fineTuneSelectedPins.clear();
		m_fineTuneDraggingPin.clear();
		m_needsRedraw = true;
	}
	ImGui::EndDisabled();

	auto persistPin = [&](std::shared_ptr<Pin> &p) {
		BoardState::UserComponentPin ucp;
		ucp.comp_name = comp->original_name;
		ucp.number    = p->original_number;
		ucp.x         = p->position.x;
		ucp.y         = p->position.y;
		ucp.diameter  = p->diameter;
		m_boardState.AddUserComponentPin(ucp);
	};

	// Pin size override — applies to the current selection
	{
		float sizeBuf = 0.f;
		for (auto &p : comp->pins) {
			if (isSelected(p->original_number)) { sizeBuf = p->diameter; break; }
		}
		ImGui::BeginDisabled(m_fineTuneSelectedPins.empty());
		ImGui::SetNextItemWidth(120);
		if (ImGui::DragFloat("Pin size (mils)##ftsize", &sizeBuf, 0.5f, 1.f, 200.f, "%.1f")) {
			for (auto &p : comp->pins) {
				if (!isSelected(p->original_number)) continue;
				p->diameter = sizeBuf;
				persistPin(p);
			}
		}
		ImGui::EndDisabled();
	}

	// Respace evenly along the selection's dominant axis
	{
		ImGui::SetNextItemWidth(120);
		ImGui::DragFloat("Pitch (mils)##ftpitch", &m_fineTunePitch, 1.f, 1.f, 500.f, "%.1f");
		ImGui::SameLine();
		ImGui::BeginDisabled(m_fineTuneSelectedPins.size() < 2);
		if (ImGui::Button("Respace##ftrespace")) {
			std::vector<std::shared_ptr<Pin>> sel;
			for (auto &p : comp->pins) if (isSelected(p->original_number)) sel.push_back(p);
			float minX = sel[0]->position.x, maxX = sel[0]->position.x;
			float minY = sel[0]->position.y, maxY = sel[0]->position.y;
			float cx = 0.f, cy = 0.f;
			for (auto &p : sel) {
				minX = std::min(minX, p->position.x); maxX = std::max(maxX, p->position.x);
				minY = std::min(minY, p->position.y); maxY = std::max(maxY, p->position.y);
				cx += p->position.x; cy += p->position.y;
			}
			cx /= sel.size(); cy /= sel.size();
			bool horizontal = (maxX - minX) >= (maxY - minY);
			if (horizontal)
				std::sort(sel.begin(), sel.end(), [](auto &a, auto &b) { return a->position.x < b->position.x; });
			else
				std::sort(sel.begin(), sel.end(), [](auto &a, auto &b) { return a->position.y < b->position.y; });
			// Never let the spread exceed the component's own body size.
			float maxSpan = horizontal ? (comp->omax.x - comp->omin.x) : (comp->omax.y - comp->omin.y);
			float pitch   = (sel.size() > 1) ? std::min(m_fineTunePitch, maxSpan / (sel.size() - 1)) : m_fineTunePitch;
			float span    = (sel.size() - 1) * pitch;
			for (size_t i = 0; i < sel.size(); ++i) {
				if (horizontal) {
					sel[i]->position.x = std::clamp(cx - span * 0.5f + i * pitch, comp->omin.x, comp->omax.x);
					sel[i]->position.y = cy;
				} else {
					sel[i]->position.x = cx;
					sel[i]->position.y = std::clamp(cy - span * 0.5f + i * pitch, comp->omin.y, comp->omax.y);
				}
				persistPin(sel[i]);
			}
		}
		ImGui::EndDisabled();
	}

	// Snap to nearest body edge, inset by padding
	{
		ImGui::SetNextItemWidth(120);
		ImGui::DragFloat("Edge padding (mils)##ftpad", &m_fineTunePadding, 0.5f, 0.f, 200.f, "%.1f");
		ImGui::SameLine();
		if (ImGui::Button("Snap to edges##ftsnap")) {
			std::vector<std::shared_ptr<Pin>> targets;
			for (auto &p : comp->pins)
				if (m_fineTuneSelectedPins.empty() || isSelected(p->original_number)) targets.push_back(p);
			for (auto &p : targets) {
				float dL = std::abs(p->position.x - comp->omin.x);
				float dR = std::abs(comp->omax.x - p->position.x);
				float dT = std::abs(p->position.y - comp->omin.y);
				float dB = std::abs(comp->omax.y - p->position.y);
				float dmin = std::min({dL, dR, dT, dB});
				if (dmin == dL)      p->position.x = comp->omin.x + m_fineTunePadding;
				else if (dmin == dR) p->position.x = comp->omax.x - m_fineTunePadding;
				else if (dmin == dT) p->position.y = comp->omin.y + m_fineTunePadding;
				else                 p->position.y = comp->omax.y - m_fineTunePadding;
				persistPin(p);
			}
		}
	}

	// Generate a common header-pin grid: rows x cols, spaced by pitch, inset from the
	// body edges by padding. Pitch is clamped per-axis so the grid never exceeds the
	// component's own width/height, same hard-boundary rule as Respace above.
	{
		ImGui::Separator();
		ImGui::Text("Generate Grid Pattern");
		ImGui::SetNextItemWidth(80);
		ImGui::DragInt("Rows##ftgridrows", &m_fineTuneGridRows, 1, 1, 200);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(80);
		ImGui::DragInt("Cols##ftgridcols", &m_fineTuneGridCols, 1, 1, 200);

		ImGui::SetNextItemWidth(120);
		ImGui::DragFloat("Pitch (mils)##ftgridpitch", &m_fineTunePitch, 1.f, 1.f, 500.f, "%.1f");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(120);
		ImGui::DragFloat("Padding (mils)##ftgridpad", &m_fineTunePadding, 0.5f, 0.f, 200.f, "%.1f");

		ImGui::SetNextItemWidth(120);
		ImGui::DragFloat("Radius (mils)##ftgridradius", &m_fineTuneGridRadius, 0.5f, 1.f, 200.f, "%.1f");

		if (ImGui::Button("Generate Grid##ftgengrid")) {
			int rows = std::max(1, m_fineTuneGridRows);
			int cols = std::max(1, m_fineTuneGridCols);

			float availW = std::max(0.f, (comp->omax.x - comp->omin.x) - 2.f * m_fineTunePadding);
			float availH = std::max(0.f, (comp->omax.y - comp->omin.y) - 2.f * m_fineTunePadding);
			float pitchX = (cols > 1) ? std::min(m_fineTunePitch, availW / (cols - 1)) : m_fineTunePitch;
			float pitchY = (rows > 1) ? std::min(m_fineTunePitch, availH / (rows - 1)) : m_fineTunePitch;

			float startX = comp->centerpoint.x - (cols - 1) * pitchX * 0.5f;
			float startY = comp->centerpoint.y - (rows - 1) * pitchY * 0.5f;

			int maxNum = 0;
			for (auto &p : comp->pins) {
				try { int n = std::stoi(p->original_number); if (n > maxNum) maxNum = n; } catch (...) {}
			}

			for (int r = 0; r < rows; ++r) {
				for (int c = 0; c < cols; ++c) {
					std::string num = std::to_string(++maxNum);
					float px = startX + c * pitchX;
					float py = startY + r * pitchY;

					BoardState::UserComponentPin ucp;
					ucp.comp_name = comp->original_name;
					ucp.number    = num;
					ucp.x         = px;
					ucp.y         = py;
					ucp.diameter  = m_fineTuneGridRadius;
					m_boardState.AddUserComponentPin(ucp);

					auto pin             = std::make_shared<Pin>();
					pin->type            = Pin::kPinTypeComponent;
					pin->number          = num;
					pin->original_number = num;
					pin->name            = num;
					pin->position.x      = px;
					pin->position.y      = py;
					pin->diameter        = m_fineTuneGridRadius;
					pin->net             = nullptr;
					pin->component       = comp;
					comp->pins.push_back(pin);
					m_board->Pins().push_back(pin);
				}
			}
			m_needsRedraw = true;
		}
	}

	ImGui::Checkbox("Show vertical guide##ftvsym", &m_fineTuneShowVSym);
	ImGui::SameLine();
	ImGui::Checkbox("Show horizontal guide##fthsym", &m_fineTuneShowHSym);

	ImGui::Separator();
	if (ImGui::Button("Done##ftdone") || keybindings.isPressed("CloseDialog")) {
		m_showFineTuneDialog = false;
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndPopup();
	m_needsRedraw = true;
}

std::shared_ptr<Component> BoardView::MakeUserComponent(const BoardState::UserComponent &uc) {
	auto comp           = std::make_shared<Component>();
	comp->name          = uc.name;
	comp->original_name = uc.name;
	comp->component_type = ClassifyByRefdes(uc.name);
	comp->revision      = uc.revision;
	comp->board_side    = (uc.side == 0) ? kBoardSideTop : kBoardSideBottom;
	comp->mount_type    = Component::kMountTypeSMD;
	float hw = uc.w / 2.0f, hh = uc.h / 2.0f;
	comp->outline[0]  = {uc.x - hw, uc.y - hh};
	comp->outline[1]  = {uc.x + hw, uc.y - hh};
	comp->outline[2]  = {uc.x + hw, uc.y + hh};
	comp->outline[3]  = {uc.x - hw, uc.y + hh};
	comp->hull.assign(comp->outline.begin(), comp->outline.end());
	comp->omin        = {uc.x - hw, uc.y - hh};
	comp->omax        = {uc.x + hw, uc.y + hh};
	comp->centerpoint = {uc.x, uc.y};
	comp->outline_done = true;
	return comp;
}

std::pair<std::shared_ptr<Component>, std::vector<std::shared_ptr<Pin>>>
BoardView::MakeBGAComponent(const BoardState::UserBGA &bga) {
	// JEDEC row letters: skip I, O, Q, S, X, Z
	static const char kBGARows[] = "ABCDEFGHJKLMNPRTUVWY"
	                               "abcdefghjklmnprtuvwy"
	                               "AABBCCDDEEFFGGHHKKLL"; // wraps for >20 rows
	// Ball grid extent is center-to-center across the outermost balls; the package body
	// extends `padding` further out from the outermost ball center on each side.
	float gridHalfW = ((bga.cols - 1) * bga.pitch) / 2.0f;
	float gridHalfH = ((bga.rows - 1) * bga.pitch) / 2.0f;
	float hw = gridHalfW + bga.padding;
	float hh = gridHalfH + bga.padding;

	auto comp           = std::make_shared<Component>();
	comp->name          = bga.name;
	comp->original_name = bga.name;
	comp->component_type = ClassifyByRefdes(bga.name);
	comp->revision      = bga.revision;
	comp->board_side    = (bga.side == 0) ? kBoardSideTop : kBoardSideBottom;
	comp->mount_type    = Component::kMountTypeSMD;
	comp->outline[0]  = {bga.x - hw, bga.y - hh};
	comp->outline[1]  = {bga.x + hw, bga.y - hh};
	comp->outline[2]  = {bga.x + hw, bga.y + hh};
	comp->outline[3]  = {bga.x - hw, bga.y + hh};
	comp->hull.assign(comp->outline.begin(), comp->outline.end());
	comp->omin        = {bga.x - hw, bga.y - hh};
	comp->omax        = {bga.x + hw, bga.y + hh};
	comp->centerpoint = {bga.x, bga.y};
	comp->outline_done = true;

	std::vector<std::shared_ptr<Pin>> pins;

	// Fine-Tune persists edited pins per-component the same way it does for plain user
	// components; if any exist for this BGA, they supersede the default JEDEC grid below
	// (the grid is only ever regenerated for a BGA that Fine-Tune has never touched).
	std::vector<BoardState::UserComponentPin> overrides;
	for (auto &ucp : m_boardState.userComponentPins)
		if (ucp.comp_name == bga.name) overrides.push_back(ucp);

	if (!overrides.empty()) {
		for (auto &ucp : overrides) {
			auto pin             = std::make_shared<Pin>();
			pin->type            = Pin::kPinTypeComponent;
			pin->number          = ucp.number;
			pin->original_number = ucp.number;
			pin->name            = ucp.number;
			pin->position.x      = ucp.x;
			pin->position.y      = ucp.y;
			pin->diameter        = ucp.diameter;
			pin->net             = nullptr;
			pin->component       = comp;
			comp->pins.push_back(pin);
			pins.push_back(pin);
		}
		return {comp, pins};
	}

	int rowLen = (int)(sizeof(kBGARows) - 1);
	for (int r = 0; r < bga.rows; r++) {
		char rowLetter = kBGARows[r % rowLen];
		for (int c = 0; c < bga.cols; c++) {
			char numBuf[16];
			snprintf(numBuf, sizeof(numBuf), "%c%d", rowLetter, c + 1);
			auto pin            = std::make_shared<Pin>();
			pin->type           = Pin::kPinTypeComponent;
			pin->number         = numBuf;
			pin->original_number = numBuf;
			pin->name           = numBuf;
			pin->position.x     = bga.x - gridHalfW + c * bga.pitch;
			pin->position.y     = bga.y - gridHalfH + r * bga.pitch;
			pin->diameter       = bga.ball_d;
			pin->net            = nullptr;
			pin->component      = comp;
			comp->pins.push_back(pin);
			pins.push_back(pin);
		}
	}
	return {comp, pins};
}

std::shared_ptr<Component> BoardView::DuplicateComponent(Component *src) {
	if (!src || !m_board) return nullptr;

	// Name collision handling: try "<src>_2", "_3", ... against Component::name AND original_name.
	std::string baseName = src->name;
	std::string newName;
	for (int suffix = 2; ; ++suffix) {
		std::string candidate = baseName + "_" + std::to_string(suffix);
		bool collide = false;
		for (auto &c : m_board->Components())
			if (c->name == candidate || c->original_name == candidate) { collide = true; break; }
		if (!collide) { newName = candidate; break; }
	}

	float w = src->omax.x - src->omin.x;
	float h = src->omax.y - src->omin.y;
	constexpr float kDuplicateMargin = 20.f; // board units, clear of the source regardless of its rotation
	float newCx = src->omax.x + kDuplicateMargin + w / 2.0f; // placed to the right of the source
	float newCy = src->centerpoint.y;

	BoardState::UserComponent uc;
	uc.name = newName;
	uc.x = newCx; uc.y = newCy;
	uc.w = w; uc.h = h;
	uc.side = (src->board_side == kBoardSideBottom) ? 1 : 0;
	uc.revision = src->revision;
	m_boardState.AddUserComponent(uc);
	auto newComp = MakeUserComponent(uc);
	newComp->component_type = src->component_type; // in-session cosmetic match; not persisted

	for (auto &srcPin : src->pins) {
		BoardState::UserComponentPin ucp;
		ucp.comp_name = newName;
		ucp.number    = srcPin->original_number.empty() ? srcPin->number : srcPin->original_number;
		ucp.x         = newComp->omin.x + (srcPin->position.x - src->omin.x);
		ucp.y         = newComp->omin.y + (srcPin->position.y - src->omin.y);
		ucp.diameter  = srcPin->diameter;
		m_boardState.AddUserComponentPin(ucp);

		auto newPin             = std::make_shared<Pin>();
		newPin->type            = Pin::kPinTypeComponent;
		newPin->number          = ucp.number;
		newPin->original_number = ucp.number;
		newPin->name            = ucp.number;
		newPin->position.x      = ucp.x;
		newPin->position.y      = ucp.y;
		newPin->diameter        = ucp.diameter;
		newPin->net             = nullptr; // duplicated pins start unconnected
		newPin->component       = newComp;
		newComp->pins.push_back(newPin);
		m_board->Pins().push_back(newPin);
	}

	m_board->Components().push_back(newComp);
	return newComp;
}

void BoardView::AddComponentDialog() {
	if (m_showAddComponentDialog) {
		ImGui::OpenPopup("Place Component");
		m_showAddComponentDialog = false;
	}
	if (!ImGui::BeginPopup("Place Component", ImGuiWindowFlags_AlwaysAutoResize)) return;

	const char *sides[] = {"Top", "Bottom"};
	ImGui::InputText("Name", m_addComponentNameBuf, sizeof(m_addComponentNameBuf));
	ImGui::InputInt("Terminals / pads / pins", &m_addComponentPinCount);
	m_addComponentPinCount = std::max(1, std::min(256, m_addComponentPinCount));
	ImGui::Combo("Side", &m_addComponentSide, sides, 2);
	std::string revisionPreview = m_addComponentRevision.empty() ? "All revisions" : m_addComponentRevision;
	if (ImGui::BeginCombo("Revision", revisionPreview.c_str())) {
		if (ImGui::Selectable("All revisions", m_addComponentRevision.empty())) m_addComponentRevision.clear();
		for (const auto &revision : m_boardState.revisions)
			if (ImGui::Selectable(revision.c_str(), m_addComponentRevision == revision)) m_addComponentRevision = revision;
		ImGui::EndCombo();
	}

	// Package choices follow common package families while still allowing a generic footprint.
	static const char *smallPackages[] = {"Generic", "0201", "0402", "0603", "0805", "1206", "1210", "2010", "2512"};
	static const char *threePackages[] = {"Generic 3-pin", "SOT-23"};
	static const char *fourPackages[] = {"Generic 4-pad", "Crystal", "Dual inductor", "Filter"};
	static const char *fivePackages[] = {"Generic 5-pin", "SOT-23-5", "QFN", "BGA"};
	static const char *manyPackages[] = {"Generic", "QFN", "BGA"};
	if (m_addComponentPinCount == 2) {
		m_addComponentPackage = std::max(0, std::min(m_addComponentPackage, 8));
		ImGui::Combo("Package", &m_addComponentPackage, smallPackages, 9);
	} else if (m_addComponentPinCount == 3) {
		m_addComponentPackage = std::max(0, std::min(m_addComponentPackage, 1));
		ImGui::Combo("Package", &m_addComponentPackage, threePackages, 2);
	} else if (m_addComponentPinCount == 4) {
		m_addComponentPackage = std::max(0, std::min(m_addComponentPackage, 3));
		ImGui::Combo("Package", &m_addComponentPackage, fourPackages, 4);
	} else if (m_addComponentPinCount == 5) {
		m_addComponentPackage = std::min(m_addComponentPackage, 3);
		ImGui::Combo("Package", &m_addComponentPackage, fivePackages, 4);
		m_addComponentStyle = (m_addComponentPackage >= 2) ? m_addComponentPackage - 1 : 0;
	}
	else
		ImGui::Combo("Package", &m_addComponentStyle, manyPackages, 3);

	if (m_addComponentPinCount == 2 && m_addComponentPackage > 0) {
		static const float dims[][2] = {{0,0}, {20,10}, {40,20}, {60,30}, {80,50}, {120,60}, {120,100}, {200,100}, {250,120}};
		m_addComponentW = dims[m_addComponentPackage][0];
		m_addComponentH = dims[m_addComponentPackage][1];
		m_addComponentPinAxis = 0;
		m_addComponentPinPitch = m_addComponentW;
	} else if (m_addComponentPinCount == 3 && m_addComponentPackage == 1) {
		m_addComponentW = 70.f; m_addComponentH = 60.f; m_addComponentPinAxis = 3;
	} else if (m_addComponentPinCount == 4 && m_addComponentPackage > 0) {
		m_addComponentW = (m_addComponentPackage == 1) ? 80.f : 100.f;
		m_addComponentH = (m_addComponentPackage == 1) ? 40.f : 60.f;
		m_addComponentPinAxis = 3;
	} else if (m_addComponentPinCount == 5 && m_addComponentPackage == 1) {
		m_addComponentW = 80.f; m_addComponentH = 70.f; m_addComponentPinAxis = 3;
	} else if (m_addComponentPinCount >= 5 && m_addComponentStyle == 1) {
		m_addComponentPinAxis = 3;
	} else if (m_addComponentPinCount >= 5 && m_addComponentStyle == 2) {
		m_addComponentPin1Buf[0] = 'A'; m_addComponentPin1Buf[1] = '1'; m_addComponentPin1Buf[2] = '\0';
		int rows = 1, cols = m_addComponentPinCount;
		for (int r = 1; r <= static_cast<int>(std::sqrt(static_cast<float>(m_addComponentPinCount))); ++r)
			if (m_addComponentPinCount % r == 0) { rows = r; cols = m_addComponentPinCount / r; }
		m_addBGARows = rows; m_addBGACols = cols;
		m_addComponentW = (cols - 1) * m_addBGAPitch + 2.f * m_addBGAPadding;
		m_addComponentH = (rows - 1) * m_addBGAPitch + 2.f * m_addBGAPadding;
	}

	if (m_addComponentPinCount >= 5 && m_addComponentStyle == 2) {
		ImGui::InputFloat("Ball pitch (mils)", &m_addBGAPitch, 1.f, 5.f, "%.1f");
		ImGui::InputFloat("Ball diameter (mils)", &m_addBGABallD, 0.5f, 2.f, "%.1f");
		ImGui::InputFloat("Body margin (mils)", &m_addBGAPadding, 1.f, 5.f, "%.1f");
		m_addBGAPitch = std::max(1.f, m_addBGAPitch);
		m_addBGABallD = std::max(1.f, m_addBGABallD);
		m_addBGAPadding = std::max(0.f, m_addBGAPadding);
		m_addComponentW = (m_addBGACols - 1) * m_addBGAPitch + 2.f * m_addBGAPadding;
		m_addComponentH = (m_addBGARows - 1) * m_addBGAPitch + 2.f * m_addBGAPadding;
		const char *corners[] = {"Top left", "Top right", "Bottom right", "Bottom left"};
		ImGui::Combo("Ball A1 corner", &m_addComponentPin1Corner, corners, 4);
		ImGui::TextUnformatted("Ball A1 is marked in the selected corner.");
	} else {
		if (m_addComponentPinCount != 2) {
			const char *layouts[] = {"Horizontal", "Vertical", "Two rows", "Perimeter (QFN)"};
			ImGui::Combo("Layout", &m_addComponentPinAxis, layouts, 4);
			ImGui::InputFloat("Pin pitch (mils)", &m_addComponentPinPitch, 1.f, 10.f, "%.1f");
			m_addComponentPinPitch = std::max(1.f, m_addComponentPinPitch);
		}
		const char *corners[] = {"Top left", "Top right", "Bottom right", "Bottom left"};
		ImGui::Combo("Pin 1 corner", &m_addComponentPin1Corner, corners, 4);
		ImGui::InputText("Pin 1 label", m_addComponentPin1Buf, sizeof(m_addComponentPin1Buf));
		ImGui::InputFloat("Body width (mils)", &m_addComponentW, 1.f, 10.f, "%.1f");
		ImGui::InputFloat("Body height (mils)", &m_addComponentH, 1.f, 10.f, "%.1f");
		m_addComponentW = std::max(1.f, m_addComponentW);
		m_addComponentH = std::max(1.f, m_addComponentH);
	}

	// Schematic preview, scaled to the available preview rectangle.
	ImGui::Separator();
	ImGui::TextUnformatted("Preview");
	ImGui::BeginChild("##newcomponentpreview", ImVec2(260.f, 150.f), true);
	ImDrawList *draw = ImGui::GetWindowDrawList();
	ImVec2 p0 = ImGui::GetWindowPos();
	ImVec2 avail = ImGui::GetContentRegionAvail();
	float scale = std::min((avail.x - 36.f) / std::max(1.f, m_addComponentW), (avail.y - 30.f) / std::max(1.f, m_addComponentH));
	if (m_addComponentPinCount >= 5 && m_addComponentStyle == 2) scale = std::min(scale, 5.f);
	float hw = m_addComponentW * scale * 0.5f, hh = m_addComponentH * scale * 0.5f;
	ImVec2 center(p0.x + ImGui::GetStyle().WindowPadding.x + avail.x * 0.5f,
	              p0.y + ImGui::GetStyle().WindowPadding.y + avail.y * 0.5f);
	draw->AddRect(ImVec2(center.x-hw, center.y-hh), ImVec2(center.x+hw, center.y+hh), IM_COL32(220,220,220,255));
	if (m_addComponentPinCount >= 5 && m_addComponentStyle == 2) {
		int pin1Row = m_addComponentPin1Corner >= 2 ? m_addBGARows - 1 : 0;
		int pin1Col = (m_addComponentPin1Corner == 1 || m_addComponentPin1Corner == 2) ? m_addBGACols - 1 : 0;
		for (int r = 0; r < m_addBGARows; ++r) for (int c = 0; c < m_addBGACols; ++c) {
			float x = center.x + (c - (m_addBGACols-1)*0.5f) * std::min(m_addBGAPitch*scale, 8.f);
			float y = center.y + (r - (m_addBGARows-1)*0.5f) * std::min(m_addBGAPitch*scale, 8.f);
			draw->AddCircleFilled(ImVec2(x,y), 2.5f,
			                      (r == pin1Row && c == pin1Col) ? IM_COL32(255,100,90,255) : IM_COL32(220,180,80,255));
			if (r == pin1Row && c == pin1Col)
				draw->AddText(ImVec2(x + 4.f, y + 3.f), IM_COL32(255,180,160,255), "A1");
		}
	} else {
		for (int i = 0; i < m_addComponentPinCount; ++i) {
			float x = center.x, y = center.y;
			int firstIndex = 0;
			if (m_addComponentPinAxis == 0 && (m_addComponentPin1Corner == 1 || m_addComponentPin1Corner == 2))
				firstIndex = m_addComponentPinCount - 1;
			if (m_addComponentPinAxis == 1 && m_addComponentPin1Corner >= 2)
				firstIndex = m_addComponentPinCount - 1;
			if (m_addComponentPinAxis == 3) {
				float perimeter = 2.f * (m_addComponentW + m_addComponentH);
				float cornerDistance[] = {0.f, m_addComponentW, m_addComponentW + m_addComponentH,
				                          2.f * m_addComponentW + m_addComponentH};
				float d = cornerDistance[m_addComponentPin1Corner] + perimeter * i / m_addComponentPinCount;
				d = std::fmod(d, perimeter);
				if (d < m_addComponentW) { x = center.x-hw+d*scale; y = center.y-hh; }
				else if ((d -= m_addComponentW) < m_addComponentH) { x = center.x+hw; y = center.y-hh+d*scale; }
				else if ((d -= m_addComponentH) < m_addComponentW) { x = center.x+hw-d*scale; y = center.y+hh; }
				else { d -= m_addComponentW; x = center.x-hw; y = center.y+hh-d*scale; }
			} else if (m_addComponentPinAxis == 2) {
				int rowCount = (m_addComponentPinCount + 1) / 2;
				int row = i / rowCount, col = i % rowCount;
				x = center.x + (col - (rowCount-1)*0.5f) * 8.f;
				y = center.y + (row == 0 ? -hh : hh);
			} else {
				float n = std::max(1, m_addComponentPinCount - 1);
				if (m_addComponentPinAxis == 1) y += (i - n*0.5f) * 8.f;
				else x += (i - n*0.5f) * 8.f;
			}
			draw->AddCircleFilled(ImVec2(x,y), 4.f, i == firstIndex ? IM_COL32(255,100,90,255) : IM_COL32(120,190,240,255));
			if (i == firstIndex) draw->AddText(ImVec2(x + 5.f, y + 3.f), IM_COL32(255,180,160,255), m_addComponentPin1Buf);
		}
	}
	ImGui::EndChild();

	bool nameEmpty = m_addComponentNameBuf[0] == '\0';
	if (ImGui::Button("Cancel")) { m_showAddComponentDialog = false; ImGui::CloseCurrentPopup(); }
	ImGui::SameLine();
	if (nameEmpty) ImGui::BeginDisabled();
	if (ImGui::Button("Place on board")) {
		if (m_addComponentPinCount >= 5 && m_addComponentStyle == 2) m_addBGAMode = true;
		else m_addComponentMode = true;
		m_showAddComponentDialog = false;
		ImGui::CloseCurrentPopup();
	}
	if (nameEmpty) ImGui::EndDisabled();
	ImGui::EndPopup();
}

void BoardView::RevisionDialog() {
	if (!m_showRevisionDialog) return;
	ImGui::OpenPopup("Board Revisions");
	if (ImGui::BeginPopupModal("Board Revisions", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextWrapped("Create named revisions to track component values, population, and revision-only parts.");
		ImGui::SetNextItemWidth(220.f);
		ImGui::InputText("##revision_name", m_revisionNameBuf, sizeof(m_revisionNameBuf));
		ImGui::SameLine();
		if (ImGui::Button("Add")) {
			std::string revision = m_revisionNameBuf;
			if (!revision.empty() && m_boardState.AddRevision(revision)) {
				m_boardState.SetActiveRevision(revision);
				m_revisionSelected = revision;
				m_revisionNameBuf[0] = '\0';
				m_needsRedraw = true;
			}
		}
		if (ImGui::BeginListBox("##revision_list", ImVec2(300.f, 150.f))) {
			for (const auto &revision : m_boardState.revisions) {
				if (ImGui::Selectable(revision.c_str(), m_revisionSelected == revision))
					m_revisionSelected = revision;
			}
			ImGui::EndListBox();
		}
		if (ImGui::Button("Delete selected") && !m_revisionSelected.empty() && m_boardState.RemoveRevision(m_revisionSelected)) {
			const std::string revision = m_revisionSelected;
			for (auto &comp : m_board->Components()) if (comp->revision == revision) comp->revision.clear();
			if (m_addComponentRevision == revision) m_addComponentRevision.clear();
			if (m_contextRevision == revision) m_contextRevision.clear();
			m_revisionSelected.clear();
			m_needsRedraw = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("Close")) {
			m_showRevisionDialog = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}
