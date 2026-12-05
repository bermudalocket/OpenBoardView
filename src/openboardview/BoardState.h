#pragma once

#include <array>
#include <algorithm>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "ComponentTypes.h"

struct sqlite3;

struct NetVoltageEntry {
	bool  has_expected = false;
	bool  has_actual   = false;
	float expected     = 0.0f;
	float actual       = 0.0f;
};

class BoardState {
private:
	std::string filename;
	sqlite3 *sqldb = nullptr;
	bool initialized = false;
	std::unordered_map<std::string, std::unordered_map<std::string, std::string>> revisionComponentMeasurements;
	std::unordered_map<std::string, std::string> capacitorDielectrics; // keyed by original component name
	std::unordered_map<std::string, double> componentMaxVoltages; // volts, keyed by original component name

	std::unordered_map<std::string, std::string> componentTolerances;
	std::map<std::pair<std::string, std::string>, double> pinMaxVoltages;

	bool Init();
	bool Open(bool create);
	std::string DatabaseFilename() const;

public:
	// original board file name -> user alias
	std::unordered_map<std::string, std::string> netRenames;
	using NetMergeChanges = std::vector<std::pair<std::string, std::string>>;
	std::unordered_map<std::string, std::string> netMergeSurvivors; // absorbed original -> survivor original
	bool SaveNetRename(const std::string &original, const std::string &alias, const NetMergeChanges &merges);
	std::unordered_map<std::string, std::string> componentRenames;
	struct ICDetails { std::string name; std::string topMark; };
	std::unordered_map<std::string, ICDetails> componentICDetails;
	struct ComponentSource { std::string manufacturer; std::string partNumber; };
	std::unordered_map<std::string, ComponentSource> componentSources;

	// original component name -> measurement value (e.g. "10k", "100nF")
	std::unordered_map<std::string, std::string> componentMeasurements;
	size_t measurementVersion = 0;

	struct TransistorDetails {
		static const char kPreBiasedBJT[];
		std::string subtype;
		std::string r1;
		std::string r2;
		bool IsPreBiasedBJT() const;
		const char *SubtypeLabel() const;
	};
	std::unordered_map<std::string, TransistorDetails> transistorDetails; // keyed by original component name

	// original component name -> user-assigned type override (takes precedence over ClassifyByRefdes)
	std::unordered_map<std::string, EComponentType> componentTypes;
	std::vector<std::pair<std::string, std::string>> componentMerges; // survivor original -> absorbed original

	struct TestPadSplit {
		std::string source, detached, pin;
		float x, y, radius;
		// Position of the retained pad before applying the source's translation.
		float retainedX, retainedY;
	};
	std::unordered_map<std::string, TestPadSplit> testPadSplits;
	bool SetTestPadSplit(const TestPadSplit &split, bool enabled);

	// original net name -> voltage entry (expected / actual)
	std::unordered_map<std::string, NetVoltageEntry> netVoltages;

	// Named board revisions and the selected revision for this board. An empty
	// activeRevision means the combined/all-revisions view.
	std::vector<std::string> revisions;
	std::string activeRevision;
	enum RevisionComponentState { kRevisionDefault = 0, kRevisionPopulated = 1, kRevisionEmpty = 2, kRevisionAbsent = 3, COPPER_BYPASSED = 4 };
	std::unordered_map<std::string, int> boardComponentStates;
	int GetComponentState(const std::string &original, const std::string &revision) const;
	std::unordered_map<std::string, int> revisionComponentStates;
	static std::string RevisionComponentKey(const std::string &revision, const std::string &component);
	bool AddRevision(const std::string &revision);
	bool RemoveRevision(std::string revision);
	bool SetActiveRevision(const std::string &revision);
	bool SetRevisionComponentState(const std::string &revision, const std::string &component, int state);
	bool RemoveRevisionComponentState(const std::string &revision, const std::string &component);
	int GetRevisionComponentState(const std::string &revision, const std::string &component) const;

	// set of "component_original:pin_number" keys for per-pin DNP
	std::unordered_set<std::string> pinEmpty;

