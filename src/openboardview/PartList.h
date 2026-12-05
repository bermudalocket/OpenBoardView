#pragma once

#include "Board.h"

#include <functional>

class BoardState;

class PartList {
  public:
	PartList(std::function<void(std::shared_ptr<Component>)> cbPartFocused,
	         std::function<void(const Component &)> cbQuickEdit,
	         std::function<void(const Component &)> cbRename,
	         std::function<void(const Component &)> cbEditMeasurement,
	         std::function<void(const Component &)> cbClearMeasurement);
	~PartList();

	void Draw(Board *board, const BoardState &state);

  private:
	std::function<void(std::shared_ptr<Component>)> cbPartFocused_;
	std::function<void(const Component &)> cbQuickEdit_;
	std::function<void(const Component &)> cbRename_;
	std::function<void(const Component &)> cbEditMeasurement_;
	std::function<void(const Component &)> cbClearMeasurement_;
};
