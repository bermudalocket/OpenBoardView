#pragma once

#include "Board.h"
#include "ComponentSnap.h"
#include "NetList.h"
#include "PartList.h"
#include "Searcher.h"
#include "SpellCorrector.h"
#include "annotations.h"
#include "BoardState.h"
#include "confparse.h"
#include "history.h"
#include "imgui/imgui.h"
#include "UI/Keyboard/KeyBindings.h"
#include "GUI/Config.h"
#include "GUI/ColorScheme.h"
#include "GUI/Help/About.h"
#include "GUI/Help/Controls.h"
#include "GUI/Preferences/Color.h"
#include "GUI/Preferences/Keyboard.h"
#include "GUI/Preferences/Program.h"
#include "GUI/BackgroundImage.h"
#include "GUI/Preferences/BoardSettings/BoardSettings.h"
#include "PDFBridge/PDFBridge.h"
#include "PDFBridge/PDFBridgeEvince.h"
#include "PDFBridge/PDFBridgeSumatra.h"
#include "PDFBridge/PDFFile.h"
#include <cstdint>
#include <deque>
#include <functional>
#include <iosfwd>
#include <string>
#include <unordered_map>
#include <vector>

struct KiCadExportDialog;
struct BRDPart;
class BRDFile;

struct BitVec {
	uint32_t *m_bits;
	// length of the BitVec in bits
	uint32_t m_size;

	~BitVec();
	void Resize(uint32_t new_size);

	bool operator[](uint32_t index) {
		return 0 != (m_bits[index >> 5] & (1u << (index & 0x1f)));
	}

	void Set(uint32_t index, bool val) {
		uint32_t &slot = m_bits[index >> 5];
		uint32_t bit   = (1u << (index & 0x1f));
		slot &= ~bit;
		if (val) {
			slot |= bit;
		}
	}

	void Clear() {
		uint32_t num_ints = m_size >> 5;
		for (uint32_t i = 0; i < num_ints; i++) {
			m_bits[i] = 0;
		}
	}
};

// enum DrawChannel { kChannelImages = 0, kChannelFill, kChannelPolylines = 1, kChannelPins = 2, kChannelText = 3,
// kChannelAnnotations = 4, NUM_DRAW_CHANNELS = 5 };
enum DrawChannel {
	kChannelImages = 0,
	kChannelFill,
	kChannelPolylines,
	kChannelPins,
	kChannelText,
	kChannelAnnotations,
	NUM_DRAW_CHANNELS
};

enum FlipModes { flipModeVP = 0, flipModeMP = 1, NUM_FLIP_MODES };

struct BoardView {
	std::unique_ptr<BRDFileBase> m_file;
	std::unique_ptr<Board> m_board;
	BackgroundImage backgroundImage{m_current_side};

	Confparse obvconfig;
	FHistory fhistory;
	Searcher searcher;
	SpellCorrector scnets;
	SpellCorrector scparts;
	KeyBindings keybindings;
	Config config;
	Preferences::Program programPreferences{keybindings, obvconfig, config, *this};
	Preferences::Color colorPreferences{keybindings, obvconfig, m_colors};
	Preferences::Keyboard keyboardPreferences{keybindings, obvconfig};

	Help::About helpAbout{keybindings};
	Help::Controls helpControls{keybindings};

#ifdef ENABLE_PDFBRIDGE_EVINCE
	PDFBridgeEvince pdfBridge;
#elif defined(_WIN32)
	PDFBridgeSumatra &pdfBridge = PDFBridgeSumatra::GetInstance(obvconfig);
#else
	PDFBridge pdfBridge; // Dummy implementation
#endif
	PDFFile pdfFile{pdfBridge};

	Preferences::BoardSettings boardSettings{keybindings, backgroundImage, pdfFile};

	bool debug                   = false;
	int history_file_has_changed = 0;
	bool boardMinMaxDone      = false;

	bool reloadConfig  = false;
	bool reloadFonts  = false;
	int pinBlank       = 0;

	int ConfigParse(void);
	void CenterView(void);
	void Pan(int direction, int amount);
	void Zoom(float osd_x, float osd_y, float zoom);
	void Mirror(void);
	void DrawDiamond(ImDrawList *draw, ImVec2 c, double r, uint32_t color);
	void DrawHex(ImDrawList *draw, ImVec2 c, double r, uint32_t color);
	void DrawBox(ImDrawList *draw, ImVec2 c, double r, uint32_t color);
	struct SearchPreview {
		std::string query;
		SearchMode mode = SearchMode::Sub;
		bool components = false, nets = false, details = false;
		size_t partVersion = 0, netVersion = 0, detailsVersion = 0;
		SharedVector<Component> parts;
		SharedVector<Net> networks;
		std::vector<std::string> suggestedParts, suggestedNets;

