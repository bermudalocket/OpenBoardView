#pragma once

#include "Board.h"

#include <functional>

class BoardState;

enum class ComponentVisibilityAction { ToggleCurrent, HideOnAllExceptCurrent };

class PartList {
  public:
	PartList(std::function<void(std::shared_ptr<Component>)> cbPartFocused,
	         std::function<void(const std::shared_ptr<Component> &)> cbRename,
	         std::function<void(const std::shared_ptr<Component> &)> cbEditMeasurement,
	         std::function<void(const Component &)> cbClearMeasurement,
	         std::function<void(const std::shared_ptr<Component> &)> cbDelete = {},
	         std::function<void(const Component &, ComponentVisibilityAction)> cbVisibility = {});
	~PartList();

	void Draw(Board *board, const BoardState &state, size_t boardVersion);
	void ClearRows() { visible_.clear(); rowsDirty_ = true; }

  private:
	SharedVector<Component> visible_;
	size_t boardVersion_ = 0;
	size_t measurementVersion_ = 0;
	std::string revision_;
	int typeFilter_ = -1;
	bool missingValuesOnly_ = false;
	int sortMode_ = 0;
	bool rowsDirty_ = true;

	std::function<void(std::shared_ptr<Component>)> cbPartFocused_;
	std::function<void(const std::shared_ptr<Component> &)> cbRename_;
	std::function<void(const std::shared_ptr<Component> &)> cbEditMeasurement_;
	std::function<void(const Component &)> cbClearMeasurement_;
	std::function<void(const std::shared_ptr<Component> &)> cbDelete_;
	std::function<void(const Component &, ComponentVisibilityAction)> cbVisibility_;
};
