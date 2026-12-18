#pragma once

#include <cstring>
#include <cctype>
#include <string>

enum EComponentType : int {
	kComponentTypeUnknown = 0,
	kComponentTypeDummy,
	kComponentTypeTestPad,
	kComponentTypeResistor,
	kComponentTypeCapacitor,
	kComponentTypeInductor,
	kComponentTypeIC,
	kComponentTypeConnector,
	kComponentTypeFuse,
	kComponentTypeEMIFilter,
	kComponentTypeCrystal,
	kComponentTypeDiode,
	kComponentTypeTransistor,
	kComponentTypeJellyBean,
	// Keep new values after the original types: their integer values are stored in SQLite.
	kComponentTypeSchottkyDiode,
	kComponentTypeZenerDiode,
	kComponentTypeTVSDiode,
	kComponentTypePhotodiode,
	kComponentTypeVaractorDiode,
	kComponentTypePINDiode,
	kComponentTypeLED,
	kComponentTypeRFInductor,
	kComponentTypeFerriteBead,
	kComponentTypeDiplexer,
	kComponentTypeFilterFerriteBead,
	kComponentTypeRFChoke,
	kComponentTypeCount
};

inline bool IsFilterType(EComponentType type) {
	return type == kComponentTypeEMIFilter || type == kComponentTypeDiplexer ||
	       type == kComponentTypeFilterFerriteBead || type == kComponentTypeRFChoke;
}

inline bool IsInductorType(EComponentType type) {
	return type == kComponentTypeInductor || type == kComponentTypeRFInductor ||
	       type == kComponentTypeFerriteBead;
}

inline bool SupportsTolerance(EComponentType type) {
	return type == kComponentTypeResistor || type == kComponentTypeCapacitor ||
	       IsInductorType(type) || IsFilterType(type);
}

inline bool SupportsMaxVoltageRating(EComponentType type) {
	return SupportsTolerance(type) || type == kComponentTypeFuse ||
	       type == kComponentTypeCrystal || type == kComponentTypeTransistor;
}

inline bool IsDiodeType(EComponentType type) {
	return type == kComponentTypeDiode || type == kComponentTypeSchottkyDiode ||
	       type == kComponentTypeZenerDiode || type == kComponentTypeTVSDiode ||
	       type == kComponentTypePhotodiode ||
	       type == kComponentTypeVaractorDiode || type == kComponentTypePINDiode ||
	       type == kComponentTypeLED;
}

inline bool SupportsComponentValue(EComponentType type) {
	return type != kComponentTypeDummy && type != kComponentTypeTestPad && type != kComponentTypeConnector &&
	       type != kComponentTypeTransistor && !IsDiodeType(type) && !IsFilterType(type);
}

struct ComponentTypeEntry {
	EComponentType type;
	const char*    displayName;
	const char*    refdesPrefix; // "" = no REFDES prefix; table ordered longest-first
};

extern const ComponentTypeEntry kComponentTypeTable[];
extern const int                kComponentTypeTableCount;

// Returns the type whose refdesPrefix is a case-insensitive prefix of name,
// using the longest matching prefix. Returns kComponentTypeUnknown if none match.
EComponentType ClassifyByRefdes(const std::string &name);

// Returns the table entry for the given type.
const ComponentTypeEntry &GetTypeEntry(EComponentType type);

const char *DiodeTypeLabel(EComponentType type);
// Index for the viewer's two-terminal diode symbol. A non-diode has no direction.
int DiodeAnodeIndex(EComponentType type, const std::string &value);