		bool HasMatches() const { return !parts.empty() || !networks.empty(); }
	};
	std::array<SearchPreview, 3> m_searchPreviews;
	size_t m_searchDetailsVersion = 0;
	const SearchPreview &UpdateSearchPreview(int column);
	template <class T>
	bool ShowSearchResults(const std::vector<T> &results, char *search, size_t limit,
	                       void (BoardView::*onSelect)(const char *));
	void SearchColumnGenerate(const std::string &title, const SearchPreview &results, char *search);
	void Preferences(void);
	bool AnyItemVisible(void);
	void ThemeSetStyle(const char *name);

	void CenterZoomNet(const Net &net, bool selectParts);

	void CenterZoomSearchResults(void);
	int EPCCheck(void);
	void OutlineGenFillDraw(ImDrawList *draw, int ydelta, double thickness);

	/* Context menu, sql stuff */
	Annotations m_annotations;
	BoardState m_boardState;
	struct ComponentTextEditor {
		std::pair<std::string, std::string> target;
		std::string draft;
		std::string saved;
		const char *error = nullptr;
		void Sync(const std::pair<std::string, std::string> &key, const std::string &value) {
			if (target == key && saved == value) return;
			target = key;
			draft = saved = value;
			error = nullptr;
		}
	};
	struct ComponentPropertyEditors {
		std::string transistorOriginal;
		BoardState::TransistorDetails transistorDraft, transistorSaved;
		bool editingCustomTransistorSubtype = false;
		bool transistorSaveFailed = false;
		ComponentTextEditor capacitorDielectric, tolerance, maxVoltage;
	};
	struct ContextMenuState {
		ImVec2 position;
		char annotationBuffer[10240] = {};
		char newAnnotationBuffer[10240] = {};
		char pinNetDraft[256] = {};
		BoardState::PadIdentity resolvingPeer;
		std::string resolutionNet, resolutionError;
		bool pinNetForRevision = true;
		bool pinNetSaveFailed = false;
		std::string pin;
		std::string pinNumber;
		std::string pinOriginalNumber;
		std::string pinOwnerOriginal;
		std::string netName;
		ComponentTextEditor pinMaxVoltage;
		Net *net = nullptr;
		std::shared_ptr<Component> component;
		Pin *pinEntity = nullptr;
	};
	enum class ComponentEditorFocus { Default, Name, Value };
	void OpenBoardContextMenu(const ImVec2 &screenPosition);
	void OpenComponentContextMenu(const std::shared_ptr<Component> &component, ComponentEditorFocus focus);
	void ContextMenu(void);
	ContextMenuState m_contextMenu;
	void RenderComponentContextMenu(ContextMenuState &context, const ImVec2 &pos);
	bool RenderComponentProperties(const Component &component, ComponentPropertyEditors &editors, bool sidebar);
	bool RenderTransistorEditor(const Component &component, ComponentPropertyEditors &editors, bool sidebar);
	bool RenderCapacitorEditor(const Component &component, ComponentTextEditor &editor, bool sidebar);
	bool RenderToleranceEditor(const Component &component, ComponentTextEditor &editor, bool sidebar);
	bool RenderMaxVoltageEditor(ComponentTextEditor &editor, const std::string &component,
	    const std::string &pinNumber, const std::string &displayName, bool sidebar = false);
	void BuildComponentOutline(Component &part);
	void PrepareComponentGeometry(const std::shared_ptr<Component> &part);
	BoardState::TestPadOutline TestPadPackageOutline(const Component &part) const;
	float DefaultTestPadOutlineSize(const Component &part) const;
	std::array<ImVec2, 4> ComponentDisplayOutline(const Component &part) const;
	std::pair<float, float> ComponentFootprintSize(const Component &part) const;
	bool ComponentOutlineContains(const Component &part, const ImVec2 &point) const;
	bool ComponentOutlineIsValid(const Component &part) const;
	const char *ComponentGeometryIssue(const Component &part) const;
	ImVec2 ComponentRepairPosition(const Component &part) const;
	bool RebuildComponentOutline(Component &part, float width, float height) const;
	bool DoRepairComponentOutline(const std::shared_ptr<Component> &part, float width, float height);
	float RenderComponentGeometryWarning();
	void ComponentRepairDialog();
	void FocusComponentForRepair(const std::shared_ptr<Component> &part);
	SharedVector<Component> m_componentsWithGeometryIssues;
	std::shared_ptr<Component> m_componentRepairTarget;
	bool m_openComponentRepair = false;
	bool m_componentRepairFailed = false;
	float m_componentRepairWidth = 0.f;
	float m_componentRepairHeight = 0.f;
	void RenderComponentActionsContextMenu(ContextMenuState &context, const ImVec2 &pos);
	void RenderNetContextMenu(ContextMenuState &context);
	void RenderPinContextMenu(ContextMenuState &context);
	void RenderAnnotationContextMenu(ContextMenuState &context, double tx, double ty);
	void RenameDialog(void);
	static std::string NormalizeMeasurement(const std::string &value, EComponentType type);
	bool ChangeComponentValue(const Component &component, const std::string &revision, const std::string &value);
	void ResetComponentEditor(const Component &component);
	void RenderQuickEditDetails(Component &component, ComponentEditorFocus focus);
	void RenderQuickEditValue(Component &component, bool focus);
	void RenderQuickEditFootprint(const std::shared_ptr<Component> &component);
	bool ResizeComponentWithUndo(const std::shared_ptr<Component> &component, const QuickResizeButton &preset);
	bool ChangeQuickEditIdentity(const Component &component, const std::string &name,
	    EComponentType type, const std::string *value = nullptr);
	bool AlignComponentPins(const std::shared_ptr<Component> &comp);
	void RestoreAlignedPins(Component &comp);
	void RestorePinNumbers(Component &comp);
	void RenumberConnector(const std::shared_ptr<Component> &part, bool interleaved);
	ComponentEditorFocus m_componentEditorFocus = ComponentEditorFocus::Default;
	bool m_quickEditAlignPinsFailed = false;
	bool m_quickEditResizeFailed = false;
	std::string m_quickEditName;
	std::string m_quickEditValueRevision;
	std::string m_quickEditValue;
	bool m_quickEditValueSaveFailed = false;
	ComponentPropertyEditors m_quickEditProperties;
	BoardState::ICDetails m_quickEditICDetails;
	bool m_quickEditICDetailsSaveFailed = false;
	void VoltageDialog(void);
	struct NetColorDialogState;
	std::shared_ptr<NetColorDialogState> m_netColorDialog;
	std::vector<std::string> m_selectedNets;
	void SetSelectedNets(const std::vector<std::string> &netOriginals, bool focusLast = false);
	void ToggleSelectedNet(const std::string &netOriginal, bool focusIfAdded = false);
	bool IsNetSelected(const std::string &netOriginal) const;
	void SyncSelectedNetHighlights(bool clearParts = false);
	void ClearSelectedNets();
	bool SetNetColorWithUndo(const std::string &original, uint32_t color, const std::string &displayName = {});
	bool SetNetColorsWithUndo(const std::vector<std::pair<std::string, uint32_t>> &changes, const std::string &label);
	bool ClearNetColorsWithUndo(const std::vector<std::string> &netOriginals);
	void OpenNetColorDialog(const std::vector<std::string> &netOriginals, const std::string &title = {});
	void OpenAutoColorNetsDialog(const std::vector<std::string> &netOriginals,
	                             const std::shared_ptr<Component> &componentScope = nullptr);
	void ResetNetColorDialog();
	void NetColorDialog();
	void OpenNetRename(const Net &net, const std::string &name);
	bool NetRenameWouldMerge(const std::string &original, const std::string &name);
	bool RenameNetWithUndo(const std::string &original, const std::string &name);
	void RefreshNetSearch();
	void DoRenameComponent(const std::string &original, const std::string &alias);
	bool DoSetComponentICDetails(const std::string &original, const BoardState::ICDetails &details);
	bool ChangeComponentICDetails(const std::string &original, const BoardState::ICDetails &details);
	bool ChangeComponentSource(const std::shared_ptr<Component> &component, const BoardState::ComponentSource &source);
	bool DoMergeSingleTerminalComponents(const std::string &survivor, const std::string &absorbed, bool merge,
	                                     BoardState::ComponentOffset pose = {});
	bool SplitTestPad(Component &component, const Pin *preferredPin);
	std::shared_ptr<Component> MakeDetachedTestPad(const Component &source, const BoardState::TestPadSplit &split);
	void ApplyTestPadSplit(const std::shared_ptr<Component> &source, const std::shared_ptr<Component> &detached,
	                       const std::shared_ptr<Pin> &pin, const BoardState::TestPadSplit &split);
	void RefreshComponentSearch();
	void DoSetComponentType(const std::string &original, EComponentType type);
	void ApplyStickyType(std::shared_ptr<Component> comp);
	void DoRenamePin(const std::string &comp_original, const std::string &pin_original, const std::string &alias);
	void DoSetPinFunction(const std::string &comp_original, const std::string &pin_original, const std::string &function);
	void SetActiveBoardRevision(const std::string &revision);
	void RefreshRevisionPinNets();
	void RestoreBoardPinNet(const std::shared_ptr<Pin> &pin);
	void AssignPinNet(const std::shared_ptr<Pin> &pin, const std::string &net);
	std::string NetOriginalNameForInput(const std::string &name) const;
	bool ChangeRevisionPinNet(const std::string &pinKey, const std::string &net);
	void DoSetPinNet(const std::string &comp_original, const std::string &pin_original, const std::string &net_original_name);
	// Looks up a net by original_name among m_board->Nets(), creating (and appending) one on
	// the fly if it doesn't exist yet -- used both for live pin/net assignment and for
	// reattaching pins on reload to nets that only ever existed as such an on-the-fly creation
	// (e.g. "NC" or another name typed in that isn't part of the board file's netlist).
	std::shared_ptr<Net> FindOrCreateNetByOriginalName(const std::string &net_original_name);
	// Captures the pin's current net (before it's changed) and records an undo/redo
	// pair for it. Must be called BEFORE DoSetPinNet() runs.
	void PushPinNetUndo(const std::string &comp_original, const std::string &pin_original, const std::string &new_net_original);
	static BoardState::PadIdentity PadIdentityFor(const Pin &pin, const Component &owner);
	bool ChangePadConnection(BoardState::PadConnection connection, bool enabled);
	bool ResolvePadConnection(BoardState::PadConnection connection, std::string name, std::string &error);
	static bool CanQuickResolve(const Pin &pin);
	void QuickResolvePadConnections(const std::shared_ptr<Pin> &pin);
	void FinishPadConnection(const std::shared_ptr<Pin> &target);
	void RenderPadConnectionControls(ContextMenuState &context);
	bool TransformComponentWithUndo(const std::shared_ptr<Component> &comp, float dx, float dy,
	                                float angle, const std::string &label);
	void PushComponentTransformUndo(const std::shared_ptr<Component> &comp, float dx, float dy,
	                                float angle, const std::string &label);
	bool DoTransformComponent(const std::shared_ptr<Component> &comp, float dx, float dy, float angle);
	bool SaveComponentTransform(const Component &comp, float dx, float dy, float angle, ImVec2 pivot, ImVec2 resizeShift);
	void DragComponentBy(ImVec2 delta);
	void ClearComponentMoveSnapState();
	void PrepareComponentPadSnaps();
	bool SnapComponentPadsForAxis(ImVec2 &target, int axis, float distance, float maxPadGap,
	                              ImVec2 &guideFrom, ImVec2 &guideTo);
	void CommitComponentMove();
	// includePins=false moves/rotates only the outline/centerpoint, leaving comp->pins
	// untouched -- needed when a component's pins already hold final absolute positions
	// (e.g. Fine-Tune overrides restored from BoardState) and must not be shifted again
	// on top of the saved offset.
	void MoveComponentBy(std::shared_ptr<Component> comp, float dx, float dy, bool includePins = true);
	void OrientComponent(const std::shared_ptr<Component> &comp, float angle, bool mirrored, bool includePins = true);
	// Converts a screen-space clockwise rotation (degrees) into the board-space angle
	// expected by OrientComponent (Y-up board space, X-mirrored on the bottom side).
	float ScreenClockwiseToBoardAngle(float cwDegrees) const {
		return m_current_side ? cwDegrees : -cwDegrees;
	}
	void RestoreComponentTransform(const std::shared_ptr<Component> &comp, const BoardState::ComponentOffset &offset, bool includePins);
	bool FlipComponentWithUndo(const std::shared_ptr<Component> &comp, bool leftRight);
	bool ResizeComponentTo(const std::shared_ptr<Component> &comp, float target_w, float target_h, bool resizePins = true);
	bool DoResizeComponents(const std::vector<std::shared_ptr<Component>> &components, float width, float height,
	                        const std::string &package, const std::string &label, bool preservePins = false);
	void ApplyRenames(void);
	// Snapshots the current pan/zoom and selection into m_boardState -- call before the
	// current board is torn down (a new file loading, or the app quitting).
	void SaveViewState();
	// Applies m_boardState.viewState/selectedComponents/selectedPin to the just-(re)loaded
	// board -- call after ApplyRenames() and CenterView() so it overrides the default view.
	void RestoreViewState();

