#pragma once

#include <array>
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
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
	struct SQLiteHandle {
		sqlite3 *ptr = nullptr;
		SQLiteHandle() = default;
		~SQLiteHandle();
		SQLiteHandle(const SQLiteHandle &) = delete;
		SQLiteHandle &operator=(const SQLiteHandle &) = delete;
		SQLiteHandle(SQLiteHandle &&other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
		SQLiteHandle &operator=(SQLiteHandle &&other) noexcept {
			if (this != &other) {
				Reset();
				ptr = other.ptr;
				other.ptr = nullptr;
			}
			return *this;
		}
		bool Reset();
		operator sqlite3 *() const noexcept { return ptr; }
		explicit operator bool() const noexcept { return ptr != nullptr; }
		sqlite3 **Out() noexcept {
			Reset();
			return &ptr;
		}
	};

	std::string filename;
	SQLiteHandle sqldb;
	bool initialized = false;
	bool readOnly = false;
	std::unordered_map<std::string, std::unordered_set<std::string>> hiddenComponentsByRevision;
	std::unordered_map<std::string, std::unordered_map<std::string, std::string>> revisionComponentMeasurements;
	std::unordered_map<std::string, std::string> capacitorDielectrics; // keyed by original component name
	std::unordered_map<std::string, double> componentMaxVoltages; // volts, keyed by original component name

	std::unordered_map<std::string, std::string> componentTolerances;
	std::map<std::pair<std::string, std::string>, double> pinMaxVoltages;

	bool Init();
	bool Open(bool create);
	bool InitBOM();
	bool InitAnnotations();
	bool LoadBOM();
	bool LoadDaughterboardOutlines();
	bool LoadReferenceShapes();
	void ClearLoadedState();
	bool PurgeComponentMetadata(const std::string &original);

public:
	BoardState() = default;
	~BoardState() = default;
	BoardState(const BoardState &) = delete;
	BoardState &operator=(const BoardState &) = delete;
	BoardState(BoardState &&) noexcept = default;
	BoardState &operator=(BoardState &&) noexcept = default;

	sqlite3 *Database() const { return sqldb; }
	sqlite3 *EnsureDatabase(bool create);
	bool IsReadOnly() const { return readOnly; }

	static std::string DatabaseFilename(const std::string &filename);

	struct OutlineVertex { float x, y; };
	using DaughterboardOutline = std::vector<OutlineVertex>;
	std::map<int64_t, DaughterboardOutline> daughterboardOutlines;
	bool SaveDaughterboardOutline(int64_t &id, const DaughterboardOutline &outline);
	bool DeleteDaughterboardOutline(int64_t id);

	struct BoardOutlineBounds {
		bool valid = false;
		float minX = 0.f;
		float minY = 0.f;
		float maxX = 0.f;
		float maxY = 0.f;
		float Width() const { return maxX - minX; }
		float Height() const { return maxY - minY; }
		bool IsValid() const;
		bool operator==(const BoardOutlineBounds &other) const;
		bool operator!=(const BoardOutlineBounds &other) const { return !(*this == other); }
		std::pair<float, float> MapPoint(float x, float y, const BoardOutlineBounds &target) const;
		static BoardOutlineBounds Anchored(const BoardOutlineBounds &current, float newWidth, float newHeight,
		                                   int anchorX, int anchorY);
		static BoardOutlineBounds EdgeAdjusted(const BoardOutlineBounds &current, float leftDelta, float rightDelta,
		                                       float bottomDelta, float topDelta);
	};
	BoardOutlineBounds boardOutlineBounds;
	bool SetBoardOutlineBounds(const BoardOutlineBounds &bounds);
	bool ClearBoardOutlineBounds();

	struct ReferenceShape {
		float x = 0, y = 0, width = 0, height = 0;
		int side = 0;
		bool ellipse = false;
	};
	std::map<int64_t, ReferenceShape> referenceShapes;
	bool SaveReferenceShape(int64_t &id, const ReferenceShape &shape);
	bool DeleteReferenceShape(int64_t id);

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
		static const char kPreBiasedBJTNPN[];
		static const char kPreBiasedBJTPNP[];
		std::string subtype;
		std::string r1;
		std::string r2;
		bool IsPreBiasedBJT() const;
		const char *SubtypeLabel() const;
	};
	std::unordered_map<std::string, TransistorDetails> transistorDetails; // keyed by original component name

	struct PartMetadata {
		ComponentSource source;
		ICDetails identification;
		TransistorDetails transistor;
		std::string value, tolerance, dielectric, package, datasheet;
		double maxVoltage = 0.0;
	};
	struct PartPinMetadata {
		std::string function, description;
		double maxVoltage = 0.0;
	};
	struct BOMPart {
		std::string reference;
		EComponentType type = kComponentTypeUnknown;
		PartMetadata metadata;
		std::map<std::string, PartPinMetadata> pins;
		long long id = 0;
	};
	// Stable pin keys are pairs of original owner and original pin number.
	using PartPinEdits = std::map<std::pair<std::string, std::string>, PartPinMetadata>;
	std::vector<BOMPart> bomParts;
	PartMetadata GetPartMetadata(const std::string &original, const std::string &revision) const;
	PartPinMetadata GetPartPinMetadata(const std::string &owner, const std::string &number) const;
	bool SaveBOMPart(BOMPart part);
	bool DeleteBOMPart(long long id);
	bool SetPartMetadata(const std::string &original, const std::string &revision, EComponentType typeOverride,
	                     const PartMetadata &metadata, const PartPinEdits &pins);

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

	// original net name -> packed ABGR (ImU32) custom color
	std::unordered_map<std::string, uint32_t> netColors;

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
	bool IsComponentPresentInActiveRevision(const std::string &original, const std::string &componentRevision) const;
	bool IsComponentHidden(const std::string &original) const;
	bool IsComponentHidden(const std::string &original, const std::string &revision) const;
	bool SetComponentHidden(const std::string &original, const std::map<std::string, bool> &changes);
	// Called for a component already present and undimmed on the active revision.
	bool VisibleComponentIsRevisionOnly(const std::string &original, const std::string &componentRevision) const;
	bool SetComponentHidden(const std::string &revision, const std::string &original, bool hidden);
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
	std::unordered_set<std::string> deletedComponents;
	bool SetComponentDeleted(const std::string &original, bool deleted);

	// original pin number -> user alias; key format: "comp_original:pin_original_number"
	std::unordered_map<std::string, std::string> pinRenames;

	// per-pin function/ball label (e.g. "EN", "MODE") shown alongside the pin number and net
	// name when the owning IC (or one of its pins) is selected; key format:
	// "comp_original:pin_original_number"
	std::unordered_map<std::string, std::string> pinFunctions;
	std::unordered_map<std::string, std::string> componentDatasheets;
	std::unordered_map<std::string, std::string> datasheetPinDescriptions;

	// Reflect the original board X coordinate about the footprint pivot before rotating.
	struct ComponentOffset {
		float dx = 0.f, dy = 0.f, angle = 0.f;
		bool mirrored = false;
		bool IsIdentity() const { return dx == 0.f && dy == 0.f && angle == 0.f && !mirrored; }
	};
	struct ComponentSize {
		float w = 0.f;
		float h = 0.f;
		bool outlineOnly = false;
		float pinScale = 1.f; // Radius multiplier for resized repair outlines.
		bool fixedPins = false;
		float pinLayoutW = 0.f, pinLayoutH = 0.f; // Size used by the last resize that affected pins.
	};
	std::unordered_map<std::string, ComponentSize> componentSizes;
	struct PinAlignment {
		// Legacy two-terminal layouts use edges 0..3. Fitted pads use local
		// coordinates and a radius relative to the shorter footprint dimension.
		enum { None = -1, Fitted = 4 };
		int edge = None;
		float u = 0.f, v = 0.f, radius = 0.f;
	};
	using PinAlignments = std::unordered_map<std::string, PinAlignment>;
	std::unordered_map<std::string, PinAlignments> pinAlignments;
	std::unordered_map<std::string, std::string> componentPackages;
	// user-applied position/rotation keyed by original component name
	std::unordered_map<std::string, ComponentOffset> componentOffsets;
	// Transforms made after a merge pivot around the assembled footprint.
	std::unordered_map<std::string, ComponentOffset> mergedComponentOffsets;
	ComponentOffset GetFootprintOffset(const std::string &original) const;

	// per-pin net override: key = "comp_original:pin_original_number", value = target net original_name
	std::unordered_map<std::string, std::string> pinNets;
	std::unordered_map<std::string, std::unordered_map<std::string, std::string>> revisionPinNets;
	std::string GetRevisionPinNet(const std::string &revision, const std::string &pinKey) const;
	bool SetRevisionPinNet(const std::string &revision, const std::string &pinKey, const std::string &net);

	using PadIdentity = std::pair<std::string, std::string>; // original owner and pin number
	using PadConnection = std::pair<PadIdentity, PadIdentity>;
	std::set<PadConnection> padConnections; // temporary links only
	std::map<PadConnection, std::string> resolvedPadConnections; // original net at resolution
	bool SetPadConnection(PadConnection connection, bool enabled, const std::string &resolvedNet = {});
	bool SetPadResolution(const PadConnection &connection, const std::string &net,
	                      const std::array<std::string, 2> &previousOverrides);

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
	bool SetComponentMerge(const std::string &survivor, const std::string &absorbed, const ComponentOffset &offset);
	bool RemoveComponentMerge(const std::string &survivor, const std::string &absorbed);

	bool SetNetVoltage(const std::string &original, bool set_expected, float expected, bool set_actual, float actual);
	bool RemoveNetVoltage(const std::string &original);

	bool SetNetColor(const std::string &original, uint32_t color);
	bool RemoveNetColor(const std::string &original);
	// Applies a batch of net color changes atomically; color == 0 removes the custom color.
	bool SetNetColorsBatch(const std::vector<std::pair<std::string, uint32_t>> &changes);

	bool SetBoardComponentState(const std::string &original, int state);

	bool SetPinEmpty(const std::string &comp_original, const std::string &pin_number);
	bool RemovePinEmpty(const std::string &comp_original, const std::string &pin_number);
	bool SetTestPadOutline(const std::string &original, TestPadOutline shape);

	bool SetPinDeleted(const std::string &comp_original, const std::string &pin_number);
	bool RemovePinDeleted(const std::string &comp_original, const std::string &pin_number);

	bool SetPinRename(const std::string &comp_original, const std::string &pin_original, const std::string &alias);
	bool SetPinRenames(const std::unordered_map<std::string, std::string> &aliases);
	bool RemovePinRename(const std::string &comp_original, const std::string &pin_original);

	bool SetPinFunction(const std::string &comp_original, const std::string &pin_original, const std::string &function);
	bool RemovePinFunction(const std::string &comp_original, const std::string &pin_original);
	bool SetComponentDatasheet(const std::string &comp_original, const std::string &path);
	bool SetDatasheetPinDescription(const std::string &comp_original, const std::string &pin_original, const std::string &description);

	bool SetComponentOffset(const std::string &comp_original, const ComponentOffset &offset, float pivotX, float pivotY);
	bool SetComponentSize(const std::string &comp_original, const ComponentSize &size);
	bool RemoveComponentSize(const std::string &comp_original);
	bool SetPinAlignments(const std::string &component, const PinAlignments &alignments,
	                      const std::unordered_map<std::string, std::string> &pinAliases);
	bool SetComponentPackage(const std::string &comp_original, const std::string &package);

	bool SetPinNet(const std::string &comp_original, const std::string &pin_original, const std::string &net_name);
	bool RemovePinNet(const std::string &comp_original, const std::string &pin_original);

	struct PinMetadataBatch {
		std::unordered_map<std::string, std::string> renames;   // "comp:pin" -> alias
		std::unordered_map<std::string, std::string> functions; // "comp:pin" -> function
		std::unordered_map<std::string, std::string> nets;      // "comp:pin" -> net original name
		bool empty() const { return renames.empty() && functions.empty() && nets.empty(); }
	};
	bool SetComponentPinMetadata(const PinMetadataBatch &batch);
	bool ClearComponentPinMetadata(const std::string &comp_original);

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
	                         EComponentType type = kComponentTypeCount, bool clearStaleMetadata = false);
	bool CreateUserBGA(const UserBGA &bga, const std::vector<UserComponentPin> &pads);
	bool RemoveUserComponentWithPins(const std::string &name, bool bga = false);
	bool SaveUserPadSnapshot(const std::string &name, const std::vector<UserComponentPin> &pads);
	bool ReplaceUserComponentPins(const std::string &comp_name, const std::vector<UserComponentPin> &pads);
	bool UpsertUserComponentPins(const std::vector<UserComponentPin> &pads);
	bool RemoveUserComponentPins(const std::string &comp_name, const std::vector<std::string> &numbers);
	bool AddUserComponentPin(const UserComponentPin &p);
	bool RemoveUserComponentPin(const std::string &comp_name, const std::string &number);
	bool RemoveAllUserComponentPins(const std::string &comp_name);
};
