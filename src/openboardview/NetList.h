#pragma once

#include "Board.h"
#include <functional>
#include <string>
#include <vector>

using TNetRename = std::function<void(const Net &)>;

class BoardState;
// Opens the voltage dialog for a net (original_name, display_name)
using TNetVoltageEdit = std::function<void(const std::string &, const std::string &)>;
using TNetsSelected   = std::function<void(const std::vector<std::string> &, bool focusLast)>;
using TNetToggle      = std::function<void(const std::string &)>;
using TNetColorEdit   = std::function<void(const std::vector<std::string> &)>;
using TNetAutoColor   = std::function<void(const std::vector<std::string> &)>;
using TNetColorClear  = std::function<void(const std::vector<std::string> &)>;

class NetList {
  public:
	NetList(TNetsSelected cbNetsSelected,
	        TNetToggle cbToggleNet,
	        TNetRename cbRename,
	        TNetVoltageEdit cbEditVoltage,
	        TNetColorEdit cbEditColor,
	        TNetAutoColor cbAutoColor,
	        TNetColorClear cbClearColors);
	~NetList();

	void Draw(Board *board, const BoardState &state, const std::vector<std::string> &selectedNets, size_t boardVersion);
	void ClearRows() {
		order_.clear();
		filtered_.clear();
		filterBuf_[0] = '\0';
		lastFilter_.clear();
		anchorIndex_ = -1;
		rowsDirty_ = true;
	}

  private:
	SharedVector<Net> order_;
	SharedVector<Net> filtered_;
	char filterBuf_[128] = {};
	std::string lastFilter_;
	int anchorIndex_ = -1;
	size_t boardVersion_ = 0;
	bool ascending_ = true;
	bool rowsDirty_ = true;

	TNetsSelected cbNetsSelected_;
	TNetToggle cbToggleNet_;
	TNetRename cbRename_;
	TNetVoltageEdit cbEditVoltage_;
	TNetColorEdit cbEditColor_;
	TNetAutoColor cbAutoColor_;
	TNetColorClear cbClearColors_;
};