	// Undo/redo: each action stores closures that replay the same mutation
	// functions used for normal edits (rather than a distinct Command class
	// per action type). Triggered via the Undo/Redo toolbar buttons or keybindings.
	struct UndoAction {
		std::string label;
		std::function<bool()> undo;
		std::function<bool()> redo;
	};
	std::deque<UndoAction> m_undoStack;
	std::deque<UndoAction> m_redoStack;
	std::unordered_map<std::string, std::shared_ptr<Component>> m_absorbedComponents;
	struct MergedPinSnapshot {
		std::weak_ptr<Pin> pin;
		Point position;
		float diameter = 0.f;
	};
	std::unordered_map<std::string, std::vector<MergedPinSnapshot>> m_mergedPinSnapshots;
	bool m_undoRedoInProgress = false;
	std::string m_undoRedoError;
	std::string m_undoRedoStatus;
	double m_undoRedoStatusUntil = 0.0;
	static constexpr size_t kUndoStackCap = 100;
	void PushUndo(const std::string &label, std::function<void()> undo, std::function<void()> redo);
	void PushCheckedUndo(const std::string &label, std::function<bool()> undo, std::function<bool()> redo);
	void Undo();
	void Redo();

	bool m_componentMoveActive = false;
	bool m_packageResizeCancelled = false;
	std::shared_ptr<Component> m_componentMoving;
	ImVec2 m_componentMoveAccum{0.f, 0.f};
	ImVec2 m_componentMoveUnsnappedCenter{0.f, 0.f};
	float m_componentMoveRotation = 0.f;
	int m_componentMoveAxis = 0; // 0 = free, 1 = board X, 2 = board Y
	std::array<std::vector<ImVec2>, 2> m_componentPadTargets;
	struct ComponentMoveSpacingGuide {
		int axis = 0; // 0 = board X, 1 = board Y
		std::shared_ptr<Component> first;
		std::shared_ptr<Component> second;
	};
	struct ComponentMovePadGuide {
		ImVec2 from{0.f, 0.f};
		ImVec2 to{0.f, 0.f};
	};
	std::vector<ComponentSnap::AlignmentGuide> m_componentMoveGuides;
	std::vector<ComponentMoveSpacingGuide> m_componentMoveSpacingGuides;
	std::vector<ComponentMovePadGuide> m_componentMovePadGuides;

