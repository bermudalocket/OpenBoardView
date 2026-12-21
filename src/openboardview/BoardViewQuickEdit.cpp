#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"
#include "ComponentTypes.h"
#include "GUI/DPI.h"
#include "QuickEditLayout.h"
#include "imgui/imgui.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <memory>
#include <string>

namespace {
std::string RefdesPrefix(const std::string &name) {
	return name.substr(0, name.find_first_of("0123456789"));
}

std::string WithRefdesPrefix(const std::string &name, const char *prefix) {
	return prefix + name.substr(RefdesPrefix(name).size());
}

const char *QuickValueUnit(EComponentType type) {
	switch (type) {
		case kComponentTypeResistor: return "Ω";
		case kComponentTypeCapacitor: return "F";
		case kComponentTypeInductor:
		case kComponentTypeRFInductor:
		case kComponentTypeFerriteBead: return "H";
		default: return nullptr;
	}
}
}

void BoardView::ResetComponentEditor(const Component &component) {
	m_quickEditName = component.name;
	m_quickEditValueRevision = m_boardState.activeRevision;
	m_quickEditValue = m_boardState.GetAssignedComponentMeasurement(component.original_name, m_quickEditValueRevision);
	m_quickEditValueSaveFailed = false;
	m_quickEditAlignPinsFailed = false;
	m_quickEditResizeFailed = false;
	m_quickEditICDetails = {component.ic_name, component.top_mark};
	m_quickEditICDetailsSaveFailed = false;
	m_quickEditProperties = {};
}

bool BoardView::ChangeQuickEditIdentity(const Component &component, const std::string &name,
    EComponentType type, const std::string *value) {
	const std::string original = component.original_name;
	const std::string previousName = component.name;
	const auto previousType = component.component_type;
	const std::string revision = m_quickEditValueRevision;
	const std::string previousValue = m_boardState.GetAssignedComponentMeasurement(original, revision);
	const std::string nextValue = value ? *value : previousValue;
	const bool rename = previousName != name;
	const bool reclassify = previousType != type;
	const bool setValue = previousValue != nextValue;
	if (!rename && !reclassify && !setValue) return true;
	if (!rename && !reclassify) return ChangeComponentValue(component, revision, nextValue);

	const auto savedType = m_boardState.componentTypes.find(original);
	const auto previousOverride = savedType == m_boardState.componentTypes.end() ? kComponentTypeCount : savedType->second;
	auto apply = [this, original, revision, rename, reclassify, setValue](
	                 const std::string &nextName, EComponentType nextType, EComponentType typeOverride,
	                 const std::string &measurement) {
		auto &parts = m_board->Components();
		auto target = std::find_if(parts.begin(), parts.end(), [&](const std::shared_ptr<Component> &part) {
			return part->original_name == original;
		});
		if (target == parts.end()) return false;
		const std::string alias = nextName == original ? "" : nextName;
		if (!m_boardState.SetComponentIdentity(original, alias, rename, typeOverride, reclassify,
		                                     revision, setValue ? &measurement : nullptr)) {
			m_undoRedoError = "Could not save component identity. You can retry.";
			return false;
		}
		if (rename) {
			(*target)->name = nextName;
			RefreshComponentSearch();
		}
		if (reclassify) {
			(*target)->component_type = nextType;
			++m_partListVersion;
			m_sizeBucketsDirty = true;
		}
		m_needsRedraw = true;
		return true;
	};
	if (!apply(name, type, type, nextValue)) return false;
	std::string label = rename ? "Rename " + previousName + " to " + name : "Classify " + name;
	if (setValue) label += " · " + nextValue;
	PushCheckedUndo(label,
	    [apply, previousName, previousType, previousOverride, previousValue]() {
		    return apply(previousName, previousType, previousOverride, previousValue);
	    },
	    [apply, name, type, nextValue]() { return apply(name, type, type, nextValue); });
	return true;
}

