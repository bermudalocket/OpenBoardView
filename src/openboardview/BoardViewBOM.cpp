#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "utils.h"

#include <algorithm>
#include <map>
#include <string>

namespace {
std::map<std::string, const Pin *> UniquePartPins(const Component &part) {
	std::map<std::string, const Pin *> pins;
	for (const auto &pin : part.pins) {
		if (pin->original_number.empty()) continue;
		auto added = pins.emplace(pin->original_number, pin.get());
		// Pads from merged components can have the same original number.
		if (!added.second) added.first->second = nullptr;
	}
	return pins;
}

std::pair<std::string, std::string> PartPinKey(const Component &part, const Pin &pin) {
	return {pin.original_component_name.empty() ? part.original_name : pin.original_component_name, pin.original_number};
}

BoardState::BOMPart CaptureBOMPart(const Component &part, const BoardState &state) {
	BoardState::BOMPart definition;
	definition.reference = part.name;
	definition.type = part.component_type;
	auto &data = definition.metadata;
	data = state.GetPartMetadata(part.original_name, state.activeRevision);
	data.source = {part.manufacturer, part.PartNumber()};
	data.identification = {part.ic_name, part.top_mark};
	data.value = state.GetComponentMeasurement(part.original_name);
	for (const auto &entry : UniquePartPins(part)) {
		if (!entry.second) continue;
		const auto key = PartPinKey(part, *entry.second);
		auto pin = state.GetPartPinMetadata(key.first, key.second);
		if (!pin.function.empty() || !pin.description.empty() || pin.maxVoltage > 0.0)
			definition.pins.emplace(entry.first, std::move(pin));
	}
	return definition;
}

std::string BOMPartLabel(const BoardState::BOMPart &part) {
	const auto &data = part.metadata;
	std::string label = data.source.partNumber;
	if (label.empty()) {
		label = GetTypeEntry(part.type).displayName;
		if (!part.reference.empty()) label += " (" + part.reference + ")";
	}
	if (SupportsComponentValue(part.type) && !data.value.empty()) label += " · " + data.value;
	if (!data.package.empty()) label += " · " + data.package;
	return label;
}

void ShowBOMPartDetails(const BoardState::BOMPart &part, bool showPins) {
	const auto &data = part.metadata;
	auto field = [](const char *name, const std::string &value) {
		if (!value.empty()) ImGui::TextWrapped("%s  %s", name, value.c_str());
	};
	field("Manufacturer", data.source.manufacturer);
	field("Part number", data.source.partNumber);
	field("Type", GetTypeEntry(part.type).displayName);
	if (SupportsComponentValue(part.type)) field("Value", data.value);
	field("Tolerance", data.tolerance);
	if (data.maxVoltage > 0.0) field("Maximum voltage", FormatVoltage(data.maxVoltage));
	field("Dielectric", data.dielectric);
	field("Package", data.package);
	field("Name", data.identification.name);
	field("Top mark", data.identification.topMark);
	field("Transistor subtype", data.transistor.SubtypeLabel());
	field("R1 (input to base)", data.transistor.r1);
	field("R2 (base to emitter)", data.transistor.r2);
	if (!showPins) {
		field("Saved from", part.reference);
		return;
	}
	field("Datasheet", data.datasheet);
	if (!part.pins.empty() && ImGui::TreeNode("Pin metadata")) {
		for (const auto &entry : part.pins) {
			ImGui::TextWrapped("Pin %s", entry.first.c_str());
			ImGui::Indent();
			field("Function", entry.second.function);
			field("Description", entry.second.description);
			if (entry.second.maxVoltage > 0.0) field("Maximum voltage", FormatVoltage(entry.second.maxVoltage));
			ImGui::Unindent();
		}
		ImGui::TreePop();
	}
}
}