	bool m_padMoveActive = false;
	std::shared_ptr<Pin> m_padMoving;
	std::shared_ptr<Component> m_padMoveComp;
	bool m_showRenameDialog        = false;
	std::string m_renameType; // "net", "pin", or "pinfunction"
	std::string m_renameOriginal;
	std::string m_renamePinCompOriginal;
	char m_renameBuf[256]          = {};
	bool m_showVoltageDialog          = false;
	std::string m_voltageDialogNetOriginal;
	std::string m_voltageDialogNetDisplay;
	char m_voltageExpectedBuf[64]     = {};
	char m_voltageActualBuf[64]       = {};

	// Sticky set-type mode: -1 = off, else index into kStickyTypes[]
	int m_stickyTypeIdx = -1;
	bool m_stickyAlignPins = false;
	bool m_stickyDeletePin = false;
	bool m_stickyQuickResolve = false;
	bool m_stickySetNet = false;
	bool m_showStickyNetDialog = false;
	char m_stickyNetDraft[256] = {};
	std::string m_stickyNetOriginal;
	void StickyNetDialog();
	bool HasActiveBoardMode() const;
	void ClearStickyModes();
	void ResetBoardSessionState();
	std::shared_ptr<Pin> m_padConnectionStart;
	// Rectangular drag-select for sticky component edits (screen-space coords)
	bool m_stickyBoxSelecting = false;
	ImVec2 m_stickyBoxStart{};
	ImVec2 m_stickyBoxCurrent{};

