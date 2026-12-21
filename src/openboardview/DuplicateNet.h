#pragma once

#include <string>

enum class EDuplicateNetKind {
	Unconnected = 0, // Empty or UNCONNECTED* -- leave unconnected on duplicate
	NoConnect,       // NC / DNC / N/C -- preserve as-is, do not transform
	Ground,          // GND / AGND / PGND / VSS / GROUND / 0V -- preserve
	Power,           // 3V3 / 1V8_MEM / VMEMPHY / +3.3V / FBVDDQ / PP3V3_S0 / etc. -- preserve
	Signal,          // Everything else -- ask for prefix/suffix to transform
};

// Classifies a net (by display name and optional original name) for smart duplication.
// Ground, Power, and NoConnect nets default to preserved; Unconnected stays unconnected;
// Signal nets default to transformed with a user-supplied prefix/suffix.
EDuplicateNetKind ClassifyDuplicateNet(const std::string &displayName, const std::string &originalName = {});

// Returns true if the net should be preserved unchanged by default (Ground, Power, or NoConnect).
bool ShouldPreserveNetOnDuplicate(const std::string &displayName, const std::string &originalName = {});

// Short badge label ("GND", "PWR", "NC", or "") for UI display.
const char *DuplicateNetKindBadge(EDuplicateNetKind kind);

// Applies prefix and suffix to a net name.
std::string TransformDuplicateNetName(const std::string &netName, const std::string &prefix, const std::string &suffix);
