#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BoardState.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
	struct ComponentGeometrySnapshot {
		std::array<ImVec2, 4> outline;
		std::vector<ImVec2> hull;
		std::vector<Point> pinPositions;
		std::vector<float> pinDiameters;
		ImVec2 centerpoint, resizeCenterOffset;
		ImVec2 omin;
		ImVec2 omax;
		Point p1;
		Point p2;
		bool outlineDone;
		bool savedSizeApplied;
		int resizeWidthEdge;
	};

	ComponentGeometrySnapshot CaptureGeometry(const std::shared_ptr<Component> &comp) {
		ComponentGeometrySnapshot snapshot;
		snapshot.outline = comp->outline;
		snapshot.hull = comp->hull;
		snapshot.centerpoint = comp->centerpoint;
		snapshot.resizeCenterOffset = comp->resizeCenterOffset;
		snapshot.omin = comp->omin;
		snapshot.omax = comp->omax;
		snapshot.p1 = comp->p1;
		snapshot.p2 = comp->p2;
		snapshot.outlineDone = comp->outline_done;
		snapshot.savedSizeApplied = comp->saved_size_applied;
		snapshot.resizeWidthEdge = comp->resizeWidthEdge;
		for (const auto &pin : comp->pins) {
			snapshot.pinPositions.push_back(pin->position);
			snapshot.pinDiameters.push_back(pin->diameter);
		}
		return snapshot;
	}

	void RestoreGeometry(const std::shared_ptr<Component> &comp, const ComponentGeometrySnapshot &snapshot) {
		comp->outline = snapshot.outline;
		comp->hull = snapshot.hull;
		comp->centerpoint = snapshot.centerpoint;
		comp->resizeCenterOffset = snapshot.resizeCenterOffset;
		comp->omin = snapshot.omin;
		comp->omax = snapshot.omax;
		comp->p1 = snapshot.p1;
		comp->p2 = snapshot.p2;
		comp->outline_done = snapshot.outlineDone;
		comp->saved_size_applied = snapshot.savedSizeApplied;
		comp->resizeWidthEdge = snapshot.resizeWidthEdge;
		for (size_t i = 0; i < comp->pins.size() && i < snapshot.pinPositions.size(); ++i) {
			comp->pins[i]->position = snapshot.pinPositions[i];
			comp->pins[i]->diameter = snapshot.pinDiameters[i];
		}
	}

	struct ComponentResize {
		std::shared_ptr<Component> component;
		ComponentGeometrySnapshot before;
		ComponentGeometrySnapshot after;
		BoardState::ComponentSize oldSize;
		BoardState::ComponentSize newSize;
		bool hadSize;
		std::string oldPackage;
	};
}