	struct AddComponentState;
	std::shared_ptr<AddComponentState> m_addComponent;
	bool IsPlacingComponent() const;
	void StartAddComponent();
	void ResetAddComponentDialog();
	void ClearAddComponentRevision(const std::string &revision);
	void AddComponentDialog();
	void ComponentPlacementControls();
	void CancelComponentPlacement();
	bool HandleComponentPlacementInput();
	void DrawComponentPlacement();
	void PlaceComponent(const ImVec2 &center);
	bool ComponentNameInUse(const std::string &name) const;
	std::string NextComponentRefdes(const std::string &prefix) const;

	struct ReferenceShapeState;
	std::shared_ptr<ReferenceShapeState> m_referenceShape;
	bool IsPlacingReferenceShape() const;
	void OpenReferenceShapeWindow();
	void ResetReferenceShapes();
	void ReferenceShapeControls();
	bool HandleReferenceShapeInput();
	void DrawReferenceShapes();
	bool m_showRevisionDialog = false;
	char m_revisionNameBuf[128] = {};
	std::string m_revisionSelected;
	std::string m_contextRevision;
	void RevisionDialog();
	bool ComponentIsEmpty(const std::string &original) const;
	bool ChangeComponentState(const Component &component, const std::string &revision, int state);
	bool ChangeComponentVisibility(const Component &component, ComponentVisibilityAction action);
	void RenderComponentStateControls(const Component &component);
	bool ComponentIsPresentInActiveRevision(const Component *component) const;
	std::shared_ptr<Component> MakeUserComponent(const BoardState::UserComponent &uc);
	std::shared_ptr<Pin> MakeUserComponentPin(const std::shared_ptr<Component> &comp, const BoardState::UserComponentPin &pad);
	std::pair<std::shared_ptr<Component>, std::vector<std::shared_ptr<Pin>>>
	    MakeBGAComponent(const BoardState::UserBGA &bga);
	// Duplicates any component (board-file or user-added) into a new rectangular
	// user-component placed beside it, with unconnected pins.
	std::shared_ptr<Component> DuplicateComponent(Component *src);
	struct DuplicatePinTransferOptions {
		bool copyPinMetadata = false;
		// Maps source net original_name -> target net original_name (empty = leave unconnected).
		std::unordered_map<std::string, std::string> netOverrides;
	};
	std::shared_ptr<Component> DuplicateComponentWithOptions(Component *src, const DuplicatePinTransferOptions &options);
	void SelectDuplicatedComponent(const std::shared_ptr<Component> &newComp);
	struct DuplicatePinsDialogState;
	std::shared_ptr<DuplicatePinsDialogState> m_duplicatePinsDialog;
	void StartDuplicateComponentWithPins(const std::shared_ptr<Component> &src);
	void ResetDuplicatePinsDialog();
	void DuplicatePinsDialog();
	void InsertFootprint(const std::shared_ptr<Component> &component);
	void RemovePinFromNet(const std::shared_ptr<Pin> &pin);
	bool DeleteComponent(const std::shared_ptr<Component> &component);
	bool DeletePin(std::shared_ptr<Pin> pin);
	void RemoveFootprint(const std::shared_ptr<Component> &component);

