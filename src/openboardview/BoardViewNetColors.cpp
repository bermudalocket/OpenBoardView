#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "NetColor.h"
#include "GUI/DPI.h"
#include "imgui/imgui.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct BoardView::NetColorDialogState {
	enum class Mode {
		None = 0,
		SolidColor,
		AutoGradient,
	};

	Mode mode = Mode::None;
	bool openRequested = false;

	// Solid color modal state
	std::vector<std::string> targets;
	std::string title;
	float rgba[4] = {0.92f, 0.23f, 0.23f, kDefaultNetColorAlpha / 255.0f};

	// Auto-color gradient modal state
	std::shared_ptr<Component> componentScope;
	bool excludeGroundAndNC = true;
	bool powerNetsOnly = false;
	NetGradientOrder order = NetGradientOrder::SelectionOrder;
	NetGradientConfig gradient{};
};

namespace {

bool IsUnconnectedOrNC(const Net &net) {
	if (net.original_name == "UNCONNECTED") return true;
	if (net.original_name.rfind("UNCONNECTED", 0) == 0) return true;
	if (net.name.rfind("UNCONNECTED", 0) == 0) return true;
	if (SDL_strcasecmp(net.name.c_str(), "NC") == 0) return true;
	if (SDL_strcasecmp(net.original_name.c_str(), "NC") == 0) return true;
	return false;
}

std::shared_ptr<Net> FindNetByOriginal(Board *board, const std::string &original) {
	if (!board || original.empty()) return nullptr;
	for (const auto &net : board->Nets()) {
		if (net && net->original_name == original) return net;
	}
	return nullptr;
}

} // namespace

bool BoardView::IsNetSelected(const std::string &netOriginal) const {
	return std::find(m_selectedNets.begin(), m_selectedNets.end(), netOriginal) != m_selectedNets.end();
}

void BoardView::ClearSelectedNets() {
	m_selectedNets.clear();
}

void BoardView::SyncSelectedNetHighlights(bool clearParts) {
	if (clearParts && m_board) {
		for (auto &part : m_board->Components()) part->visualmode = part->CVMNormal;
		m_partHighlighted.clear();
	}
	m_pinHighlighted.clear();
	if (!m_board || m_selectedNets.empty()) {
		m_needsRedraw = true;
		return;
	}

	std::unordered_set<std::string> selectedSet(m_selectedNets.begin(), m_selectedNets.end());
	for (const auto &net : m_board->Nets()) {
		if (!net || !selectedSet.count(net->original_name)) continue;
		for (const auto &pin : net->pins) {
			if (pin) m_pinHighlighted.push_back(pin);
		}
	}
	m_needsRedraw = true;
}

void BoardView::SetSelectedNets(const std::vector<std::string> &netOriginals, bool focusLast) {
	m_pinSelected.reset();
	m_selectedNets.clear();
	std::unordered_set<std::string> seen;
	for (const auto &orig : netOriginals) {
		if (!orig.empty() && seen.insert(orig).second) m_selectedNets.push_back(orig);
	}
	SyncSelectedNetHighlights(true);

	if (focusLast && !m_selectedNets.empty() && m_board) {
		const auto net = FindNetByOriginal(m_board.get(), m_selectedNets.back());
		if (net) {
			std::shared_ptr<Pin> target;
			for (const auto &pin : net->pins) {
				if (!pin || !std::isfinite(pin->position.x) || !std::isfinite(pin->position.y)) continue;
				const auto part = pin->GetComponent();
				if (!part || !ComponentIsPresentInActiveRevision(part.get())) continue;
				if (pin->board_side == m_current_side || pin->board_side == kBoardSideBoth) {
					target = pin;
					break;
				}
				if (!target) target = pin;
			}
			if (target) {
				if (!BoardElementIsVisible(target)) FlipBoard(1);
				if (config.infoPanelCenterZoomNets) {
					const float testPadRadius = DefaultTestPadOutlineSize(*target->GetComponent()) * 0.5f;
					float radius = testPadRadius > 0.f ? testPadRadius : target->diameter;
					if (radius <= 0.f) radius = m_pinDiameter * 0.5f;
					m_scale = std::max(m_scale, DPIF(18.f) / radius);
				}
				SetTarget(target->position.x, target->position.y);
			}
		}
	}
	m_needsRedraw = true;
}

