#include "DuplicateNet.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace {

std::string ToUpperTrimmed(const std::string &s) {
	size_t start = 0;
	while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
	size_t end = s.size();
	while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
	std::string out;
	out.reserve(end - start);
	for (size_t i = start; i < end; ++i) {
		out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(s[i]))));
	}
	return out;
}

bool StartsWith(const std::string &s, const char *prefix) {
	const size_t len = std::char_traits<char>::length(prefix);
	return s.size() >= len && s.compare(0, len, prefix) == 0;
}

std::vector<std::string> SplitTokens(const std::string &up) {
	std::vector<std::string> tokens;
	std::string cur;
	for (char c : up) {
		if (c == '_' || c == '-' || c == '/' || c == ' ' || c == '\t' ||
		    c == '(' || c == ')' || c == '[' || c == ']' || c == ':' || c == ',') {
			if (!cur.empty()) {
				tokens.push_back(std::move(cur));
				cur.clear();
			}
		} else {
			cur.push_back(c);
		}
	}
	if (!cur.empty()) tokens.push_back(std::move(cur));
	return tokens;
}

std::string StripTrailingPolarityMarks(std::string s) {
	while (!s.empty() && (s.back() == '#' || s.back() == '*' || s.back() == '!')) {
		s.pop_back();
	}
	return s;
}

std::string StripTrailingDigits(const std::string &s) {
	size_t end = s.size();
	while (end > 0 && std::isdigit(static_cast<unsigned char>(s[end - 1]))) --end;
	return s.substr(0, end);
}

bool IsSignalControlKeyword(const std::string &rawToken) {
	const std::string clean = StripTrailingPolarityMarks(rawToken);
	if (clean.empty()) return false;
	const std::string base = StripTrailingDigits(clean);
	auto match = [&](const char *kw) { return clean == kw || (base.size() >= 2 && base == kw); };

	static const char *const kControlKeywords[] = {
	    // Enable / shutdown
	    "EN", "ENA", "ENABLE", "DIS", "DISABLE", "SHDN", "SHUTDOWN", "SD", "ON", "OFF",
	    // Power good / status / fault
	    "PG", "PGOOD", "PWRGD", "PWRGOOD", "POK", "PGD", "GOOD", "OK", "RDY", "READY",
	    "ALERT", "FAULT", "FLT", "OCP", "OVP", "UVP", "OTP", "TRIP", "STAT", "STATUS",
	    // Feedback / switching / gate drive
	    "FB", "VFB", "COMP", "SW", "LX", "PH", "PHASE", "BST", "BOOT", "PWM",
	    "DRV", "HDRV", "LDRV", "DRVH", "DRVL", "HG", "LG", "GH", "GL", "UG", "BG", "TG", "GATE",
	    // Sense / current / telemetry / trim
	    "CS", "ISEN", "ISENSE", "VSEN", "VSENSE", "SENSE", "SNS", "IMON", "VMON", "MON",
	    "ILIM", "ISET", "VSET", "VSEL", "VID", "ADJ", "TRIM",
	    // Control / digital signals
	    "CTRL", "CTL", "SEL", "MODE", "SYNC", "CLK", "SCL", "SDA", "RST", "RESET",
	    "INT", "IRQ", "BTN", "BUTTON", "DET", "DETECT", "REQ", "ACK", "LED",
	    "GPIO", "TX", "RX", "TXD", "RXD", "MOSI", "MISO", "SCLK", "CSB", "CSN",
	};
	for (const char *kw : kControlKeywords) {
		if (match(kw)) return true;
	}
	return false;
}

bool HasSignalControlSuffix(const std::vector<std::string> &tokens) {
	if (tokens.empty()) return false;
	const std::string last = StripTrailingPolarityMarks(tokens.back());
	if (IsSignalControlKeyword(last)) return true;
	// Handle active-low / polarity suffixes like VDD_EN_N, 3V3_PG_L, 1V8_FAULT_B.
	if (tokens.size() >= 2 &&
	    (last == "N" || last == "L" || last == "B" || last == "BAR" || last == "P" || last == "H")) {
		if (IsSignalControlKeyword(tokens[tokens.size() - 2])) return true;
	}
	return false;
}

bool IsVoltageTailRailQualifier(const std::string &tail) {
	if (tail.empty()) return true;
	static const char *const kRailSuffixes[] = {
	    "S", "A", "B", "D", "Q", "SB", "STBY", "ALW", "ALWAYS", "AUX", "DUAL",
	    "MAIN", "SYS", "AON", "MEM", "IN", "EXT", "PCIE", "USB", "FAN", "LED",
	    "CORE", "IO", "DIG", "ANA", "SUS", "RUN", "BUS", "BAT", "CHG", "PWR",
	    "RAIL", "SEQ", "PHY",
	};
	for (const char *s : kRailSuffixes) {
		if (tail == s) return true;
	}
	return false;
}