void BoardView::ShowBOMPane() {
	if (m_boardState.bomParts.empty()) {
		ImGui::TextWrapped("No saved parts. Select a component and use Save part in Component Info.");
		return;
	}
	long long deleteId = 0;
	for (const auto &part : m_boardState.bomParts) {
		ImGui::PushID(std::to_string(part.id).c_str());
		if (ImGui::TreeNodeEx("##definition", ImGuiTreeNodeFlags_SpanAvailWidth, "%s", BOMPartLabel(part).c_str())) {
			ShowBOMPartDetails(part, true);
			if (ImGui::SmallButton("Delete")) deleteId = part.id;
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	if (deleteId > 0) {
		const auto it = std::find_if(m_boardState.bomParts.begin(), m_boardState.bomParts.end(),
		                             [deleteId](const BoardState::BOMPart &p) { return p.id == deleteId; });
		if (it != m_boardState.bomParts.end()) {
			const auto snapshot = *it;
			auto remove = [this, deleteId]() { return m_boardState.DeleteBOMPart(deleteId); };
			if (remove()) {
				PushCheckedUndo("Delete BOM definition " + BOMPartLabel(snapshot),
				    [this, snapshot]() { return m_boardState.SaveBOMPart(snapshot); },
				    remove);
			} else {
				m_undoRedoError = "Could not delete BOM definition.";
			}
		}
	}
}

void BoardView::ShowBOMControls(const std::shared_ptr<Component> &part) {
	if (ImGui::Button("Save part")) {
		m_componentInfo.bomStatus = m_boardState.SaveBOMPart(CaptureBOMPart(*part, m_boardState))
		    ? "Part saved to BOM." : "Could not save part to BOM.";
	}
	ImGui::SetItemTooltip("Save this component's part metadata as a reusable BOM definition.");

	if (!m_boardState.bomParts.empty()) {
		ImGui::SetNextItemWidth(-1.f);
		if (ImGui::BeginCombo("##bomDefinition", "Apply BOM definition")) {
			for (const auto &definition : m_boardState.bomParts) {
				ImGui::PushID(std::to_string(definition.id).c_str());
				if (ImGui::Selectable(BOMPartLabel(definition).c_str())) {
					if (ApplyBOMPart(*part, definition)) {
						m_componentInfo = {};
						m_componentInfo.component = part;
						m_componentInfo.bomStatus = "BOM definition applied.";
					} else {
						m_componentInfo.bomStatus = "Could not apply BOM definition.";
					}
				}
				if (ImGui::BeginItemTooltip()) {
					ShowBOMPartDetails(definition, false);
					ImGui::EndTooltip();
				}
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
	}
	if (!m_componentInfo.bomStatus.empty()) ImGui::TextWrapped("%s", m_componentInfo.bomStatus.c_str());
}

bool BoardView::ApplyBOMPart(const Component &part, const BoardState::BOMPart &definition) {
	const std::string original = part.original_name;
	const std::string revision = m_boardState.activeRevision;
	const auto currentType = part.component_type;
	const auto type = m_boardState.componentTypes.find(original);
	const auto previousOverride = type == m_boardState.componentTypes.end() ? kComponentTypeCount : type->second;
	const auto nextOverride = currentType == definition.type ? previousOverride : definition.type;
	auto previous = m_boardState.GetPartMetadata(original, revision);
	previous.source = {part.manufacturer, part.part_number};
	previous.identification = {part.ic_name, part.top_mark};

	BoardState::PartPinEdits oldPins, newPins;
	for (const auto &entry : UniquePartPins(part)) {
		if (!entry.second) continue;
		const auto saved = definition.pins.find(entry.first);
		if (saved == definition.pins.end()) continue;
		const auto key = PartPinKey(part, *entry.second);
		oldPins.emplace(key, m_boardState.GetPartPinMetadata(key.first, key.second));
		newPins.emplace(key, saved->second);
	}

	auto apply = [this, original, revision](EComponentType type, EComponentType typeOverride,
	                                      const BoardState::PartMetadata &data, const BoardState::PartPinEdits &pins) {
		const auto &parts = m_board->Components();
		const auto target = std::find_if(parts.begin(), parts.end(), [&](const std::shared_ptr<Component> &component) {
			return component->original_name == original;
		});
		if (target == parts.end() || !m_boardState.SetPartMetadata(original, revision, typeOverride, data, pins)) return false;
		auto &component = **target;
		component.component_type = type;
		component.manufacturer = data.source.manufacturer;
		component.part_number = data.source.partNumber;
		component.ic_name = data.identification.name;
		component.top_mark = data.identification.topMark;
		RefreshComponentSearch();
		return true;
	};

	if (!apply(definition.type, nextOverride, definition.metadata, newPins)) return false;
	const auto nextType = definition.type;
	const auto next = definition.metadata;
	PushCheckedUndo("Apply BOM definition to " + part.name,
	    [apply, currentType, previousOverride, previous, oldPins]() { return apply(currentType, previousOverride, previous, oldPins); },
	    [apply, nextType, nextOverride, next, newPins]() { return apply(nextType, nextOverride, next, newPins); });
	return true;
}