void BoardView::ToggleSelectedNet(const std::string &netOriginal, bool focusIfAdded) {
	if (netOriginal.empty()) return;
	auto it = std::find(m_selectedNets.begin(), m_selectedNets.end(), netOriginal);
	bool added = false;
	if (it != m_selectedNets.end()) {
		m_selectedNets.erase(it);
	} else {
		m_selectedNets.push_back(netOriginal);
		added = true;
	}
	if (m_selectedNets.size() != 1) m_pinSelected.reset();
	SyncSelectedNetHighlights(false);

	if (added && focusIfAdded && m_board) {
		const auto net = FindNetByOriginal(m_board.get(), netOriginal);
		if (net) {
			for (const auto &pin : net->pins) {
				if (!pin || !std::isfinite(pin->position.x) || !std::isfinite(pin->position.y)) continue;
				const auto part = pin->GetComponent();
				if (!part || !ComponentIsPresentInActiveRevision(part.get())) continue;
				if (pin->board_side == m_current_side || pin->board_side == kBoardSideBoth) {
					SetTarget(pin->position.x, pin->position.y);
					break;
				}
			}
		}
	}
	m_needsRedraw = true;
}

bool BoardView::SetNetColorWithUndo(const std::string &original, uint32_t color, const std::string &displayName) {
	if (original.empty()) return false;
	const std::string label = (color == 0u ? "Clear net color: " : "Set net color: ") +
	                          (displayName.empty() ? original : displayName);
	return SetNetColorsWithUndo({{original, color}}, label);
}

bool BoardView::SetNetColorsWithUndo(const std::vector<std::pair<std::string, uint32_t>> &changes,
                                     const std::string &label) {
	if (changes.empty()) return true;
	// Deduplicate keeping last requested color for each net, and skip no-ops.
	std::vector<std::string> order;
	std::unordered_map<std::string, uint32_t> desired;
	for (const auto &entry : changes) {
		if (entry.first.empty()) continue;
		if (!desired.count(entry.first)) order.push_back(entry.first);
		desired[entry.first] = entry.second;
	}

	std::vector<std::pair<std::string, uint32_t>> redoBatch;
	std::vector<std::pair<std::string, uint32_t>> undoBatch;
	redoBatch.reserve(order.size());
	undoBatch.reserve(order.size());
	for (const auto &orig : order) {
		const auto prevIt = m_boardState.netColors.find(orig);
		const uint32_t prevCol = prevIt == m_boardState.netColors.end() ? 0u : prevIt->second;
		const uint32_t nextCol = desired[orig];
		if (prevCol == nextCol) continue;
		undoBatch.emplace_back(orig, prevCol);
		redoBatch.emplace_back(orig, nextCol);
	}
	if (redoBatch.empty()) return true;

	auto apply = [this](const std::vector<std::pair<std::string, uint32_t>> &batch) -> bool {
		if (!m_boardState.SetNetColorsBatch(batch)) return false;
		m_needsRedraw = true;
		return true;
	};
	if (!apply(redoBatch)) {
		m_undoRedoError = "Could not save net color changes.";
		return false;
	}
	m_undoRedoError.clear();
	PushCheckedUndo(label,
	    [apply, undoBatch]() { return apply(undoBatch); },
	    [apply, redoBatch]() { return apply(redoBatch); });
	return true;
}

bool BoardView::ClearNetColorsWithUndo(const std::vector<std::string> &netOriginals) {
	if (netOriginals.empty()) return true;
	std::vector<std::pair<std::string, uint32_t>> batch;
	batch.reserve(netOriginals.size());
	for (const auto &orig : netOriginals) {
		if (m_boardState.netColors.count(orig)) batch.emplace_back(orig, 0u);
	}
	if (batch.empty()) return true;
	const std::string label = batch.size() == 1
	    ? ("Clear net color: " + batch.front().first)
	    : ("Clear net colors (" + std::to_string(batch.size()) + " nets)");
	return SetNetColorsWithUndo(batch, label);
}