	enum TestPadOutline { kDefaultTestPadOutline = -1, kTestPadOutlineCircle = 0, kTestPadOutlineSquare = 1 };
	std::unordered_map<std::string, TestPadOutline> testPadOutlines; // original component name
	std::unordered_map<std::string, TestPadOutline> legacyTestPadShapes; // original component:original pin

	// set of "component_original:pin_number" keys for pins the user has permanently deleted
	std::unordered_set<std::string> pinDeleted;

	// original pin number -> user alias; key format: "comp_original:pin_original_number"
	std::unordered_map<std::string, std::string> pinRenames;

	// per-pin function/ball label (e.g. "EN", "MODE") shown alongside the pin number and net
	// name when the owning IC (or one of its pins) is selected; key format:
	// "comp_original:pin_original_number"
	std::unordered_map<std::string, std::string> pinFunctions;
	std::unordered_map<std::string, std::string> componentDatasheets;
	std::unordered_map<std::string, std::string> datasheetPinDescriptions;

	struct ComponentOffset { float dx = 0.f; float dy = 0.f; float angle = 0.f; };
	struct ComponentSize {
		float w = 0.f;
		float h = 0.f;
		bool outlineOnly = false;
		float pinScale = 1.f; // Radius multiplier for resized repair outlines.
	};
	std::unordered_map<std::string, ComponentSize> componentSizes;
	std::unordered_map<std::string, std::unordered_map<std::string, int>> alignedPinEdges;
	std::unordered_map<std::string, std::string> componentPackages;
	// user-applied position/rotation keyed by original component name
	std::unordered_map<std::string, ComponentOffset> componentOffsets;

	// per-pin net override: key = "comp_original:pin_original_number", value = target net original_name
	std::unordered_map<std::string, std::string> pinNets;

	// last saved pan/zoom/rotation for this board
	struct ViewState { bool valid = false; float scale = 1.f; float dx = 0.f; float dy = 0.f; int rotation = 0; int side = 0; };
	ViewState viewState;

	// original component names highlighted at last close, and "comp_original:pin_original_number"
	// of the single selected pin, if any
	std::unordered_set<std::string> selectedComponents;
	std::string selectedPin;

	// components added by the user that don't exist in the board file
	struct UserComponent {
		std::string name;
		float x = 0.f, y = 0.f;
		float w = 80.f, h = 40.f;
		int side = 0; // 0 = Top, 1 = Bottom
		std::string revision; // empty means present on all revisions
	};
	std::vector<UserComponent> userComponents;

	void SetFilename(const std::string &f);
	bool Load();
	bool Close();

	bool SetNetRename(const std::string &original, const std::string &alias);
	bool SetComponentRename(const std::string &original, const std::string &alias);
	bool SetComponentICDetails(const std::string &original, const std::string &name, const std::string &top_mark);
	bool RemoveComponentICDetails(const std::string &original);
	bool SetComponentSource(const std::string &original, const ComponentSource &source);
	bool RemoveNetRename(const std::string &original);
	bool RemoveComponentRename(const std::string &original);

	bool SetComponentMeasurement(const std::string &original, const std::string &value);
	bool SetComponentMeasurement(const std::string &original, const std::string &value, const std::string &revision);
	bool RemoveComponentMeasurement(const std::string &original);
	const std::string &GetAssignedComponentMeasurement(const std::string &original, const std::string &revision) const;
	const std::string &GetComponentMeasurement(const std::string &original) const;
	TransistorDetails GetTransistorDetails(const std::string &original) const;
	bool SetTransistorDetails(const std::string &original, const TransistorDetails &details);
	const std::string &GetCapacitorDielectric(const std::string &original) const;
	bool SetCapacitorDielectric(const std::string &original, const std::string &dielectric);
	double GetComponentMaxVoltage(const std::string &original) const;
	bool SetComponentMaxVoltage(const std::string &original, double volts);
	const std::string &GetComponentTolerance(const std::string &original) const;
	bool SetComponentTolerance(const std::string &original, const std::string &tolerance);
	double GetPinMaxVoltage(const std::string &component, const std::string &number) const;
	bool SetPinMaxVoltage(const std::string &component, const std::string &number, double volts);