bool IsVoltageToken(const std::string &rawTok) {
	std::string tok = StripTrailingPolarityMarks(rawTok);
	if (tok.empty()) return false;
	if (tok[0] == '+') tok.erase(0, 1);
	if (tok.empty()) return false;

	bool hadRailPrefix = false;
	if ((StartsWith(tok, "PP") || StartsWith(tok, "NV") || StartsWith(tok, "PV")) &&
	    tok.size() > 2 && std::isdigit(static_cast<unsigned char>(tok[2]))) {
		tok.erase(0, 2);
		hadRailPrefix = true;
	} else if ((tok[0] == 'P' || tok[0] == 'V') &&
	           tok.size() > 1 && std::isdigit(static_cast<unsigned char>(tok[1]))) {
		tok.erase(0, 1);
		hadRailPrefix = true;
	}

	if (tok.empty() || !std::isdigit(static_cast<unsigned char>(tok[0]))) return false;
	size_t i = 0;
	while (i < tok.size() && std::isdigit(static_cast<unsigned char>(tok[i]))) ++i;
	if (i >= tok.size()) return false;

	// Format 1: <digits>V<digits>[tail] (e.g., 3V3, 1V8, 1V05, 0V75, 3V3ALW, 1V8MEM)
	// or <digits>V[qualifier] (e.g., 5V, 12V, 5VSB, 3.3VS handled below)
	if (tok[i] == 'V') {
		++i;
		const size_t fracStart = i;
		while (i < tok.size() && std::isdigit(static_cast<unsigned char>(tok[i]))) ++i;
		const std::string tail = tok.substr(i);
		if (i > fracStart) {
			if (tail.empty()) return true;
			return !IsSignalControlKeyword(tail);
		}
		return IsVoltageTailRailQualifier(tail);
	}

	// Format 2: <digits>.<digits>V[tail] (e.g., 3.3V, 1.8V, 3.3VS, 12.0V)
	if (tok[i] == '.') {
		++i;
		const size_t fracStart = i;
		while (i < tok.size() && std::isdigit(static_cast<unsigned char>(tok[i]))) ++i;
		if (i == fracStart || i >= tok.size() || tok[i] != 'V') return false;
		++i;
		const std::string tail = tok.substr(i);
		if (tail.empty()) return true;
		return !IsSignalControlKeyword(tail) && IsVoltageTailRailQualifier(tail);
	}

	// Format 3: <digits>P<digits>V[tail] or [V|P|PP]<digits>P<digits>[tail]
	// (e.g., 3P3V, 1P8V, V3P3, V3P3A, P3P3, PP3P3)
	if (tok[i] == 'P') {
		++i;
		const size_t fracStart = i;
		while (i < tok.size() && std::isdigit(static_cast<unsigned char>(tok[i]))) ++i;
		if (i == fracStart) return false;
		bool hasTrailingV = false;
		if (i < tok.size() && tok[i] == 'V') {
			hasTrailingV = true;
			++i;
		}
		if (!hasTrailingV && !hadRailPrefix) return false;
		const std::string tail = tok.substr(i);
		if (tail.empty()) return true;
		return !IsSignalControlKeyword(tail);
	}

	return false;
}

