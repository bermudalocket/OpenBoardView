#pragma once

#include "Board.h"
#include <functional>

using TNetRename = std::function<void(const Net &)>;

class BoardState;
// Opens the voltage dialog for a net (original_name, display_name)
using TNetVoltageEdit = std::function<void(const std::string &, const std::string &)>;

class NetList {
  public:
	NetList(std::function<void(const Net &)> cbNetSelected,
	        TNetRename cbRename,
	        TNetVoltageEdit cbEditVoltage);
	~NetList();

	void Draw(Board *board, const BoardState &state, size_t boardVersion);
	void ClearRows() { order_.clear(); selected_.clear(); rowsDirty_ = true; }

  private:
	SharedVector<Net> order_;
	std::string selected_;
	size_t boardVersion_ = 0;
	bool ascending_ = true;
	bool rowsDirty_ = true;

	std::function<void(const Net &)> cbNetSelected_;
	TNetRename cbRename_;
	TNetVoltageEdit cbEditVoltage_;
};