	bool m_showCxnExportDialog = false;
	std::shared_ptr<Component> m_cxnExportRoot = nullptr;
	Net *m_cxnExportFocusNet = nullptr;
	std::string m_cxnExportJSON;
	int m_cxnExportDepth = 1;
	void CxnExportDialog(void);
	std::string BuildCxnJSON(std::shared_ptr<Component> root, Net *focusNet = nullptr, int depth = 1);
	std::string m_boardExportPath;
	std::string m_boardExportStatus;
	bool m_boardExportConfirmOverwrite = false;
	void BoardExportDialog();
	void SaveBoardJSON();
	void WriteBoardJSON(std::ostream &out);
	std::string BuildSubgraphJSON(const std::shared_ptr<Component> &root);

	// Fine-tune editor for user-added components (pin drag/align/respace/snap)
	struct FineTuneState;
	std::shared_ptr<FineTuneState> m_fineTune;
	void OpenFineTuneDialog(const std::string &compOriginal);
	void ResetFineTuneDialog();
	void FineTuneDialog(void);
	int AnnotationIsHovered(void);
	bool m_annotationnew_retain   = false;
	bool m_annotationedit_retain  = false;
	int m_annotation_last_hovered = 0;
	int m_annotation_clicked_id   = -1;
	int m_annotationDragging      = -1;
	int m_hoverframes             = 0;
	ImVec2 m_previous_mouse_pos;

