#pragma once

#include <iosfwd>
#include <string>
#include <vector>

// Coordinates are 100 mil grid steps from the body's upper left corner, Y down.
struct KiCadSymbol {
	struct Pin {
		std::string number, name;
		int x, y;
		bool right;
	};
	std::string reference, value;
	int width = 0, height = 0, pinLength = 0;
	std::vector<Pin> pins;

	void Write(std::ostream &out) const;
};