void BoardView::RenderQuickEditDetails(Component &component, ComponentEditorFocus focus) {
	const auto &original = component.original_name;
	if (!QuickEditLayout::BeginFieldTable("##qe_identity_tbl", 62.f)) return;

	QuickEditLayout::FieldRow("Refdes");
	ImGui::SetNextItemWidth(DPIF(125));
	if (focus == ComponentEditorFocus::Name) ImGui::SetKeyboardFocusHere();
	const bool rename = ImGui::InputText("##refdes", &m_quickEditName,
	    ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
	ImGui::SameLine();
	if (ImGui::SmallButton("Apply##refdes") || rename) {
		const std::string name = m_quickEditName.empty() ? original : m_quickEditName;
		const auto prefix = RefdesPrefix(name);
		auto type = component.component_type;
		if (!prefix.empty() && prefix != RefdesPrefix(component.name)) type = ClassifyByRefdes(prefix);
		if (ChangeQuickEditIdentity(component, name, type)) ImGui::CloseCurrentPopup();
	}
	if (component.name != original) {
		QuickEditLayout::SameLineIfFits("Revert");
		if (ImGui::SmallButton("Revert") && ChangeQuickEditIdentity(component, original, component.component_type))
			ImGui::CloseCurrentPopup();
		ImGui::SetItemTooltip("Revert to original: %s", original.c_str());
	}

	QuickEditLayout::FieldRow("Prefix");
	const char *prefixes[] = {"R", "C", "L", "D", "U", "Q", "J", "F", "Y", "TP", "FL", "FB"};
	bool placed = false;
	for (const char *prefix : prefixes) {
		if (placed) QuickEditLayout::SameLineIfFits(prefix);
		placed = true;
		if (ImGui::SmallButton(prefix) &&
		    ChangeQuickEditIdentity(component, WithRefdesPrefix(component.name, prefix), ClassifyByRefdes(prefix)))
			ImGui::CloseCurrentPopup();
		ImGui::SetItemTooltip("Change REFDES prefix to %s and set component type", prefix);
	}
	QuickEditLayout::SameLineIfFits("D↔");
	if (ImGui::SmallButton("D↔")) {
		const std::string value = "diode";
		m_quickEditValueSaveFailed = !ChangeQuickEditIdentity(component, WithRefdesPrefix(component.name, "D"),
		    kComponentTypeDiode, &value);
		if (!m_quickEditValueSaveFailed) ImGui::CloseCurrentPopup();
	}
	ImGui::SetItemTooltip("Set type to diode with the second pin as anode");

	const auto prefix = RefdesPrefix(component.name);
	if (!prefix.empty() && (prefix[0] == 'D' || prefix[0] == 'd')) {
		QuickEditLayout::FieldRow("Diode");
		const EComponentType types[] = {kComponentTypeDiode, kComponentTypeSchottkyDiode, kComponentTypeZenerDiode,
		    kComponentTypeTVSDiode, kComponentTypePhotodiode, kComponentTypeVaractorDiode, kComponentTypePINDiode,
		    kComponentTypeLED};
		bool first = true;
		for (auto type : types) {
			const char *label = DiodeTypeLabel(type);
			if (!first) QuickEditLayout::SameLineIfFits(label);
			first = false;
			const bool selected = component.component_type == type;
			if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
			const bool clicked = ImGui::SmallButton(label);
			if (selected) ImGui::PopStyleColor();
			if (clicked && ChangeQuickEditIdentity(component, component.name, type)) ImGui::CloseCurrentPopup();
		}
	}
	if (!prefix.empty() && (prefix[0] == 'L' || prefix[0] == 'l')) {
		QuickEditLayout::FieldRow("Subtype");
		if (ImGui::SmallButton("RF inductor") && ChangeQuickEditIdentity(component, component.name, kComponentTypeRFInductor))
			ImGui::CloseCurrentPopup();
	}

	if (SupportsComponentValue(component.component_type)) {
		RenderQuickEditValue(component, focus == ComponentEditorFocus::Value);
	} else if (IsDiodeType(component.component_type) && component.pins.size() == 2) {
		QuickEditLayout::FieldRow("Anode");
		const auto &revision = m_boardState.activeRevision;
		const auto &assigned = m_boardState.GetAssignedComponentMeasurement(original, revision);
		const int anode = DiodeAnodeIndex(component.component_type, m_boardState.GetComponentMeasurement(original));
		ImGui::SetNextItemWidth(DPIF(120));
		if (ImGui::BeginCombo("##anode_pin", component.pins[anode]->number.c_str())) {
			if (!revision.empty() && ImGui::Selectable("Use board default", assigned.empty()))
				m_quickEditValueSaveFailed = !ChangeComponentValue(component, revision, "");
			for (int i = 0; i < 2; ++i) {
				ImGui::PushID(i);
				if (ImGui::Selectable(component.pins[i]->number.c_str(), i == anode && (revision.empty() || !assigned.empty()))) {
					// A named revision needs an explicit first-pin override if the board default is reversed.
					const char *firstPin = revision.empty() ? "" : "forward";
					m_quickEditValueSaveFailed = !ChangeComponentValue(component, revision, i == 1 ? "diode" : firstPin);
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		if (m_quickEditValueSaveFailed) ImGui::TextUnformatted("Could not save diode polarity.");
	}

	if (component.component_type == kComponentTypeIC || !component.ic_name.empty() || !component.top_mark.empty()) {
		QuickEditLayout::FieldRow("IC ID");
		ImGui::SetNextItemWidth(DPIF(112));
		bool apply = ImGui::InputTextWithHint("##ic_name", "Name", &m_quickEditICDetails.name, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(DPIF(90));
		apply |= ImGui::InputTextWithHint("##ic_mark", "Top mark", &m_quickEditICDetails.topMark, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		apply |= ImGui::SmallButton("Apply##icid");
		QuickEditLayout::SameLineIfFits("Clear##icid");
		const bool clear = ImGui::SmallButton("Clear##icid");
		if (apply || clear) {
			const auto details = clear ? BoardState::ICDetails{} : m_quickEditICDetails;
			m_quickEditICDetailsSaveFailed = !ChangeComponentICDetails(original, details);
			if (!m_quickEditICDetailsSaveFailed) ImGui::CloseCurrentPopup();
		}
		if (m_quickEditICDetailsSaveFailed) ImGui::TextUnformatted("Could not save component identification.");
	}

	if (RenderComponentProperties(component, m_quickEditProperties, false)) ImGui::CloseCurrentPopup();
	ImGui::EndTable();
}

void BoardView::RenderQuickEditValue(Component &component, bool focus) {
	const auto &original = component.original_name;
	auto &revision = m_quickEditValueRevision;
	auto &draft = m_quickEditValue;
	if (!m_boardState.revisions.empty()) {
		QuickEditLayout::FieldRow("Scope");
		ImGui::SetNextItemWidth(DPIF(170));
		if (ImGui::BeginCombo("##value_for", revision.empty() ? "Board default" : revision.c_str())) {
			auto selectScope = [&](const char *label, const std::string &scope) {
				ImGui::PushID(scope.c_str());
				if (ImGui::Selectable(label, revision == scope) && revision != scope) {
					revision = scope;
					draft = m_boardState.GetAssignedComponentMeasurement(original, revision);
					m_quickEditValueSaveFailed = false;
				}
				ImGui::PopID();
			};
			selectScope("Board default", "");
			for (const auto &name : m_boardState.revisions) selectScope(name.c_str(), name);
			ImGui::EndCombo();
		}
	}

	QuickEditLayout::FieldRow("Value");
	const std::string &boardValue = m_boardState.GetAssignedComponentMeasurement(original, "");
	const auto hint = !revision.empty() && !boardValue.empty() ? "Board default: " + boardValue : "e.g. 10k, 100nF";
	ImGui::SetNextItemWidth(DPIF(135));
	if (focus) {
		if (draft.empty() && (revision.empty() || boardValue.empty())) {
			const char *clipboard = ImGui::GetClipboardText();
			if (clipboard && clipboard[0]) draft = clipboard;
		}
		ImGui::SetKeyboardFocusHere();
	}
	const bool commit = ImGui::InputTextWithHint("##value", hint.c_str(), &draft,
	    ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
	ImGui::SameLine();
	const bool apply = ImGui::SmallButton("Apply##value") || commit;
	const char *clearLabel = revision.empty() ? "Clear##value" : "Default##value";
	QuickEditLayout::SameLineIfFits(clearLabel);
	const bool clear = ImGui::SmallButton(clearLabel);
	if (!revision.empty()) ImGui::SetItemTooltip("Use board default");
	if (apply || clear) {
		const auto value = clear ? std::string{} : NormalizeMeasurement(draft, component.component_type);
		m_quickEditValueSaveFailed = !ChangeComponentValue(component, revision, value);
		if (!m_quickEditValueSaveFailed) ImGui::CloseCurrentPopup();
	}
	if (m_quickEditValueSaveFailed) ImGui::TextUnformatted("Could not save the value.");

	QuickEditLayout::FieldRow("Presets");
	const char *unit = QuickValueUnit(component.component_type);
	bool placed = false;
	for (size_t i = 0; i < config.quickValueButtons.size(); ++i) {
		const auto &preset = config.quickValueButtons[i];
		if (preset.mode == 2 && !unit) continue;
		if (placed) QuickEditLayout::SameLineIfFits(preset.label.c_str());
		placed = true;
		ImGui::PushID(static_cast<int>(i));
		const bool smart = preset.mode == 2;
		if (smart) {
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.38f, 0.75f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.62f, 0.48f, 0.95f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.42f, 0.32f, 1.00f));
		}
		const bool clicked = ImGui::SmallButton(preset.label.c_str());
		if (smart) {
			ImGui::PopStyleColor(3);
			ImGui::SetItemTooltip("Set value with %s units", unit);
		} else {
			ImGui::SetItemTooltip("Set %s type and value", preset.mode == 0 ? "resistor" : "capacitor");
		}
		ImGui::PopID();
		if (!clicked) continue;

		std::string value = preset.value;
		if (smart) {
			const size_t size = value.size();
			const bool hasUnit = size && (value.find_last_of("FfHh") == size - 1 ||
			    (size >= 2 && value.compare(size - 2, 2, "Ω") == 0));
			if (!hasUnit) {
				if (component.component_type == kComponentTypeResistor && size && value.back() == 'u')
					value.replace(size - 1, 1, "μ");
				value += unit;
			}
			m_quickEditValueSaveFailed = !ChangeComponentValue(component, revision, value);
		} else {
			const char *prefix = preset.mode == 0 ? "R" : "C";
			m_quickEditValueSaveFailed = !ChangeQuickEditIdentity(component, WithRefdesPrefix(component.name, prefix),
			    ClassifyByRefdes(prefix), &value);
		}
		if (!m_quickEditValueSaveFailed) ImGui::CloseCurrentPopup();
	}
}

void BoardView::RenderQuickEditFootprint(const std::shared_ptr<Component> &component) {
	const bool valid = ComponentOutlineIsValid(*component);
	ImFontBaked *baked = ImGui::GetFontBaked();
	const bool hasArrowGlyphs = baked && baked->FindGlyphNoFallback(0x21BA) && baked->FindGlyphNoFallback(0x21BB);
	const char *ccwLabel = hasArrowGlyphs ? "↺ CCW" : "CCW";
	const char *cwLabel  = hasArrowGlyphs ? "↻ CW"  : "CW";

	if (!QuickEditLayout::BeginFieldTable("##qe_footprint_tbl", 68.f)) return;

	QuickEditLayout::FieldRow("Transform");
	if (ImGui::SmallButton("Move")) {
		ClearStickyModes();
		m_padMoveActive = false;
		m_padMoving.reset();
		m_padMoveComp.reset();
		m_componentMoving = component;
		m_componentMoveActive = true;
		m_componentMoveAccum = {0.f, 0.f};
		m_componentMoveRotation = 0.f;
		m_componentMoveAxis = 0;
		ClearComponentMoveSnapState();
		ImGui::CloseCurrentPopup();
	}
	auto offset = m_boardState.GetFootprintOffset(component->original_name);
	if (offset.dx != 0.f || offset.dy != 0.f) {
		QuickEditLayout::SameLineIfFits("Reset pos");
		if (ImGui::SmallButton("Reset pos") &&
		    TransformComponentWithUndo(component, -offset.dx, -offset.dy, 0.f, "Reset position: " + component->name))
			ImGui::CloseCurrentPopup();
		ImGui::SetItemTooltip("Reset position offset");
	}
	if (component->pins.size() >= 2) {
		const char *alignLabel = component->pins.size() == 2 ? "Align 2 pins" : "Fit pins in body";
		QuickEditLayout::SameLineIfFits(alignLabel);
		ImGui::BeginDisabled(!valid);
		if (ImGui::SmallButton(alignLabel)) {
			m_quickEditAlignPinsFailed = !AlignComponentPins(component);
			if (!m_quickEditAlignPinsFailed) ImGui::CloseCurrentPopup();
		}
		ImGui::SetItemTooltip(component->pins.size() == 2 ? "Center both pins at opposite ends of the footprint." :
		    component->pins.size() == 3 && component->component_type == kComponentTypeTransistor ?
		    "Fit three pads in a triangle. G/S/D pin numbering is 1 = gate, 2 = source, 3 = drain (lone pad). Known BJTs keep their numbering." :
		    "Fit pads inside the body with clearance.");
		ImGui::EndDisabled();
	}

	QuickEditLayout::FieldRow("Rotate");
	ImGui::BeginDisabled(!valid);
	const float cwAngle = ScreenClockwiseToBoardAngle(90.f);
	const struct { const char *label; float angle; } rotations[] = {
	    {ccwLabel, -cwAngle}, {cwLabel, cwAngle}, {"180°", 180.f}};
	for (const auto &rotation : rotations) {
		if (&rotation != std::begin(rotations)) QuickEditLayout::SameLineIfFits(rotation.label);
		if (ImGui::SmallButton(rotation.label) &&
		    TransformComponentWithUndo(component, 0.f, 0.f, rotation.angle, "Rotate " + component->name))
			ImGui::CloseCurrentPopup();
	}
	QuickEditLayout::SameLineIfFits("Snap 90°");
	if (ImGui::SmallButton("Snap 90°")) {
		// Snap the visible long edge, which may already be angled in the board file.
		float angle = 0.f, longest = 0.f;
		for (size_t i = 0; i < component->outline.size(); ++i) {
			const auto &a = component->outline[i];
			const auto &b = component->outline[(i + 1) % component->outline.size()];
			const float dx = b.x - a.x, dy = b.y - a.y;
			const float length = dx * dx + dy * dy;
			if (!std::isfinite(length) || !(length > longest)) continue;
			longest = length;
			angle = std::atan2(dy, dx) * 180.f / static_cast<float>(M_PI);
		}
		const float adjustment = std::round(angle / 90.f) * 90.f - angle;
		if (std::isfinite(adjustment) &&
		    (std::fabs(adjustment) <= 0.001f ||
		     TransformComponentWithUndo(component, 0.f, 0.f, adjustment, "Snap rotation: " + component->name)))
			ImGui::CloseCurrentPopup();
	}
	offset = m_boardState.GetFootprintOffset(component->original_name);
	if (offset.angle != 0.f) {
		QuickEditLayout::SameLineIfFits("Reset rot");
		if (ImGui::SmallButton("Reset rot") &&
		    TransformComponentWithUndo(component, 0.f, 0.f, -offset.angle, "Reset rotation: " + component->name))
			ImGui::CloseCurrentPopup();
		ImGui::SetItemTooltip("Reset rotation offset");
	}
	ImGui::EndDisabled();

	QuickEditLayout::FieldRow("Flip");
	ImGui::BeginDisabled(!valid);
	if (ImGui::SmallButton("Left–Right") && FlipComponentWithUndo(component, true))
		ImGui::CloseCurrentPopup();
	QuickEditLayout::SameLineIfFits("Top–Bottom");
	if (ImGui::SmallButton("Top–Bottom") && FlipComponentWithUndo(component, false))
		ImGui::CloseCurrentPopup();
	ImGui::EndDisabled();

	QuickEditLayout::FieldRow("Package");
	ImGui::BeginDisabled(!valid);
	bool placed = false;
	for (size_t i = 0; i < config.quickResizeButtons.size(); ++i) {
		const auto &preset = config.quickResizeButtons[i];
		if (preset.pinCount && component->pins.size() != static_cast<size_t>(preset.pinCount)) continue;
		if (placed) QuickEditLayout::SameLineIfFits(preset.label.c_str());
		placed = true;
		ImGui::PushID(static_cast<int>(i));
		if (ImGui::SmallButton(preset.label.c_str())) {
			m_quickEditResizeFailed = !ResizeComponentWithUndo(component, preset);
			if (!m_quickEditResizeFailed) ImGui::CloseCurrentPopup();
		}
		ImGui::PopID();
	}
	ImGui::EndDisabled();
	if (!placed) ImGui::TextDisabled("No matching presets");

	ImGui::EndTable();
	if (m_quickEditResizeFailed) ImGui::TextUnformatted("Could not save footprint size.");
	if (m_quickEditAlignPinsFailed) ImGui::TextUnformatted("Could not save pin alignment.");
}