	/* Info/Side Pane */
	void ShowInfoPane(void);
	void ShowComponentInfo();
	void ShowComponentDetails(const std::shared_ptr<Component> &part);
	void ShowComponentPins(const std::shared_ptr<Component> &part);
	void ShowKiCadExportControl(const Component &part);
	void ShowBOMPane();
	void ShowBOMControls(const std::shared_ptr<Component> &part);
	bool ApplyBOMPart(const Component &part, const BoardState::BOMPart &definition);
	struct ComponentInfoEditor {
		std::weak_ptr<Component> component;
		ComponentTextEditor manufacturer, partNumber, name, topMark, value;
		std::vector<std::string> manufacturerNames;
		size_t sourceVersion = 0, bomCount = 0;
		ComponentPropertyEditors properties;
		const char *subgraphExportStatus = nullptr;
		std::string bomStatus;
		std::shared_ptr<KiCadExportDialog> kicad;
	};
	ComponentInfoEditor m_componentInfo;
	void ShowSidebar();
	std::unique_ptr<PartList> m_partList;
	std::unique_ptr<NetList> m_netList;
	size_t m_partListVersion = 0;
	size_t m_netListVersion = 0;
	struct ComponentSizeBucket {
		std::string label;
		float width, height;
		bool standard;
		SharedVector<Component> components;
	};
	std::vector<ComponentSizeBucket> m_sizeBuckets;
	std::vector<QuickResizeButton> m_sizeBucketPresets;
	bool m_sizeBucketsDirty = true;
	void RebuildSizeBuckets();
	void ShowComponentsBySize();
	void ShowIssues();
	void FocusSidebarComponent(const std::shared_ptr<Component> &part);
	void DaughterboardOutlineMenu();
	void HandleDaughterboardOutlineInput();
	void DrawDaughterboardOutlines(ImDrawList *draw);
	void ShowDaughterboardDrawingControls();
	void CancelDaughterboardOutline();
	void FinishDaughterboardOutline();
	float DaughterboardOutlineX(float x) const;
	bool m_drawingDaughterboardOutline = false;
	bool m_transformingDaughterboardOutline = false;
	int64_t m_editingDaughterboardOutline = 0;
	int m_outlineDragHandle = 0;
	ImVec2 m_outlineDragStart;
	BoardState::DaughterboardOutline m_outlineDragVertices;
	void HandleDaughterboardTransform();
	std::pair<ImVec2, ImVec2> DaughterboardTransformHandles(const BoardState::DaughterboardOutline &vertices) const;
	ImVec2 DaughterboardMouseCoord(ImVec2 mouse);
	BoardState::DaughterboardOutline m_daughterboardOutlineDraft;
	int64_t m_hoveredDaughterboardOutline = 0;
	float m_daughterboardMirrorOffset = 0.f;
	bool m_daughterboardMirrored = false;
	enum class SidebarView { Parts, Nets, ComponentsBySize, Issues };
	SidebarView m_sidebarView = SidebarView::Parts;
	float m_sidebar_width = 0.f;
	void UpdateBoardSurface(const ImVec2 &displaySize);
	ImVec2 BoardViewportCenter() const;

	bool HighlightedPinIsHovered(void);
	std::shared_ptr<Pin> m_pinHighlightedHovered    = nullptr;
	std::shared_ptr<Pin> currentlyHoveredPin        = nullptr;
	std::shared_ptr<Component> currentlyHoveredPart = nullptr;

	std::shared_ptr<Pin> m_pinSelected = nullptr;
	//	vector<Net *> m_netHiglighted;
	SharedVector<Pin> m_pinHighlighted;
	SharedVector<Component> m_partHighlighted;
	std::unique_ptr<ImDrawList> m_cachedDrawList;
	float m_cachedFontSize = 0.f;
	int m_active_search_column = 0;
	char m_search[3][128];
	char m_netFilter[128];
	std::string m_lastFileOpenName;
	float m_dx; // display top-right coordinate?
	float m_dy;
	float m_mx; // board MID POINTS
	float m_my;
	float m_scale       = 1.0f;
	float m_scale_floor = 1.0f; // scale which displays the entire board
	ImVec4 m_lastBoardRect{};
	int m_rotation; // set to 0 for original orientation [0-4]
	int m_current_side;
	float m_boardWidth = 0.f; // board size in mils
	float m_boardHeight = 0.f;
	float m_menu_height;
	float m_status_height;
	ImVec2 m_board_surface;
	ImVec2 m_info_surface;
	int m_dragging_token = 0; // 1 = board window, 2 = side pane

	ColorScheme m_colors;

	// TODO: save settings to disk
	// pinDiameter: diameter for all pins.  Unit scale: 1 = 0.025mm, boards are
	// done in "thou" (1/1000" = 0.0254mm)
	int m_pinDiameter     = 20;
	bool m_flipVertically = true;