	bool SetComponentIdentity(const std::string &original, const std::string &alias, bool rename,
	                          EComponentType type, bool reclassify, const std::string &revision,
	                          const std::string *value);
	bool SetComponentType(const std::string &original, EComponentType type);
	bool RemoveComponentType(const std::string &original);
	bool SetComponentMerge(const std::string &survivor, const std::string &absorbed);
	bool RemoveComponentMerge(const std::string &survivor, const std::string &absorbed);

	bool SetNetVoltage(const std::string &original, bool set_expected, float expected, bool set_actual, float actual);
	bool RemoveNetVoltage(const std::string &original);

	bool SetBoardComponentState(const std::string &original, int state);

	bool SetPinEmpty(const std::string &comp_original, const std::string &pin_number);
	bool RemovePinEmpty(const std::string &comp_original, const std::string &pin_number);
	bool SetTestPadOutline(const std::string &original, TestPadOutline shape);

	bool SetPinDeleted(const std::string &comp_original, const std::string &pin_number);
	bool RemovePinDeleted(const std::string &comp_original, const std::string &pin_number);

	bool SetPinRename(const std::string &comp_original, const std::string &pin_original, const std::string &alias);
	bool RemovePinRename(const std::string &comp_original, const std::string &pin_original);

	bool SetPinFunction(const std::string &comp_original, const std::string &pin_original, const std::string &function);
	bool RemovePinFunction(const std::string &comp_original, const std::string &pin_original);
	bool SetComponentDatasheet(const std::string &comp_original, const std::string &path);
	bool SetDatasheetPinDescription(const std::string &comp_original, const std::string &pin_original, const std::string &description);

	bool SetComponentOffset(const std::string &comp_original, const ComponentOffset &offset, float pivotX, float pivotY);
	bool SetComponentSize(const std::string &comp_original, const ComponentSize &size);
	bool RemoveComponentSize(const std::string &comp_original);
	bool SetAlignedPinEdges(const std::string &component, const std::array<std::string, 2> &pins,
	                        const std::array<int, 2> &edges);
	bool SetComponentPackage(const std::string &comp_original, const std::string &package);
	bool RemoveComponentOffset(const std::string &comp_original);

	bool SetPinNet(const std::string &comp_original, const std::string &pin_original, const std::string &net_name);
	bool RemovePinNet(const std::string &comp_original, const std::string &pin_original);

	bool SetViewState(float scale, float dx, float dy, int rotation, int side);
	bool SetSelection(const std::unordered_set<std::string> &components, const std::string &pin);

	bool AddUserComponent(const UserComponent &uc);

	struct UserBGA {
		std::string name;
		float x = 0.f, y = 0.f;
		int   rows  = 4,   cols  = 4;
		float pitch = 20.f, ball_d = 10.f;
		int side = 0;
		// Margin from the outermost ball's center to the package body edge, on each side.
		float padding = 20.f;
		std::string revision; // empty means present on all revisions
	};
	std::vector<UserBGA> userBGAs;

	// Pads manually added to user-placed (non-BGA) components
	struct UserComponentPin {
		std::string comp_name;
		std::string number;
		float x = 0.f, y = 0.f;
		float diameter = 10.f;
	};
	std::vector<UserComponentPin> userComponentPins;
	bool CreateUserComponent(const UserComponent &uc, const std::vector<UserComponentPin> &pads,
	                         EComponentType type = kComponentTypeCount);
	bool CreateUserBGA(const UserBGA &bga, const std::vector<UserComponentPin> &pads);
	bool RemoveUserComponentWithPins(const std::string &name, bool bga = false);
	bool SaveUserPadSnapshot(const std::string &name, const std::vector<UserComponentPin> &pads);
	bool AddUserComponentPin(const UserComponentPin &p);
	bool RemoveUserComponentPin(const std::string &comp_name, const std::string &number);
	bool RemoveAllUserComponentPins(const std::string &comp_name);
};
