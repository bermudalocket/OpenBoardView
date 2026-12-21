#include "platform.h" // Should be kept first
#include "LengthInputs.h"
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "ComponentTypes.h"
#include "DuplicateNet.h"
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
#include <unordered_map>
#include <unordered_set>
#include <vector>

std::string BoardView::NormalizeMeasurement(const std::string &value, EComponentType type) {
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

void BoardView::OpenNetRename(const Net &net, const std::string &name) {
	m_renameType = "net";
	m_renameOriginal = net.original_name;
	snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", name.c_str());
	m_showRenameDialog = true;
	m_undoRedoError.clear();
}

void BoardView::RenameDialog() {
	if (ImGui::BeginPopupModal("Rename##rendiag", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		if (m_renameType == "net") {
			ImGui::Text("Rename Net");
		} else if (m_renameType == "pin") {
			ImGui::Text("Rename Pin (%s)", m_renamePinCompOriginal.c_str());
		} else {
			ImGui::Text("Set Ball Function (%s)", m_renamePinCompOriginal.c_str());
		}
		ImGui::Text("Original: %s", m_renameOriginal.c_str());
		ImGui::SetNextItemWidth(300);
		if (ImGui::IsWindowAppearing()) {
			bool already_renamed = (strcmp(m_renameBuf, m_renameOriginal.c_str()) != 0);
			if (m_renameType != "net" && !already_renamed) {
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
			if (renameType == "pin") DoRenamePin(pinComp, original, alias);
			else DoSetPinFunction(pinComp, original, alias);
		};
		const bool isNet = renameType == "net";
		std::string newAlias = m_renameBuf;
		if (isNet && newAlias.empty()) newAlias = original;
		const bool merge = isNet && NetRenameWouldMerge(original, newAlias);
		if (merge) ImGui::TextWrapped("This name is already in use. The two nets will be combined.");
		if (isNet && !m_undoRedoError.empty()) ImGui::TextWrapped("%s", m_undoRedoError.c_str());
		auto apply = [&](const std::string &alias) {
			if (isNet) {
				if (!RenameNetWithUndo(original, alias)) return;
			} else {
				const auto &values = renameType == "pin" ? m_boardState.pinRenames : m_boardState.pinFunctions;
				auto it = values.find(pinComp + ":" + original);
				const std::string oldAlias = it == values.end() ? "" : it->second;
				doRename(alias);
				PushUndo("Rename " + original + " to " + alias,
				    [doRename, oldAlias]() { doRename(oldAlias); },
				    [doRename, alias]() { doRename(alias); });
			}
			m_needsRedraw = true;
			ImGui::CloseCurrentPopup();
		};

		if (ImGui::Button(merge ? "Merge and rename" : "Apply") || (commit && !merge)) apply(newAlias);
		ImGui::SameLine();
		if (ImGui::Button("Revert to Original")) {
			if (isNet && NetRenameWouldMerge(original, original))
				snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", original.c_str());
			else apply(isNet ? original : "");
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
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
		auto applyVolt = [this, voltOriginal](bool present, NetVoltageEntry v) -> bool {
			const bool ok = !present
			    ? m_boardState.RemoveNetVoltage(voltOriginal)
			    : m_boardState.SetNetVoltage(voltOriginal, v.has_expected, v.expected, v.has_actual, v.actual);
			if (ok) m_needsRedraw = true;
			return ok;
		};
		auto parseFloat = [](const char *text, bool &present, float &out) -> bool {
			while (*text == ' ' || *text == '\t') ++text;
			if (*text == '\0') {
				present = false;
				out = 0.0f;
				return true;
			}
			char *end = nullptr;
			const float val = std::strtof(text, &end);
			if (end == text || !std::isfinite(val)) return false;
			while (*end == ' ' || *end == '\t') ++end;
			if (*end != '\0') return false;
			present = true;
			out = val;
			return true;
		};
		if (ImGui::Button("Apply")) {
			NetVoltageEntry newVolt;
			const bool validExpected = parseFloat(m_voltageExpectedBuf, newVolt.has_expected, newVolt.expected);
			const bool validActual   = parseFloat(m_voltageActualBuf, newVolt.has_actual, newVolt.actual);
			if (validExpected && validActual) {
				const bool newPresent = newVolt.has_expected || newVolt.has_actual;
				if (applyVolt(newPresent, newVolt)) {
					PushCheckedUndo("Set voltage: " + voltOriginal,
					    [applyVolt, hadVolt, oldVolt]() { return applyVolt(hadVolt, oldVolt); },
					    [applyVolt, newPresent, newVolt]() { return applyVolt(newPresent, newVolt); });
					ImGui::CloseCurrentPopup();
				}
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("Clear")) {
			if (applyVolt(false, {})) {
				PushCheckedUndo("Clear voltage: " + voltOriginal,
				    [applyVolt, hadVolt, oldVolt]() { return applyVolt(hadVolt, oldVolt); },
				    [applyVolt]() { return applyVolt(false, {}); });
				ImGui::CloseCurrentPopup();
			}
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
	const auto type = c->component_type;
	return type == kComponentTypeResistor || IsInductorType(type) || type == kComponentTypeFuse || IsFilterType(type);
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
			if (np->GetComponent() == shunt) continue;
			if (np->GetComponent()->is_dummy()) continue;
			if (ComponentIsEmpty(np->GetComponent()->original_name)) continue;
			bool seen = false;
			for (auto *v : visited) if (v == np->GetComponent().get()) { seen = true; break; }
			if (seen) continue;
			otherCount++;
			if (IsPassiveShunt(np->GetComponent())) nextShunt = np->GetComponent();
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
			if (SupportsComponentValue(peer->component_type) && !value.empty())
				s += ", \"value\": \"" + cxnJsonEscape(value) + "\"";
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
				if (np->GetComponent() == root) continue;
				if (np->GetComponent()->is_dummy()) continue;
				if (ComponentIsEmpty(np->GetComponent()->original_name)) continue;
				peers.push_back({np->GetComponent(), np->name});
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
						for (auto *v : visited) if (v == np->GetComponent().get()) { seen = true; break; }
						if (seen) continue;
						if (np->GetComponent()->is_dummy()) continue;
						if (nextColRows >= kMaxPerCol) continue;
						int newIdx = (int)nodes.size();
						nodes.push_back({np->GetComponent().get(), np->GetComponent()->name, d + 1, nextColRows++});
						visited.push_back(np->GetComponent().get());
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
			pin->board_side      = comp->board_side;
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
			pin->board_side     = comp->board_side;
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

struct BoardView::DuplicatePinsDialogState {
	struct NetEntry {
		std::string originalName;
		std::string displayName;
		EDuplicateNetKind kind = EDuplicateNetKind::Signal;
		bool defaultPreserve = false;
		bool preserve = false;
		int pinCount = 0;
	};

	std::weak_ptr<Component> source;
	std::string sourceDisplayName;
	std::vector<NetEntry> entries;
	std::unordered_set<std::string> existingNetNames;
	char prefix[128] = {};
	char suffix[128] = {};
	bool disconnectUnpreserved = false;
	bool openRequested = false;
};

void BoardView::SelectDuplicatedComponent(const std::shared_ptr<Component> &newComp) {
	if (!newComp || !m_board) return;
	for (auto &c : m_board->Components()) c->visualmode = Component::CVMNormal;
	m_partHighlighted.clear();
	m_pinHighlighted.clear();
	m_pinSelected = nullptr;
	m_selectedNets.clear();
	newComp->visualmode = Component::CVMSelected;
	m_partHighlighted.push_back(newComp);
	m_needsRedraw = true;
}

std::shared_ptr<Component> BoardView::DuplicateComponent(Component *src) {
	return DuplicateComponentWithOptions(src, {});
}

std::shared_ptr<Component> BoardView::DuplicateComponentWithOptions(Component *src, const DuplicatePinTransferOptions &options) {
	if (!src || !m_board) return nullptr;
	if (!src->outline_done) BuildComponentOutline(*src);
	if (!ComponentOutlineIsValid(*src)) {
		m_undoRedoError = "Cannot duplicate " + src->name + " because its footprint outline is invalid.";
		return nullptr;
	}

	const auto prefix = src->name.substr(0, src->name.find_first_of("0123456789"));
	const auto newName = NextComponentRefdes(prefix);

	ImVec2 aabbMin = src->outline[0], aabbMax = src->outline[0];
	for (size_t i = 1; i < src->outline.size(); ++i) {
		aabbMin.x = std::min(aabbMin.x, src->outline[i].x);
		aabbMin.y = std::min(aabbMin.y, src->outline[i].y);
		aabbMax.x = std::max(aabbMax.x, src->outline[i].x);
		aabbMax.y = std::max(aabbMax.y, src->outline[i].y);
	}
	const ImVec2 srcCenter((src->outline[0].x + src->outline[2].x) * 0.5f,
	                       (src->outline[0].y + src->outline[2].y) * 0.5f);
	const ImVec2 u(src->outline[1].x - src->outline[0].x, src->outline[1].y - src->outline[0].y);
	const ImVec2 v(src->outline[3].x - src->outline[0].x, src->outline[3].y - src->outline[0].y);
	const float lenU = std::hypot(u.x, u.y);
	const float lenV = std::hypot(v.x, v.y);
	const float aabbW = aabbMax.x - aabbMin.x;
	const float aabbH = aabbMax.y - aabbMin.y;

	constexpr float kDuplicateMargin = 20.f; // board units, clear of the source regardless of its rotation
	const float newCx = aabbMax.x + kDuplicateMargin + aabbW * 0.5f; // placed to the right of the source
	const float newCy = srcCenter.y;
	const float shiftX = newCx - srcCenter.x;

	const float angleDeg = std::atan2(u.y, u.x) * 180.f / static_cast<float>(M_PI);
	const float nearest90 = std::round(angleDeg / 90.f) * 90.f;
	const bool axisAligned = std::fabs(angleDeg - nearest90) <= 0.01f;
	const bool mirrored = (u.x * v.y - u.y * v.x) < 0.f;
	const float rotDeg = mirrored ? std::atan2(-u.y, -u.x) * 180.f / static_cast<float>(M_PI) : angleDeg;

	BoardState::UserComponent uc;
	uc.name = newName;
	uc.x = newCx; uc.y = newCy;
	uc.w = axisAligned ? aabbW : lenU;
	uc.h = axisAligned ? aabbH : lenV;
	uc.side = (src->board_side == kBoardSideBottom) ? 1 : 0;
	uc.revision = src->revision;
	std::vector<BoardState::UserComponentPin> pads;
	pads.reserve(src->pins.size());
	std::unordered_set<std::string> usedNumbers;
	usedNumbers.reserve(src->pins.size());
	BoardState::PinMetadataBatch pinMeta;

	for (size_t i = 0; i < src->pins.size(); ++i) {
		const auto &srcPin = src->pins[i];
		const std::string baseNumber = !srcPin->original_number.empty()
		    ? srcPin->original_number
		    : (!srcPin->number.empty() ? srcPin->number : std::to_string(i + 1));
		std::string padNumber = baseNumber;
		for (int suffixIdx = 2; !usedNumbers.insert(padNumber).second; ++suffixIdx) {
			padNumber = baseNumber + "_" + std::to_string(suffixIdx);
		}
		pads.push_back({newName, padNumber, srcPin->position.x + shiftX, srcPin->position.y, srcPin->diameter});

		if (options.copyPinMetadata) {
			const std::string &srcOwner = srcPin->original_component_name.empty()
			    ? src->original_name
			    : srcPin->original_component_name;
			const std::string srcKey = srcOwner + ":" + srcPin->original_number;
			const std::string newKey = newName + ":" + padNumber;

			std::string displayAlias;
			if (!srcPin->original_number.empty()) {
				const auto rit = m_boardState.pinRenames.find(srcKey);
				if (rit != m_boardState.pinRenames.end() && !rit->second.empty()) {
					displayAlias = rit->second;
				}
			}
			if (displayAlias.empty() && !srcPin->name.empty() && srcPin->name != padNumber) {
				displayAlias = srcPin->name;
			} else if (displayAlias.empty() && !srcPin->number.empty() && srcPin->number != padNumber) {
				displayAlias = srcPin->number;
			}
			if (!displayAlias.empty() && displayAlias != padNumber) {
				pinMeta.renames[newKey] = displayAlias;
			}

			if (!srcPin->original_number.empty()) {
				const auto fit = m_boardState.pinFunctions.find(srcKey);
				if (fit != m_boardState.pinFunctions.end() && !fit->second.empty()) {
					pinMeta.functions[newKey] = fit->second;
				}
			}

			if (srcPin->net && !srcPin->net->original_name.empty()) {
				const auto nit = options.netOverrides.find(srcPin->net->original_name);
				if (nit != options.netOverrides.end() && !nit->second.empty()) {
					pinMeta.nets[newKey] = nit->second;
				}
			}
		}
	}

	if (axisAligned) {
		if (!m_boardState.CreateUserComponent(uc, pads, src->component_type, true)) {
			m_undoRedoError = "Could not duplicate " + src->name + ". You can retry.";
			return nullptr;
		}
	} else {
		// Store pre-orientation pad coordinates before SetComponentOffset applies the same
		// rotation/mirror, so persisted user_component_pins land at the exact final `pads` positions.
		const float rad = rotDeg * static_cast<float>(M_PI) / 180.f;
		const float cosA = std::cos(rad), sinA = std::sin(rad);
		std::vector<BoardState::UserComponentPin> unrotatedPads = pads;
		for (auto &pad : unrotatedPads) {
			const float dxp = pad.x - newCx, dyp = pad.y - newCy;
			const float dx = dxp * cosA + dyp * sinA;
			const float dy = -dxp * sinA + dyp * cosA;
			pad.x = mirrored ? newCx - dx : newCx + dx;
			pad.y = newCy + dy;
		}
		if (!m_boardState.CreateUserComponent(uc, unrotatedPads, src->component_type, true)) {
			m_undoRedoError = "Could not duplicate " + src->name + ". You can retry.";
			return nullptr;
		}
		const BoardState::ComponentOffset dupOffset{0.f, 0.f, rotDeg, mirrored};
		if (!m_boardState.SetComponentOffset(newName, dupOffset, newCx, newCy)) {
			m_boardState.RemoveUserComponentWithPins(newName);
			m_undoRedoError = "Could not duplicate " + src->name + ". You can retry.";
			return nullptr;
		}
	}

	const bool hasPinMeta = !pinMeta.empty();
	if (hasPinMeta && !m_boardState.SetComponentPinMetadata(pinMeta)) {
		m_boardState.RemoveUserComponentWithPins(newName);
		m_undoRedoError = "Could not duplicate " + src->name + ". You can retry.";
		return nullptr;
	}

	auto newComp = MakeUserComponent(uc);
	newComp->component_type = src->component_type;
	for (const auto &pad : pads) {
		auto pin = MakeUserComponentPin(newComp, pad);
		if (hasPinMeta) {
			const std::string newKey = newName + ":" + pad.number;
			const auto rit = pinMeta.renames.find(newKey);
			if (rit != pinMeta.renames.end()) pin->SetDisplayNumber(rit->second);
			const auto nit = pinMeta.nets.find(newKey);
			if (nit != pinMeta.nets.end() && !nit->second.empty()) {
				auto net = FindOrCreateNetByOriginalName(nit->second);
				pin->net = net.get();
			}
		}
	}
	if (!axisAligned) OrientComponent(newComp, rotDeg, mirrored, false);
	InsertFootprint(newComp);
	if (!pinMeta.nets.empty()) RefreshNetSearch();

	const std::string undoLabel = options.copyPinMetadata ? ("Duplicate " + newName + " with pins") : ("Duplicate " + newName);
	PushCheckedUndo(undoLabel,
	    [this, newComp, pinMeta, hasPinMeta]() {
		    if (hasPinMeta && !m_boardState.ClearComponentPinMetadata(newComp->original_name)) return false;
		    if (!m_boardState.RemoveUserComponentWithPins(newComp->original_name)) {
			    if (hasPinMeta) m_boardState.SetComponentPinMetadata(pinMeta);
			    return false;
		    }
		    RemoveFootprint(newComp);
		    if (!pinMeta.nets.empty()) RefreshNetSearch();
		    return true;
	    },
	    [this, uc, pads, newComp, pinMeta, hasPinMeta]() {
		    if (ComponentNameInUse(uc.name)) return false;
		    auto body = uc;
		    const auto &revisions = m_boardState.revisions;
		    if (std::find(revisions.begin(), revisions.end(), body.revision) == revisions.end()) body.revision.clear();
		    if (!m_boardState.CreateUserComponent(body, pads, newComp->component_type)) return false;
		    if (hasPinMeta && !m_boardState.SetComponentPinMetadata(pinMeta)) {
			    m_boardState.RemoveUserComponentWithPins(uc.name);
			    return false;
		    }
		    newComp->revision = body.revision;
		    if (hasPinMeta) {
			    for (const auto &pin : newComp->pins) {
				    const std::string key = newComp->original_name + ":" + pin->original_number;
				    const auto rit = pinMeta.renames.find(key);
				    pin->SetDisplayNumber(rit == pinMeta.renames.end() ? "" : rit->second);
				    const auto nit = pinMeta.nets.find(key);
				    if (nit != pinMeta.nets.end() && !nit->second.empty()) {
					    auto net = FindOrCreateNetByOriginalName(nit->second);
					    pin->net = net.get();
				    } else {
					    pin->net = nullptr;
				    }
			    }
		    }
		    InsertFootprint(newComp);
		    if (!pinMeta.nets.empty()) RefreshNetSearch();
		    return true;
	    });
	return newComp;
}

void BoardView::StartDuplicateComponentWithPins(const std::shared_ptr<Component> &src) {
	if (!src || !m_board) return;
	if (!src->outline_done) BuildComponentOutline(*src);
	if (!ComponentOutlineIsValid(*src)) {
		m_undoRedoError = "Cannot duplicate " + src->name + " because its footprint outline is invalid.";
		return;
	}

	std::vector<DuplicatePinsDialogState::NetEntry> entries;
	std::unordered_map<std::string, size_t> indexByOriginal;
	for (const auto &pin : src->pins) {
		if (!pin || !pin->net) continue;
		const std::string &orig = pin->net->original_name;
		const std::string &disp = pin->net->name;
		const EDuplicateNetKind kind = ClassifyDuplicateNet(disp, orig);
		if (kind == EDuplicateNetKind::Unconnected) continue;
		auto it = indexByOriginal.find(orig);
		if (it != indexByOriginal.end()) {
			++entries[it->second].pinCount;
		} else {
			indexByOriginal[orig] = entries.size();
			DuplicatePinsDialogState::NetEntry entry;
			entry.originalName = orig;
			entry.displayName = disp.empty() ? orig : disp;
			entry.kind = kind;
			entry.defaultPreserve = (kind != EDuplicateNetKind::Signal);
			entry.preserve = entry.defaultPreserve;
			entry.pinCount = 1;
			entries.push_back(std::move(entry));
		}
	}

	const bool hasSignalNets = std::any_of(entries.begin(), entries.end(),
	    [](const DuplicatePinsDialogState::NetEntry &e) { return !e.defaultPreserve; });
	if (!hasSignalNets) {
		// All connected nets are smart-preserved (power/ground/NC) or component has no nets:
		// duplicate immediately without interrupting with a prefix/suffix prompt.
		DuplicatePinTransferOptions opts;
		opts.copyPinMetadata = true;
		for (const auto &entry : entries) {
			opts.netOverrides[entry.originalName] = entry.originalName;
		}
		auto newComp = DuplicateComponentWithOptions(src.get(), opts);
		if (newComp) SelectDuplicatedComponent(newComp);
		return;
	}

	// Put nets to transform first so the user immediately sees what prefix/suffix affects.
	std::stable_partition(entries.begin(), entries.end(),
	    [](const DuplicatePinsDialogState::NetEntry &e) { return !e.defaultPreserve; });

	auto st = std::make_shared<DuplicatePinsDialogState>();
	st->source = src;
	st->sourceDisplayName = src->name;
	st->entries = std::move(entries);
	st->existingNetNames.reserve(m_board->Nets().size());
	for (const auto &net : m_board->Nets()) {
		if (net && !net->name.empty()) st->existingNetNames.insert(net->name);
	}
	st->openRequested = true;
	m_duplicatePinsDialog = std::move(st);
}

void BoardView::ResetDuplicatePinsDialog() {
	m_duplicatePinsDialog.reset();
}

void BoardView::DuplicatePinsDialog() {
	if (!m_duplicatePinsDialog) return;
	auto &st = *m_duplicatePinsDialog;
	auto src = st.source.lock();
	if (!src || !m_board) {
		m_duplicatePinsDialog.reset();
		return;
	}

	if (st.openRequested) {
		ImGui::OpenPopup("Duplicate with Pins & Nets##duppinsdlg");
		st.openRequested = false;
	}

	bool open = true;
	if (ImGui::BeginPopupModal("Duplicate with Pins & Nets##duppinsdlg", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
		const auto refPrefix = src->name.substr(0, src->name.find_first_of("0123456789"));
		const auto nextName = NextComponentRefdes(refPrefix);
		ImGui::Text("Duplicate %s -> %s (preserving pin names & functions)", src->name.c_str(), nextName.c_str());
		ImGui::TextDisabled("Power, ground, and NC nets are preserved by default. Enter a prefix and/or suffix for the rest.");
		ImGui::Spacing();

		bool enterPressed = false;
		ImGui::BeginDisabled(st.disconnectUnpreserved);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("Prefix");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(DPIF(150));
		if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
		enterPressed |= ImGui::InputText("##duppins_prefix", st.prefix, sizeof(st.prefix), ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		ImGui::TextUnformatted("Suffix");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(DPIF(150));
		enterPressed |= ImGui::InputText("##duppins_suffix", st.suffix, sizeof(st.suffix), ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::EndDisabled();

		ImGui::Checkbox("Leave non-preserved nets unconnected", &st.disconnectUnpreserved);

		int preserveCount = 0;
		int transformCount = 0;
		for (const auto &entry : st.entries) {
			if (entry.preserve) ++preserveCount;
			else ++transformCount;
		}

		ImGui::Spacing();
		if (st.disconnectUnpreserved) {
			ImGui::Text("%d unconnected, %d preserved", transformCount, preserveCount);
		} else {
			ImGui::Text("%d to transform, %d preserved", transformCount, preserveCount);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Smart defaults")) {
			for (auto &entry : st.entries) entry.preserve = entry.defaultPreserve;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Preserve all")) {
			for (auto &entry : st.entries) entry.preserve = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Transform all")) {
			for (auto &entry : st.entries) entry.preserve = false;
		}

		const std::string prefixStr(st.prefix);
		const std::string suffixStr(st.suffix);

		const float rowH = ImGui::GetFrameHeightWithSpacing();
		const float tableH = std::min(DPIF(260), rowH * static_cast<float>(st.entries.size() + 1) + DPIF(8));
		if (ImGui::BeginTable("##duppins_nets", 3,
		                      ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg |
		                      ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit,
		                      ImVec2(DPIF(500), tableH))) {
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("Keep", ImGuiTableColumnFlags_WidthFixed, DPIF(44));
			ImGui::TableSetupColumn("Source Net", ImGuiTableColumnFlags_WidthStretch, 1.0f);
			ImGui::TableSetupColumn("Duplicated Net", ImGuiTableColumnFlags_WidthStretch, 1.15f);
			ImGui::TableHeadersRow();

			for (size_t i = 0; i < st.entries.size(); ++i) {
				auto &entry = st.entries[i];
				ImGui::TableNextRow();
				ImGui::PushID(static_cast<int>(i));

				ImGui::TableSetColumnIndex(0);
				ImGui::Checkbox("##preserve", &entry.preserve);

				ImGui::TableSetColumnIndex(1);
				ImGui::AlignTextToFramePadding();
				const char *badge = DuplicateNetKindBadge(entry.kind);
				if (entry.pinCount > 1) {
					ImGui::Text("%s (%d)", entry.displayName.c_str(), entry.pinCount);
				} else {
					ImGui::TextUnformatted(entry.displayName.c_str());
				}
				if (badge[0] != '\0') {
					ImGui::SameLine();
					ImGui::TextDisabled("[%s]", badge);
				}

				ImGui::TableSetColumnIndex(2);
				ImGui::AlignTextToFramePadding();
				if (entry.preserve) {
					ImGui::TextDisabled("%s (preserved)", entry.displayName.c_str());
				} else if (st.disconnectUnpreserved) {
					ImGui::TextDisabled("(unconnected)");
				} else if (prefixStr.empty() && suffixStr.empty()) {
					ImGui::TextDisabled("(enter prefix/suffix)");
				} else {
					const std::string transformed = TransformDuplicateNetName(entry.displayName, prefixStr, suffixStr);
					ImGui::TextUnformatted(transformed.c_str());
					if (st.existingNetNames.count(transformed)) {
						ImGui::SameLine();
						ImGui::TextDisabled("(existing)");
					}
				}

				ImGui::PopID();
			}
			ImGui::EndTable();
		}

		const bool needsAffix = !st.disconnectUnpreserved && transformCount > 0 && prefixStr.empty() && suffixStr.empty();
		if (needsAffix) {
			ImGui::TextDisabled("Enter a prefix or suffix, click Preserve all, or leave non-preserved nets unconnected.");
		}
		ImGui::Spacing();

		ImGui::BeginDisabled(needsAffix);
		const bool doConfirm = ImGui::Button("Duplicate") || (enterPressed && !needsAffix);
		ImGui::EndDisabled();
		ImGui::SameLine();
		const bool doCancel = ImGui::Button("Cancel") || keybindings.isPressed("CloseDialog");

		if (doConfirm) {
			DuplicatePinTransferOptions opts;
			opts.copyPinMetadata = true;
			for (const auto &entry : st.entries) {
				if (entry.preserve) {
					opts.netOverrides[entry.originalName] = entry.originalName;
				} else if (!st.disconnectUnpreserved) {
					const std::string transformed = TransformDuplicateNetName(entry.displayName, prefixStr, suffixStr);
					opts.netOverrides[entry.originalName] = NetOriginalNameForInput(transformed);
				}
			}
			auto newComp = DuplicateComponentWithOptions(src.get(), opts);
			if (newComp) SelectDuplicatedComponent(newComp);
			ImGui::CloseCurrentPopup();
			m_duplicatePinsDialog.reset();
		} else if (doCancel) {
			ImGui::CloseCurrentPopup();
			m_duplicatePinsDialog.reset();
		}

		ImGui::EndPopup();
	}
	if (!open) m_duplicatePinsDialog.reset();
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
				SetActiveBoardRevision(revision);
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
			ClearAddComponentRevision(revision);
			if (m_contextRevision == revision) m_contextRevision.clear();
			m_revisionSelected.clear();
			RefreshRevisionPinNets();
		}
		ImGui::SameLine();
		if (ImGui::Button("Close")) {
			m_showRevisionDialog = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

void BoardView::StickyNetDialog() {
	if (!m_showStickyNetDialog || !m_validBoard) return;
	if (ImGui::Begin("Set Net", &m_showStickyNetDialog, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted("Choose a net name, then click pins on the board.");
		if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
		ImGui::InputText("Net name", m_stickyNetDraft, sizeof(m_stickyNetDraft));
		const bool valid = m_stickyNetDraft[0] != '\0';
		auto start = [&]() {
			m_stickyNetOriginal = NetOriginalNameForInput(m_stickyNetDraft);
			m_stickySetNet = true;
			m_stickyTypeIdx = -1;
			m_stickyAlignPins = false;
			m_stickyDeletePin = false;
			m_stickyQuickResolve = false;
			m_stickyBoxSelecting = false;
			m_padConnectionStart.reset();
			m_showStickyNetDialog = false;
		};
		ImGui::BeginDisabled(!valid);
		if (ImGui::Button("Start setting pins")) start();
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) m_showStickyNetDialog = false;
	}
	ImGui::End();
}