void BoardView::OpenNetColorDialog(const std::vector<std::string> &netOriginals, const std::string &title) {
	if (netOriginals.empty()) return;
	if (!m_netColorDialog) m_netColorDialog = std::make_shared<NetColorDialogState>();
	auto &st = *m_netColorDialog;
	st.mode = NetColorDialogState::Mode::SolidColor;
	st.targets.clear();
	std::unordered_set<std::string> seen;
	for (const auto &orig : netOriginals) {
		if (!orig.empty() && seen.insert(orig).second) st.targets.push_back(orig);
	}
	if (st.targets.empty()) return;

	st.title = title;
	if (st.title.empty()) {
		if (st.targets.size() == 1) {
			const auto net = FindNetByOriginal(m_board.get(), st.targets.front());
			st.title = net ? net->name : st.targets.front();
		} else {
			st.title = std::to_string(st.targets.size()) + " selected nets";
		}
	}

	uint32_t initial = GetNetQuickPalette().front();
	for (const auto &orig : st.targets) {
		auto it = m_boardState.netColors.find(orig);
		if (it != m_boardState.netColors.end() && it->second != 0u) {
			initial = it->second;
			break;
		}
	}
	UnpackABGRFloat(initial, st.rgba[0], st.rgba[1], st.rgba[2], st.rgba[3]);
	st.openRequested = true;
}

void BoardView::OpenAutoColorNetsDialog(const std::vector<std::string> &netOriginals,
                                        const std::shared_ptr<Component> &componentScope) {
	if (!m_netColorDialog) m_netColorDialog = std::make_shared<NetColorDialogState>();
	auto &st = *m_netColorDialog;
	st.mode = NetColorDialogState::Mode::AutoGradient;
	st.componentScope = componentScope;
	st.targets.clear();
	std::unordered_set<std::string> seen;
	for (const auto &orig : netOriginals) {
		if (!orig.empty() && seen.insert(orig).second) st.targets.push_back(orig);
	}
	if (st.targets.empty() && componentScope) {
		st.excludeGroundAndNC = true;
		st.powerNetsOnly = false;
		st.order = NetGradientOrder::SpatialTopDown;
	} else {
		st.excludeGroundAndNC = false;
		st.powerNetsOnly = false;
		st.order = NetGradientOrder::SelectionOrder;
	}
	st.openRequested = true;
}

void BoardView::ResetNetColorDialog() {
	m_netColorDialog.reset();
}

