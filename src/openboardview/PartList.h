#pragma once

#include "Board.h"
#include "NetList.h"
#include "UI/Keyboard/KeyBindings.h"

class PartList {
  public:
	PartList(KeyBindings &keyBindings,
	         TcharStringCallback cbPartSelected,
	         TrenameCallback cbRename,
	         TMeasurementLookup cbGetMeasurement,
	         TrenameCallback cbSetMeasurement);
	~PartList();

	void Draw(const char *title, bool *p_open, Board *board, float top);

  private:
	KeyBindings &keyBindings;
	TcharStringCallback cbPartSelected_;
	TrenameCallback cbRename_;
	TMeasurementLookup cbGetMeasurement_;
	TrenameCallback cbSetMeasurement_;
};
