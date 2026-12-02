#pragma once

#include "Board.h"
#include "NetList.h"
#include "UI/Keyboard/KeyBindings.h"

class BoardState;

class PartList {
  public:
	PartList(KeyBindings &keyBindings,
	         TcharStringCallback cbPartSelected,
	         std::function<void(std::shared_ptr<Component>)> cbPartFocused,
	         TrenameCallback cbRename,
	         std::function<void(const Component &)> cbEditMeasurement,
	         std::function<void(const Component &)> cbClearMeasurement);
	~PartList();

	void Draw(const char *title, bool *p_open, Board *board, const BoardState &state, float top);

  private:
	KeyBindings &keyBindings;
	TcharStringCallback cbPartSelected_;
	std::function<void(std::shared_ptr<Component>)> cbPartFocused_;
	TrenameCallback cbRename_;
	std::function<void(const Component &)> cbEditMeasurement_;
	std::function<void(const Component &)> cbClearMeasurement_;
};