	// Annotation layer specific
	bool m_annotationsVisible = true;

	// Do a hacky thing (memcpy the window draw list) to save us from rerendering
	// the board
	// The app will crash or break if this flag is not set when it should be.
	bool m_needsRedraw = true;
	bool m_draggingLastFrame;
	// Set while the middle mouse button is being dragged to pan (sticky edit modes
	// only) so the middle-click-release flip doesn't also fire at the end of the drag.
	bool m_middleDraggingLastFrame = false;
	bool m_showContextMenu = false;
	//	bool m_showNetfilterSearch;
	bool m_showSearch;
	bool m_searchComponents = true;
	bool m_searchNets       = true;
	bool m_showPreferences;
	bool m_showColorPreferences;
	bool m_firstFrame = true;
	bool m_lastFileOpenWasInvalid;
	bool m_validBoard = false;
	bool m_wantsQuit;

	bool m_closeBoardPopups = false;
	std::string m_failedFileOpenName;
	std::string m_error_msg;

	~BoardView();

	void ShowNetList();
	void ShowPartList();

	void Update();
	void HandleInput();
	std::shared_ptr<Pin> FindPinAt(const ImVec2 &pos);
	void RenderOverlay();
	void DrawPartTooltips(ImDrawList *draw);
	void DrawPinTooltips(ImDrawList *draw);
	void DrawAnnotations(ImDrawList *draw);
	void DrawOutline(ImDrawList *draw);
	void DrawOutlinePoints(ImDrawList *draw);
	void DrawOutlineSegments(ImDrawList *draw);
	void DrawPins(ImDrawList *draw);
	void DrawParts(ImDrawList *draw);
	void DrawBoard();
	void DrawNetWeb(ImDrawList *draw);
	void DrawPadConnections(ImDrawList *draw);
	void DrawPadConnectionPreview(ImDrawList *draw);
	void InitializeBoardView();
	std::vector<Point> m_originalOutlinePoints;
	std::vector<std::pair<Point, Point>> m_originalOutlineSegments;
	BoardState::BoardOutlineBounds m_originalOutlineBounds;
	struct BoardResizeState;
	std::shared_ptr<BoardResizeState> m_boardResize;
	void CaptureOriginalBoardOutline();
	void ApplyBoardOutlineBounds(bool preserveCamera);
	bool DoResizeBoard(const BoardState::BoardOutlineBounds &bounds, const std::string &label);
	void OpenResizeBoardDialog();
	void ResetResizeBoardDialog();
	void ResizeBoardDialog();
	void DrawBoardResizePreview(ImDrawList *draw);
	int LoadFile(const filesystem::path &filepath);
	std::string CreateBoard(filesystem::path filepath, int width, int height);
	void OpenNewBoardDialog();
	void NewBoardDialog();
	std::string m_newBoardPath;
	std::string m_newBoardError;
	int m_newBoardWidth = 2000;
	int m_newBoardHeight = 1500;
	ImVec2 CoordToScreen(float x, float y, float w = 1.0f);
	ImVec2 ScreenToCoord(float x, float y, float w = 1.0f);
	// void Move(float x, float y);
	void Rotate(int count);
	void DrawSelectedPins(ImDrawList *draw);
	void ResetSearch();
	void ClearAllHighlights(void);

	// Sets the center of the screen to (x,y) in board space
	void SetTarget(float x, float y);

	// Returns true if the part is shown on the currently displayed side of the
	// board.
	bool BoardElementIsVisible(const std::shared_ptr<Component> &comp) const;
	bool BoardElementIsVisible(const std::shared_ptr<Pin> &pin) const;
	bool BoardElementIsVisible(const std::shared_ptr<BoardElement> &be) const;
	bool IsVisibleScreen(float x, float y, float radius);
	// Returns true if the circle described by screen coordinates x, y, and radius
	// is visible in the
	// ImGuiIO screen rect.
	// bool IsVisibleScreen(float x, float y, float radius = 0.0f);

	bool PartIsHighlighted(const std::shared_ptr<Component> &component) const;
	void FindNet(const char *net);
	void FindNetNoClear(const char *name);
	void FindComponent(const char *name);
	void FindComponentNoClear(const char *name);
	void SearchComponent(void);
	void SearchNetNoClear(const char *net);
	void SearchCompound(const char *item);
	void SearchCompoundNoClear(const char *item);

	void SetLastFileOpenName(const std::string &name);
	void FlipBoard(int mode = 0);
	void HandlePDFBridgeSelection();
};
