#pragma once

#include "Board.h"
#include <functional>

using TNetRename = std::function<void(const Net &)>;

// Returns formatted "expected / actual" voltage string for a net, or empty string if not set
using TNetVoltageGetStr = std::function<std::string(const std::string &)>;
// Opens the voltage dialog for a net (original_name, display_name)
using TNetVoltageEdit = std::function<void(const std::string &, const std::string &)>;

class NetList {
  public:
	NetList(std::function<void(const Net &)> cbNetSelected,
	        TNetRename cbRename,
	        TNetVoltageGetStr cbGetVoltage,
	        TNetVoltageEdit cbEditVoltage);
	~NetList();

	void Draw(Board *board, size_t boardVersion);
	void ClearRows() { order_.clear(); selected_.clear(); rowsDirty_ = true; }

  private:
	SharedVector<Net> order_;
	std::string selected_;
	size_t boardVersion_ = 0;
	bool ascending_ = true;
	bool rowsDirty_ = true;

	std::function<void(const Net &)> cbNetSelected_;
	TNetRename cbRename_;
	TNetVoltageGetStr cbGetVoltage_;
	TNetVoltageEdit cbEditVoltage_;
};