bool IsNamedPowerToken(const std::string &rawTok) {
	std::string tok = StripTrailingPolarityMarks(rawTok);
	if (tok.empty()) return false;
	if (tok[0] == '+') tok.erase(0, 1);
	if (tok.empty()) return false;

	static const char *const kExactPowerTokens[] = {
	    "B+", "VB+", "BAT+", "VBAT+",
	    "PWR", "POWER", "DCIN", "ACIN",
	    "VIN", "VPP", "VTT", "VEE", "VIO", "VPH", "VBL", "VGH", "VGL",
	    "VNB", "VSB", "VBB", "VCOM", "VREF", "VBIAS", "VREG", "VAUX",
	    "VMAIN", "VSYS", "VBAT", "VBATT", "VBUS", "VRTC", "VAON", "VPEX",
	    "VPWR", "VRAIL", "VCHG", "VCHRG", "VMEM", "VCORE", "VGPU", "VCPU",
	    "VSOC", "VGFX", "VDRAM", "VSRAM", "VANA", "VDIG", "VLOGIC", "VPERI",
	    "VLED", "VLCD", "VUSB", "VPCIE", "VHDMI", "VFAN", "VLDO", "VBUCK",
	    "VBOOST", "VSTBY", "VSTANDBY", "VCOIN", "VTERM",
	    "PPBUS", "PPDCIN", "PPVIN", "PPVBAT", "PPVSYS",
	};
	for (const char *kw : kExactPowerTokens) {
		if (tok == kw) return true;
	}

	// Any compound VDD/VCC rail (VDDQ, VDDC, VDDCI, AVDD, DVDD, FBVDDQ, NVVDD, MSVDD, PEXVDD, VCCIO, etc.)
	for (const char *core : {"VDD", "VCC"}) {
		const size_t pos = tok.find(core);
		if (pos != std::string::npos) {
			const std::string tail = tok.substr(pos + 3);
			if (tail.empty() || !IsSignalControlKeyword(tail)) return true;
		}
	}

	// Unambiguous long V-rail prefixes (e.g. VMEMPHY, VMEMIO, VCORE0, VBUS1, PPBUSG3H).
	static const char *const kLongPowerPrefixes[] = {
	    "VMEM", "VCORE", "VGPU", "VCPU", "VSOC", "VGFX", "VDRAM", "VSRAM",
	    "VSYS", "VMAIN", "VBAT", "VBUS", "VAUX", "VREG", "VREF", "VBIAS",
	    "VRTC", "VAON", "VPEX", "VPWR", "VRAIL", "VCHG", "VANA", "VDIG",
	    "VLOGIC", "VPERI", "VLED", "VLCD", "VUSB", "VPCIE", "VHDMI", "VFAN",
	    "VLDO", "VBUCK", "VBOOST", "VSTBY", "VSTANDBY", "VCOIN", "VTERM",
	    "PPBUS", "PPDCIN", "PPVIN", "PPVBAT", "PPVSYS", "AVEE", "DVEE", "PVEE",
	};
	for (const char *pfx : kLongPowerPrefixes) {
		if (StartsWith(tok, pfx)) {
			const std::string tail = tok.substr(std::char_traits<char>::length(pfx));
			if (tail.empty() || !IsSignalControlKeyword(tail)) return true;
		}
	}

	// Short 3-letter V-rail prefixes when followed immediately by a digit (e.g. VIO18, VPP25, VTT0, VIN12).
	static const char *const kShortDigitPowerPrefixes[] = {"VPP", "VTT", "VEE", "VIO", "VPH", "VIN"};
	for (const char *pfx : kShortDigitPowerPrefixes) {
		if (StartsWith(tok, pfx) && tok.size() > 3 && std::isdigit(static_cast<unsigned char>(tok[3]))) {
			return true;
		}
	}

	return false;
}

} // namespace

EDuplicateNetKind ClassifyDuplicateNet(const std::string &displayName, const std::string &originalName) {
	const std::string upDisp = ToUpperTrimmed(displayName);
	const std::string upOrig = ToUpperTrimmed(originalName);

	if (upDisp.empty() && upOrig.empty()) return EDuplicateNetKind::Unconnected;
	if (StartsWith(upOrig, "UNCONNECTED") || StartsWith(upDisp, "UNCONNECTED")) {
		return EDuplicateNetKind::Unconnected;
	}

	const std::string &up = upDisp.empty() ? upOrig : upDisp;
	if (up == "NC" || up == "N/C" || up == "N.C." || up == "DNC" ||
	    up == "NO_CONNECT" || up == "NOCONNECT") {
		return EDuplicateNetKind::NoConnect;
	}

	const std::vector<std::string> tokens = SplitTokens(up);
	if (tokens.empty()) return EDuplicateNetKind::Signal;

	// Nets ending in control/switching/sense suffixes (e.g. 1V8_EN, 3V3_PG, VDD_FB,
	// VDD_SW, NVVDD_PWM1, GND_SENSE, PWR_BTN) are signals, not shared power/ground rails.
	if (HasSignalControlSuffix(tokens)) return EDuplicateNetKind::Signal;

	// Ground check
	for (const auto &tok : tokens) {
		const std::string clean = StripTrailingPolarityMarks(tok);
		if (clean.find("GND") != std::string::npos ||
		    clean.find("GROUND") != std::string::npos ||
		    clean.find("VSS") != std::string::npos ||
		    clean == "0V" || clean == "EARTH" || clean == "CHASSIS") {
			return EDuplicateNetKind::Ground;
		}
	}

	// Power rail check
	if (tokens.size() == 2 && (tokens[0] == "DC" || tokens[0] == "AC") && tokens[1] == "IN") {
		return EDuplicateNetKind::Power;
	}
	for (const auto &tok : tokens) {
		if (IsVoltageToken(tok) || IsNamedPowerToken(tok)) {
			return EDuplicateNetKind::Power;
		}
	}

	return EDuplicateNetKind::Signal;
}

bool ShouldPreserveNetOnDuplicate(const std::string &displayName, const std::string &originalName) {
	const EDuplicateNetKind kind = ClassifyDuplicateNet(displayName, originalName);
	return kind == EDuplicateNetKind::Ground ||
	       kind == EDuplicateNetKind::Power ||
	       kind == EDuplicateNetKind::NoConnect;
}

const char *DuplicateNetKindBadge(EDuplicateNetKind kind) {
	switch (kind) {
		case EDuplicateNetKind::Ground:    return "GND";
		case EDuplicateNetKind::Power:     return "PWR";
		case EDuplicateNetKind::NoConnect: return "NC";
		default:                           return "";
	}
}

std::string TransformDuplicateNetName(const std::string &netName, const std::string &prefix, const std::string &suffix) {
	return prefix + netName + suffix;
}
