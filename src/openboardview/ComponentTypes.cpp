#include "ComponentTypes.h"
#include <SDL_stdinc.h>

// Ordered longest-prefix-first so ClassifyByRefdes finds the most specific match.
// Single-char entries must come after any multi-char entry sharing that first character
// (e.g. "FL" before "F", "TP" before a bare "T", "CN" before "C", "LED" before "L").
const ComponentTypeEntry kComponentTypeTable[] = {
	{ kComponentTypeDummy,      "Dummy",      "..."  },
	{ kComponentTypeLED,        "LED",        "LED"  },
	{ kComponentTypeEMIFilter,  "EMI filter", "FL"   },
	{ kComponentTypeFerriteBead, "Ferrite bead", "FB" },
	{ kComponentTypeTestPad,    "Test Pad",   "TP"   },
	{ kComponentTypeConnector,  "Connector",  "CN"   },
	{ kComponentTypeResistor,   "Resistor",   "R"    },
	{ kComponentTypeCapacitor,  "Capacitor",  "C"    },
	{ kComponentTypeInductor,   "Inductor",   "L"    },
	{ kComponentTypeRFInductor, "RF inductor", ""    },
	{ kComponentTypeIC,         "IC",         "U"    },
	{ kComponentTypeConnector,  "Connector",  "J"    },
	{ kComponentTypeFuse,       "Fuse",       "F"    },
	{ kComponentTypeCrystal,    "Crystal",    "Y"    },
	{ kComponentTypeDiode,      "Diode",      "D"    },
	{ kComponentTypeZenerDiode, "Zener diode", "Z"   },
	{ kComponentTypeTransistor, "Transistor", "Q"    },
	{ kComponentTypeJellyBean,  "Jellybean",  ""     },
	{ kComponentTypeSchottkyDiode, "Schottky diode", "" },
	{ kComponentTypeTVSDiode, "TVS diode", "" },
	{ kComponentTypePhotodiode, "Photodiode", "" },
	{ kComponentTypeVaractorDiode, "Varactor diode", "" },
	{ kComponentTypePINDiode, "PIN diode", "" },
	{ kComponentTypeDiplexer, "Diplexer", "" },
	{ kComponentTypeFilterFerriteBead, "FL ferrite bead", "" },
	{ kComponentTypeRFChoke, "RF choke", "" },
	{ kComponentTypeUnknown,    "Unknown",    ""     },
};

const int kComponentTypeTableCount = (int)(sizeof(kComponentTypeTable) / sizeof(kComponentTypeTable[0]));

EComponentType ClassifyByRefdes(const std::string &name) {
	for (int i = 0; i < kComponentTypeTableCount; i++) {
		const char *pfx  = kComponentTypeTable[i].refdesPrefix;
		size_t      plen = strlen(pfx);
		if (plen == 0 || name.size() < plen) continue;
		bool ok = true;
		for (size_t j = 0; j < plen; j++) {
			if (toupper((unsigned char)name[j]) != (unsigned char)pfx[j]) {
				ok = false;
				break;
			}
		}
		if (ok) return kComponentTypeTable[i].type;
	}
	return kComponentTypeUnknown;
}

const ComponentTypeEntry &GetTypeEntry(EComponentType type) {
	for (int i = 0; i < kComponentTypeTableCount; i++) {
		if (kComponentTypeTable[i].type == type) return kComponentTypeTable[i];
	}
	return kComponentTypeTable[kComponentTypeTableCount - 1]; // Unknown
}

const char *DiodeTypeLabel(EComponentType type) {
	switch (type) {
		case kComponentTypeSchottkyDiode: return "Schottky";
		case kComponentTypeZenerDiode: return "Zener";
		case kComponentTypeTVSDiode: return "TVS";
		case kComponentTypePhotodiode: return "Photodiode";
		case kComponentTypeVaractorDiode: return "Varactor";
		case kComponentTypePINDiode: return "PIN";
		case kComponentTypeLED: return "LED";
		case kComponentTypeDiode: return "Silicon";
		default: return nullptr;
	}
}

int DiodeAnodeIndex(EComponentType type, const std::string &value) {
	if (!IsDiodeType(type)) return -1;
	// Quick Edit stores "diode" to reverse the default first-pin-to-second-pin direction.
	return SDL_strcasecmp(value.c_str(), "diode") == 0 ? 1 : 0;
}
