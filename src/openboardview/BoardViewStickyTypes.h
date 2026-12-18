#pragma once

#include "BoardState.h"

struct StickyTypeEntry {
	const char *label;
	const char *prefix;
	BoardState::RevisionComponentState state;

	constexpr StickyTypeEntry(const char *label, const char *prefix,
	                          BoardState::RevisionComponentState state = BoardState::kRevisionDefault)
	    : label(label), prefix(prefix), state(state) {}
};

constexpr StickyTypeEntry kStickyTypes[] = {
	{"R", "R"}, {"C", "C"}, {"L", "L"}, {"D", "D"}, {"IC", "U"},
	{"Q", "Q"}, {"Y", "Y"}, {"FL", "FL"}, {"TP", "TP"},
	{"DNP", nullptr, BoardState::kRevisionEmpty},
	{"Copper bypassed", nullptr, BoardState::COPPER_BYPASSED},
};

constexpr int kNumStickyTypes = sizeof(kStickyTypes) / sizeof(kStickyTypes[0]);