bool BoardView::DoResizeComponents(const std::vector<std::shared_ptr<Component>> &components, float width, float height,
                                   const std::string &package, const std::string &label, bool preservePins) {
	if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.f || height <= 0.f) return false;

	auto save = [this, package](const ComponentResize &change, bool resized) {
		const std::string &original = change.component->original_name;
		auto saveSize = [&](bool useNewSize) {
			if (useNewSize) return m_boardState.SetComponentSize(original, change.newSize);
			if (change.hadSize) return m_boardState.SetComponentSize(original, change.oldSize);
			return m_boardState.RemoveComponentSize(original);
		};
		if (!saveSize(resized)) return false;
		if (m_boardState.SetComponentPackage(original, resized ? package : change.oldPackage)) return true;
		saveSize(!resized);
		return false;
	};

	std::vector<ComponentResize> changes;
	for (const auto &part : components) {
		if (!part) continue;
		PrepareComponentGeometry(part);
		const std::string &original = part->original_name;
		auto size = m_boardState.componentSizes.find(original);
		const bool hadSize = size != m_boardState.componentSizes.end();
		const auto oldSize = hadSize ? size->second : BoardState::ComponentSize{};
		auto oldPackage = m_boardState.componentPackages.find(original);
		auto newSize = oldSize;
		newSize.w = width;
		newSize.h = height;
		ComponentResize change{part, CaptureGeometry(part), {}, oldSize, newSize,
		                       hadSize, oldPackage == m_boardState.componentPackages.end() ? "" : oldPackage->second};

		if (preservePins || oldSize.fixedPins) {
			change.newSize.fixedPins = true;
			if (!oldSize.fixedPins && hadSize) {
				change.newSize.pinLayoutW = oldSize.w;
				change.newSize.pinLayoutH = oldSize.h;
			}
			if (!ResizeComponentTo(part, width, height, false)) continue;
		} else if (oldSize.outlineOnly) {
			const float oldShortSide = std::min(oldSize.w, oldSize.h);
			if (!std::isfinite(oldShortSide) || oldShortSide <= 0.f) continue;
			const float scale = std::min(width, height) / oldShortSide;
			change.newSize.pinScale *= scale;
			if (!std::isfinite(change.newSize.pinScale) || change.newSize.pinScale <= 0.f ||
			    !RebuildComponentOutline(*part, width, height)) continue;
			for (auto &pin : part->pins) pin->diameter *= scale;
			RestoreAlignedPins(*part);
		} else if (!ResizeComponentTo(part, width, height)) {
			continue;
		}

		if (!save(change, true)) {
			RestoreGeometry(part, change.before);
			continue;
		}
		change.after = CaptureGeometry(part);
		changes.push_back(std::move(change));
	}
	if (changes.empty()) return false;

	auto apply = [save, changes](bool resized) {
		auto change = changes.begin();
		for (; change != changes.end(); ++change) {
			if (!save(*change, resized)) break;
		}
		if (change != changes.end()) {
			while (change != changes.begin()) {
				--change;
				save(*change, !resized);
			}
			return false;
		}
		for (const auto &entry : changes)
			RestoreGeometry(entry.component, resized ? entry.after : entry.before);
		return true;
	};
	PushCheckedUndo("Resize " + label, [apply]() { return apply(false); }, [apply]() { return apply(true); });
	m_needsRedraw = true;
	m_sizeBucketsDirty = true;
	return true;
}

bool BoardView::DoRepairComponentOutline(const std::shared_ptr<Component> &part, float width, float height) {
	const std::string original = part->original_name;
	const auto oldGeometry = CaptureGeometry(part);
	auto saved = m_boardState.componentSizes.find(original);
	const bool hadSize = saved != m_boardState.componentSizes.end();
	const auto oldSize = hadSize ? saved->second : BoardState::ComponentSize{};
	const BoardState::ComponentSize newSize{width, height, true, oldSize.pinScale};

	if (!RebuildComponentOutline(*part, width, height)) return false;
	RestoreAlignedPins(*part);
	if (!m_boardState.SetComponentSize(original, newSize)) {
		RestoreGeometry(part, oldGeometry);
		return false;
	}
	const auto newGeometry = CaptureGeometry(part);
	PushUndo("Repair footprint: " + part->name,
	    [this, part, original, oldGeometry, oldSize, hadSize]() {
		    bool saved = hadSize ? m_boardState.SetComponentSize(original, oldSize)
		                         : m_boardState.RemoveComponentSize(original);
		    if (saved) RestoreGeometry(part, oldGeometry);
	    },
	    [this, part, original, newGeometry, newSize]() {
		    if (m_boardState.SetComponentSize(original, newSize)) RestoreGeometry(part, newGeometry);
	    });
	m_needsRedraw = true;
	m_sizeBucketsDirty = true;
	return true;
}

bool BoardView::ResizeComponentWithUndo(const std::shared_ptr<Component> &part, const QuickResizeButton &preset) {
	return DoResizeComponents({part}, preset.width, preset.height, preset.pinCount == 3 ? "SOT-23-3" : "", part->name);
}
