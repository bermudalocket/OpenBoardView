#include "Board.h"

#include <cctype>

void ClassifyNetPowerGround(Net &net) {
	std::string up;
	up.reserve(net.name.size());
	for (char c : net.name) up += (char)toupper((unsigned char)c);

	// Ground includes AGND, PGND, and board-specific names containing GND/GROUND/VSS.
	net.is_ground = (up.find("GND") != std::string::npos ||
	                 up.find("GROUND") != std::string::npos ||
	                 up.find("VSS") != std::string::npos);
	// Retain the analog subtype in circuit data.
	net.is_analog_ground = (up.find("AGND") != std::string::npos ||
	                        up.find("ANALOG_GND") != std::string::npos ||
	                        up.find("ANALOGGROUND") != std::string::npos);

	net.is_power = false;
	if (!net.is_ground && !up.empty()) {
		char c0 = up[0];
		// VCC, VDD, VBUS, VBAT, VMAIN, etc.
		if (c0 == 'V' && up.size() > 1) net.is_power = true;
		// +5V, +3.3V, +12V
		else if (c0 == '+') net.is_power = true;
		// 3V3, 5V0, 12V, 1V8 etc. (starts with digit, contains V)
		else if (isdigit((unsigned char)c0)) {
			for (char c : up) if (c == 'V') { net.is_power = true; break; }
		}
		// PWR_xx
		else if (up.size() >= 3 && up[0]=='P' && up[1]=='W' && up[2]=='R') net.is_power = true;
	}
}

std::vector<const std::string *> Component::searchableStringDetails() const {
	return {&PartNumber(), &manufacturer, &ic_name, &top_mark};
}

std::vector<const std::string *> Net::searchableStringDetails() const {
	std::vector<const std::string *> result = {};
	for (const auto &pin : pins) {
		result.push_back(&pin->name);
		if (pin->number != pin->name) {
			result.push_back(&pin->number);
		}
	}
	return result;
}

int Component::ResizeWidthEdge() const {
	if (saved_size_applied && resizeWidthEdge >= 0) return resizeWidthEdge;
	int edge = 0;
	float longest = 0.f;
	for (int i = 0; i < 4; ++i) {
		const auto &a = outline[i], &b = outline[(i + 1) % 4];
		const float dx = b.x - a.x, dy = b.y - a.y;
		const float squared = dx * dx + dy * dy;
		if (squared > longest) { longest = squared; edge = i; }
	}
	return edge;
}