void BoardView::NetColorDialog() {
	if (!m_netColorDialog || m_netColorDialog->mode == NetColorDialogState::Mode::None) return;
	auto &st = *m_netColorDialog;

	if (st.mode == NetColorDialogState::Mode::SolidColor) {
		if (st.openRequested) {
			ImGui::OpenPopup("Set Net Color##netcolordlg");
			st.openRequested = false;
		}
		bool open = true;
		if (ImGui::BeginPopupModal("Set Net Color##netcolordlg", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::Text("Target: %s", st.title.c_str());
			ImGui::Spacing();

			ImGui::TextDisabled("Quick palette:");
			const auto &palette = GetNetQuickPalette();
			for (size_t i = 0; i < palette.size(); ++i) {
				if (i > 0 && (i % 6) != 0) ImGui::SameLine();
				ImGui::PushID(static_cast<int>(i));
				ImVec4 swatch = ImGui::ColorConvertU32ToFloat4(RingColorForNetColor(palette[i]));
				if (ImGui::ColorButton("##quick_swatch", swatch, ImGuiColorEditFlags_NoAlpha, ImVec2(DPIF(26), DPIF(20)))) {
					float r, g, b, a;
					UnpackABGRFloat(palette[i], r, g, b, a);
					st.rgba[0] = r;
					st.rgba[1] = g;
					st.rgba[2] = b;
				}
				ImGui::PopID();
			}
			ImGui::Spacing();

			ImGui::SetNextItemWidth(DPIF(260));
			ImGui::ColorPicker4("##net_color_picker", st.rgba,
			                    ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf |
			                    ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_DisplayHex);
			ImGui::Spacing();

			bool anyColored = false;
			for (const auto &orig : st.targets) {
				if (m_boardState.netColors.count(orig)) { anyColored = true; break; }
			}

			if (ImGui::Button("Apply")) {
				uint32_t col = PackABGRFloat(st.rgba[0], st.rgba[1], st.rgba[2], std::max(0.05f, st.rgba[3]));
				std::vector<std::pair<std::string, uint32_t>> batch;
				batch.reserve(st.targets.size());
				for (const auto &orig : st.targets) batch.emplace_back(orig, col);
				const std::string label = st.targets.size() == 1
				    ? ("Set net color: " + st.title)
				    : ("Set color for " + std::to_string(st.targets.size()) + " nets");
				if (SetNetColorsWithUndo(batch, label)) {
					st.mode = NetColorDialogState::Mode::None;
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::SameLine();
			ImGui::BeginDisabled(!anyColored);
			if (ImGui::Button("Clear Color")) {
				if (ClearNetColorsWithUndo(st.targets)) {
					st.mode = NetColorDialogState::Mode::None;
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (ImGui::Button("Cancel") || keybindings.isPressed("CloseDialog")) {
				st.mode = NetColorDialogState::Mode::None;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		if (!open) st.mode = NetColorDialogState::Mode::None;
		return;
	}

	if (st.mode == NetColorDialogState::Mode::AutoGradient) {
		if (st.openRequested) {
			ImGui::OpenPopup("Auto-Color Nets (Gradient)##netautocolordlg");
			st.openRequested = false;
		}
		bool open = true;
		if (ImGui::BeginPopupModal("Auto-Color Nets (Gradient)##netautocolordlg", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
			// Resolve candidate nets in selection order (either explicit targets or component pins)
			struct CandidateNet {
				std::string original;
				std::string display;
				bool isGround = false;
				bool isPower = false;
				bool isNC = false;
				float avgX = 0.0f;
				float avgY = 0.0f;
			};

			std::vector<CandidateNet> allCandidates;
			if (!st.targets.empty()) {
				for (const auto &orig : st.targets) {
					const auto net = FindNetByOriginal(m_board.get(), orig);
					if (!net) continue;
					CandidateNet cand;
					cand.original = net->original_name;
					cand.display  = net->name;
					cand.isGround = net->is_ground;
					cand.isPower  = net->is_power;
					cand.isNC     = IsUnconnectedOrNC(*net);
					double sumX = 0.0, sumY = 0.0;
					size_t count = 0;
					for (const auto &pin : net->pins) {
						if (!pin || !std::isfinite(pin->position.x) || !std::isfinite(pin->position.y)) continue;
						if (st.componentScope && pin->GetComponent() != st.componentScope) continue;
						sumX += pin->position.x;
						sumY += pin->position.y;
						++count;
					}
					if (count > 0) {
						cand.avgX = static_cast<float>(sumX / static_cast<double>(count));
						cand.avgY = static_cast<float>(sumY / static_cast<double>(count));
					}
					allCandidates.push_back(std::move(cand));
				}
			} else if (st.componentScope) {
				std::unordered_map<std::string, size_t> indexByOrig;
				std::vector<std::pair<double, double>> sums;
				std::vector<size_t> counts;
				for (const auto &pin : st.componentScope->pins) {
					if (!pin || !pin->net) continue;
					const Net *net = pin->net;
					auto it = indexByOrig.find(net->original_name);
					if (it == indexByOrig.end()) {
						const size_t idx = allCandidates.size();
						indexByOrig[net->original_name] = idx;
						CandidateNet cand;
						cand.original = net->original_name;
						cand.display  = net->name;
						cand.isGround = net->is_ground;
						cand.isPower  = net->is_power;
						cand.isNC     = IsUnconnectedOrNC(*net);
						allCandidates.push_back(std::move(cand));
						sums.emplace_back(0.0, 0.0);
						counts.push_back(0);
						it = indexByOrig.find(net->original_name);
					}
					if (std::isfinite(pin->position.x) && std::isfinite(pin->position.y)) {
						sums[it->second].first  += pin->position.x;
						sums[it->second].second += pin->position.y;
						counts[it->second]      += 1;
					}
				}
				for (size_t i = 0; i < allCandidates.size(); ++i) {
					if (counts[i] > 0) {
						allCandidates[i].avgX = static_cast<float>(sums[i].first / static_cast<double>(counts[i]));
						allCandidates[i].avgY = static_cast<float>(sums[i].second / static_cast<double>(counts[i]));
					}
				}
			}

			size_t powerCount = 0;
			for (const auto &c : allCandidates) {
				if (c.isPower && !c.isGround && !c.isNC) ++powerCount;
			}

			if (st.targets.empty() && st.componentScope) {
				ImGui::Text("Component: %s (%zu unique nets)", st.componentScope->name.c_str(), allCandidates.size());
			} else {
				ImGui::Text("Selected nets: %zu", allCandidates.size());
			}

			ImGui::Checkbox("Exclude GND & NC", &st.excludeGroundAndNC);
			ImGui::SameLine();
			char powerLbl[64];
			std::snprintf(powerLbl, sizeof(powerLbl), "Power nets only (%zu)", powerCount);
			ImGui::Checkbox(powerLbl, &st.powerNetsOnly);

			std::vector<CandidateNet> filtered;
			filtered.reserve(allCandidates.size());
			for (const auto &c : allCandidates) {
				if (st.excludeGroundAndNC && (c.isGround || c.isNC)) continue;
				if (st.powerNetsOnly && !c.isPower) continue;
				filtered.push_back(c);
			}

			if (st.order == NetGradientOrder::Alphabetical) {
				std::stable_sort(filtered.begin(), filtered.end(), [](const CandidateNet &a, const CandidateNet &b) {
					return a.display < b.display;
				});
			} else if (st.order == NetGradientOrder::SpatialTopDown) {
				std::stable_sort(filtered.begin(), filtered.end(), [this](const CandidateNet &a, const CandidateNet &b) {
					const ImVec2 sa = CoordToScreen(a.avgX, a.avgY);
					const ImVec2 sb = CoordToScreen(b.avgX, b.avgY);
					if (sa.y != sb.y) return sa.y < sb.y; // screen Y increases downward
					return sa.x < sb.x;
				});
			} else if (st.order == NetGradientOrder::SpatialLeftRight) {
				std::stable_sort(filtered.begin(), filtered.end(), [this](const CandidateNet &a, const CandidateNet &b) {
					const ImVec2 sa = CoordToScreen(a.avgX, a.avgY);
					const ImVec2 sb = CoordToScreen(b.avgX, b.avgY);
					if (sa.x != sb.x) return sa.x < sb.x;
					return sa.y < sb.y;
				});
			}

			ImGui::Spacing();
			const char *orderLabels[] = {"Selection / Pin Order", "Alphabetical (A-Z)", "Spatial: Top -> Bottom", "Spatial: Left -> Right"};
			int orderIdx = static_cast<int>(st.order);
			ImGui::SetNextItemWidth(DPIF(220));
			if (ImGui::Combo("Order##grad_order", &orderIdx, orderLabels, 4)) {
				st.order = static_cast<NetGradientOrder>(orderIdx);
			}
			ImGui::SameLine();
			ImGui::Checkbox("Reverse", &st.gradient.reverse);

			ImGui::Separator();
			ImGui::TextDisabled("Presets:");
			const auto &presets = GetNetGradientPresets();
			for (size_t i = 0; i < presets.size(); ++i) {
				if (i > 0 && (i % 3) != 0) ImGui::SameLine();
				if (ImGui::SmallButton(presets[i].name)) {
					st.gradient.mode       = presets[i].mode;
					st.gradient.startColor = presets[i].startColor;
					st.gradient.endColor   = presets[i].endColor;
				}
			}

			ImGui::Spacing();
			const char *modeLabels[] = {"Two-Color Gradient (HSV)", "Two-Color Gradient (RGB)", "Full Spectrum (Hue Sweep)"};
			int modeIdx = static_cast<int>(st.gradient.mode);
			ImGui::SetNextItemWidth(DPIF(240));
			if (ImGui::Combo("Gradient Mode##grad_mode", &modeIdx, modeLabels, 3)) {
				st.gradient.mode = static_cast<NetGradientMode>(modeIdx);
			}

			float startRGBA[4], endRGBA[4];
			UnpackABGRFloat(st.gradient.startColor, startRGBA[0], startRGBA[1], startRGBA[2], startRGBA[3]);
			UnpackABGRFloat(st.gradient.endColor, endRGBA[0], endRGBA[1], endRGBA[2], endRGBA[3]);

			const char *startLabel = st.gradient.mode == NetGradientMode::Spectrum ? "Start Hue / Sat / Val" : "Start Color";
			if (ImGui::ColorEdit3(startLabel, startRGBA, ImGuiColorEditFlags_NoInputs)) {
				st.gradient.startColor = PackABGRFloat(startRGBA[0], startRGBA[1], startRGBA[2], st.gradient.fillAlpha);
			}
			if (st.gradient.mode != NetGradientMode::Spectrum) {
				ImGui::SameLine();
				if (ImGui::ColorEdit3("End Color", endRGBA, ImGuiColorEditFlags_NoInputs)) {
					st.gradient.endColor = PackABGRFloat(endRGBA[0], endRGBA[1], endRGBA[2], st.gradient.fillAlpha);
				}
			}
			if (st.gradient.mode == NetGradientMode::TwoColorHSV) {
				ImGui::SameLine();
				ImGui::Checkbox("Long arc", &st.gradient.longHueArc);
			}

			float opacityPct = st.gradient.fillAlpha * 100.0f;
			ImGui::SetNextItemWidth(DPIF(200));
			if (ImGui::SliderFloat("Fill Opacity##grad_alpha", &opacityPct, 20.0f, 100.0f, "%.0f%%")) {
				st.gradient.fillAlpha = std::clamp(opacityPct / 100.0f, 0.2f, 1.0f);
			}

			const auto colors = GenerateNetColorGradient(filtered.size(), st.gradient);

			// Live horizontal gradient strip
			ImGui::Spacing();
			const float stripWidth = DPIF(360);
			const float stripHeight = DPIF(18);
			const ImVec2 stripPos = ImGui::GetCursorScreenPos();
			ImDrawList *dl = ImGui::GetWindowDrawList();
			if (!colors.empty()) {
				const float segW = stripWidth / static_cast<float>(colors.size());
				for (size_t i = 0; i < colors.size(); ++i) {
					const float x0 = stripPos.x + segW * static_cast<float>(i);
					const float x1 = stripPos.x + segW * static_cast<float>(i + 1);
					dl->AddRectFilled(ImVec2(x0, stripPos.y), ImVec2(x1, stripPos.y + stripHeight), RingColorForNetColor(colors[i]));
				}
				dl->AddRect(stripPos, ImVec2(stripPos.x + stripWidth, stripPos.y + stripHeight), IM_COL32(180, 180, 180, 180));
				ImGui::Dummy(ImVec2(stripWidth, stripHeight));
			} else {
				ImGui::TextDisabled("No nets match the current filter.");
			}

			// Preview list
			if (!filtered.empty()) {
				const float previewH = std::min(DPIF(170), static_cast<float>(filtered.size()) * ImGui::GetTextLineHeightWithSpacing() + DPIF(10));
				if (ImGui::BeginChild("##grad_preview", ImVec2(stripWidth, previewH), true)) {
					for (size_t i = 0; i < filtered.size(); ++i) {
						const ImVec4 sw = ImGui::ColorConvertU32ToFloat4(RingColorForNetColor(colors[i]));
						ImGui::PushID(static_cast<int>(i));
						ImGui::ColorButton("##sw", sw, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoAlpha, ImVec2(DPIF(14), DPIF(14)));
						ImGui::SameLine();
						ImGui::TextUnformatted(filtered[i].display.c_str());
						ImGui::PopID();
					}
				}
				ImGui::EndChild();
			}

			bool anyColored = false;
			std::vector<std::string> filteredOriginals;
			filteredOriginals.reserve(filtered.size());
			for (const auto &c : filtered) {
				filteredOriginals.push_back(c.original);
				if (m_boardState.netColors.count(c.original)) anyColored = true;
			}

			ImGui::Spacing();
			ImGui::BeginDisabled(filtered.empty());
			char applyLbl[64];
			std::snprintf(applyLbl, sizeof(applyLbl), "Apply Gradient (%zu)", filtered.size());
			if (ImGui::Button(applyLbl)) {
				std::vector<std::pair<std::string, uint32_t>> batch;
				batch.reserve(filtered.size());
				for (size_t i = 0; i < filtered.size(); ++i) {
					batch.emplace_back(filtered[i].original, colors[i]);
				}
				const std::string label = "Auto-color " + std::to_string(filtered.size()) +
				                          (filtered.size() == 1 ? " net" : " nets");
				if (SetNetColorsWithUndo(batch, label)) {
					st.mode = NetColorDialogState::Mode::None;
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!anyColored);
			if (ImGui::Button("Clear Colors")) {
				if (ClearNetColorsWithUndo(filteredOriginals)) {
					st.mode = NetColorDialogState::Mode::None;
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (ImGui::Button("Cancel") || keybindings.isPressed("CloseDialog")) {
				st.mode = NetColorDialogState::Mode::None;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		if (!open) st.mode = NetColorDialogState::Mode::None;
	}
}
