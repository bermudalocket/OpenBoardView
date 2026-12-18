#include "LengthInputs.h"
#include "platform.h" // Should be kept first
#include "BoardView.h"
#include "Board.h"
#include "BRDBoard.h"
#include "BoardState.h"
#include "FileFormats/ADFile.h"
#include "FileFormats/ASCFile.h"
#include "FileFormats/BDVFile.h"
#include "FileFormats/BRD2File.h"
#include "FileFormats/BRDAllegroFile.h"
#include "FileFormats/BRDFile.h"
#include "FileFormats/BVRFile.h"
#include "FileFormats/BVR3File.h"
#include "FileFormats/CADFile.h"
#include "FileFormats/CAEFile.h"
#include "FileFormats/CSTFile.h"
#include "FileFormats/FZFile.h"
#include "FileFormats/GenCADFile.h"
#include "FileFormats/XZZPCBFile.h"
#include "GUI/BackgroundImage.h"
#include "GUI/DPI.h"
#include "PDFBridge/PDFFile.h"
#include "imgui/misc/cpp/imgui_stdlib.h"
#include "utils.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <memory>

#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

namespace {
void EnsureBoardOutline(BRDFileBase &file) {
	if (file.outline_segments.size() >= 3 || file.format.size() >= 3) return;
	int minX = 0, minY = 0, maxX = 0, maxY = 0;
	if (!file.pins.empty()) {
		const auto first = file.pins.front().pos;
		minX = maxX = first.x;
		minY = maxY = first.y;
	}
	for (const auto &pin : file.pins) {
		minX = std::min(minX, pin.pos.x);
		minY = std::min(minY, pin.pos.y);
		maxX = std::max(maxX, pin.pos.x);
		maxY = std::max(maxY, pin.pos.y);
	}
	const int margin = 200;
	file.format.push_back({minX - margin, minY - margin});
	file.format.push_back({maxX + margin, minY - margin});
	file.format.push_back({maxX + margin, maxY + margin});
	file.format.push_back({minX - margin, maxY + margin});
	file.format.push_back({minX - margin, minY - margin});
}
}

std::string BoardView::CreateBoard(filesystem::path filepath, int width, int height) {
	if (filepath.empty() || filepath.filename().empty() || filepath.filename() == "." || filepath.filename() == "..")
		return "Enter a board file path.";
	const int maxDimension = 1000000;
	if (width < 1 || height < 1 || width > maxDimension || height > maxDimension)
		return "Width and height must each be between 0.0254 and 25,400 mm.";
	if (!check_fileext(filepath, ".bvr")) filepath += ".bvr";
	std::error_code error;
	filepath = filesystem::absolute(filepath, error);
	if (error) return "Could not resolve the board file path. " + error.message();

	auto configPath = filepath;
	configPath.replace_extension("conf");
	const auto databasePath = filesystem::u8path(BoardState::DatabaseFilename(filepath.u8string()));
	for (const auto &companion : {databasePath, configPath}) {
		const auto status = filesystem::symlink_status(companion, error);
		if (error && error != std::errc::no_such_file_or_directory)
			return "Could not check the destination. " + error.message();
		if (filesystem::exists(status))
			return "A companion file already exists: " + companion.u8string();
	}

	const auto w = std::to_string(width);
	const auto h = std::to_string(height);
	const auto outline = "BVRAW_FORMAT_3\nOUTLINE_POINTS 0 0 " + w + " 0 " + w + " " + h + " 0 " + h + " 0 0\n";

	// Exclusive creation also protects existing files when the path is shared.
#ifdef _WIN32
	const int fd = _wopen(filepath.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
	const int fd = open(filepath.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
#endif
	if (fd < 0) {
		if (errno == EEXIST) return "A file already exists at this path.";
		return "Could not create the board file. " + std::string(std::strerror(errno));
	}

#ifdef _WIN32
	const bool wroteOutline = _write(fd, outline.data(), static_cast<unsigned int>(outline.size())) ==
	                          static_cast<int>(outline.size());
	const bool closedFile = _close(fd) == 0;
#else
	const bool wroteOutline = write(fd, outline.data(), outline.size()) == static_cast<ssize_t>(outline.size());
	const bool closedFile = close(fd) == 0;
#endif
	std::string message;
	if (!wroteOutline || !closedFile) {
		message = "Could not write the board outline.";
	} else {
		if (LoadFile(filepath) == 0) return {};
		message = m_error_msg;
		m_lastFileOpenWasInvalid = false;
	}
	filesystem::remove(filepath, error);
	if (error) message += " Could not remove the incomplete board file. " + error.message();
	return message;
}

void BoardView::OpenNewBoardDialog() {
	std::error_code error;
	const auto folder = m_validBoard
	    ? filesystem::u8path(m_lastFileOpenName).parent_path() : filesystem::current_path(error);
	m_newBoardPath = (folder / "New Board.bvr").u8string();
	m_newBoardError.clear();
	ImGui::OpenPopup("New Board");
}

void BoardView::NewBoardDialog() {
	if (!ImGui::BeginPopupModal("New Board", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) return;
	ImGui::SetNextItemWidth(DPI(420));
	if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
	ImGui::InputText("File path", &m_newBoardPath, ImGuiInputTextFlags_AutoSelectAll);
	ImGui::SetNextItemWidth(DPI(120));
	float widthMm = m_newBoardWidth * LengthInputs::MmPerMil;
	if (ImGui::InputFloat("Width (mm)", &widthMm, 0.f, 0.f, "%.3f") && widthMm >= 0.f && widthMm <= 25400.f)
		m_newBoardWidth = static_cast<int>(widthMm / LengthInputs::MmPerMil + 0.5f);
	ImGui::SetNextItemWidth(DPI(120));
	float heightMm = m_newBoardHeight * LengthInputs::MmPerMil;
	if (ImGui::InputFloat("Height (mm)", &heightMm, 0.f, 0.f, "%.3f") && heightMm >= 0.f && heightMm <= 25400.f)
		m_newBoardHeight = static_cast<int>(heightMm / LengthInputs::MmPerMil + 0.5f);
	if (!m_newBoardError.empty()) {
		ImGui::PushTextWrapPos(DPI(420));
		ImGui::TextUnformatted(m_newBoardError.c_str());
		ImGui::PopTextWrapPos();
	}
	if (ImGui::Button("Create")) {
		m_newBoardError = CreateBoard(filesystem::u8path(m_newBoardPath), m_newBoardWidth, m_newBoardHeight);
		if (m_newBoardError.empty()) ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel") || keybindings.isPressed("CloseDialog")) ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}

int BoardView::LoadFile(const filesystem::path &filepath) {
	if (filepath.empty()) return 1;
	auto fail = [&](const std::string &message) {
		m_failedFileOpenName = filepath.u8string();
		m_error_msg = message;
		m_lastFileOpenWasInvalid = true;
		return 1;
	};

	std::string readError;
	auto buffer = file_as_buffer(filepath, readError);
	if (buffer.empty()) return fail(readError.empty() ? "The file is empty." : readError);
	std::unique_ptr<BRDFileBase> file;
	if (check_fileext(filepath, ".fz")) { // Since it is encrypted we cannot use the below logic. Trust the ext.
		auto fzfile = std::make_unique<FZFile>();
		fzfile->parse(buffer, config.FZKey);
		file = std::move(fzfile);
	} else if (check_fileext(filepath, ".cae")) { // Since it is encrypted we cannot use the below logic. Trust the ext.
		auto caefile = std::make_unique<CAEFile>();
		caefile->parse(buffer, config.CAEKey);
		file = std::move(caefile);
	} else if (check_fileext(filepath, ".bom") || check_fileext(filepath, ".asc"))
		file.reset(new ASCFile(buffer, filepath));
	else if (GenCADFile::verifyFormat(buffer))
		file.reset(new GenCADFile(buffer));
	else if (ADFile::verifyFormat(buffer))
		file.reset(new ADFile(buffer));
	else if (CADFile::verifyFormat(buffer))
		file.reset(new CADFile(buffer));
	else if (check_fileext(filepath, ".cst"))
		file.reset(new CSTFile(buffer));
	else if (BRDFile::verifyFormat(buffer))
		file.reset(new BRDFile(buffer));
	else if (BRD2File::verifyFormat(buffer))
		file.reset(new BRD2File(buffer));
	else if (BDVFile::verifyFormat(buffer))
		file.reset(new BDVFile(buffer));
	else if (BVRFile::verifyFormat(buffer))
		file.reset(new BVRFile(buffer));
	else if (BVR3File::verifyFormat(buffer))
		file.reset(new BVR3File(buffer));
	else if (BRDAllegroFile::verifyFormat(buffer))
		file.reset(new BRDAllegroFile(buffer));
	else if (XZZPCBFile::verifyFormat(buffer))
		file.reset(new XZZPCBFile(buffer, config.XZZPCBKey));
	else
		return fail("Unrecognized file format.");
	if (!file || !file->valid) return fail(file && !file->error_msg.empty() ? file->error_msg : "Could not read the board.");

	if (std::any_of(file->pins.begin(), file->pins.end(), [&](const BRDPin &pin) {
		return pin.part == 0 || pin.part > file->parts.size();
	})) return fail("The board contains a pin with an invalid component reference.");

	EnsureBoardOutline(*file);
	std::unique_ptr<Board> board(new BRDBoard(file.get()));
	SaveViewState();
	BoardState state;
	state.SetFilename(filepath.u8string());
	if (!state.Load()) {
		state.Close();
		return fail("Could not load saved board state.");
	}

	CancelComponentPlacement();
	m_placingReferenceShape = false;
	m_referenceShapePressed = false;
	m_referenceMoveId = 0;
	m_referenceShapeWindow = false;
	CancelDaughterboardOutline();
	m_hoveredDaughterboardOutline = 0;
	m_daughterboardMirrorOffset = 0.f;
	m_daughterboardMirrored = false;
	m_openAddComponentDialog = false;
	m_closeAddComponentDialog = true;
	m_showSearch = false;
	m_showContextMenu = false;
	m_contextMenu = {};
	m_showRenameDialog = false;
	m_showVoltageDialog = false;
	m_showCxnExportDialog = false;
	m_cxnExportRoot.reset();
	m_cxnExportFocusNet = nullptr;
	m_showFineTuneDialog = false;
	m_fineTuneCompOriginal.clear();
	m_fineTuneSelectedPins.clear();
	m_fineTuneDraggingPin.clear();
	m_showRevisionDialog = false;
	m_closeBoardPopups = true;
	m_annotationDragging = -1;
	m_annotation_clicked_id = -1;
	m_componentMoveActive = false;
	m_packageResizeCancelled = false;
	m_componentMoving.reset();
	m_componentMoveSnapTarget.reset();
	m_componentPadSnapped = false;
	for (auto &targets : m_componentPadTargets) targets.clear();
	m_componentMoveNeighbors.clear();
	m_componentMoveEdgeSnaps.clear();
	m_componentMoveSpacingCandidates.clear();
	m_componentMoveSpacingFirst.reset();
	m_componentMoveSpacingSecond.reset();
	m_padMoveActive = false;
	m_padMoving.reset();
	m_padMoveComp.reset();
	m_dragging_token = 0;
	m_draggingLastFrame = false;
	m_middleDraggingLastFrame = false;
	m_stickyTypeIdx = -1;
	m_stickyAlignPins = false;
	m_stickyDeletePin = false;
	m_stickyQuickResolve = false;
	m_stickySetNet = false;
	m_showStickyNetDialog = false;
	m_stickyNetDraft[0] = 0;
	m_stickyNetOriginal.clear();
	m_padConnectionStart.reset();
	m_stickyBoxSelecting = false;
	m_undoStack.clear();
	m_redoStack.clear();
	m_absorbedComponents.clear();
	m_undoRedoError.clear();
	m_componentInfo = {};
	m_quickEditName.clear();
	m_quickEditValueRevision.clear();
	m_quickEditValue.clear();
	m_quickEditValueSaveFailed = false;
	m_quickEditProperties = {};
	m_quickEditICDetails = {};
	m_quickEditICDetailsSaveFailed = false;
	m_quickEditAlignPinsFailed = false;
	m_quickEditResizeFailed = false;
	m_componentsWithGeometryIssues.clear();
	m_componentRepairTarget.reset();
	m_openComponentRepair = false;
	m_pinSelected.reset();
	m_pinHighlighted.clear();
	m_partHighlighted.clear();
	m_pinHighlightedHovered.reset();
	currentlyHoveredPin.reset();
	currentlyHoveredPart.reset();
	ResetSearch();
	if (m_partList) m_partList->ClearRows();
	if (m_netList) m_netList->ClearRows();
	m_sizeBuckets.clear();
	m_sizeBucketsDirty = true;

	m_annotations.Close();
	m_annotations.annotations.clear();
	m_boardState.Close();
	std::swap(m_boardState, state);
	m_board = std::move(board);
	m_file = std::move(file);
	boardSettings.loadFromConfig({});
	m_boardExportPath.clear();
	m_boardExportStatus.clear();
	m_boardExportConfirmOverwrite = false;
	pdfBridge.CloseDocument();

	SetLastFileOpenName(filepath.u8string());
	InitializeBoardView();
	fhistory.Prepend_save(filepath.string());
	history_file_has_changed = 1;
	boardMinMaxDone = false;
	m_rotation = 0;
	m_current_side = 0;
	EPCCheck();

	m_annotations.Bind(&m_boardState);
	m_annotations.Load();
	for (auto &net : m_board->Nets())
		if (net->original_name.empty()) net->original_name = net->name;
	for (auto &comp : m_board->Components()) {
		if (comp->original_name.empty()) comp->original_name = comp->name;
		if (m_boardState.IsReadOnly()) continue;
		auto size = m_boardState.componentSizes.find(comp->original_name);
		if (comp->pins.size() == 3 && size != m_boardState.componentSizes.end() &&
		    !size->second.outlineOnly && size->second.w == 70.f && size->second.h == 60.f &&
		    m_boardState.componentPackages.find(comp->original_name) == m_boardState.componentPackages.end())
			m_boardState.SetComponentPackage(comp->original_name, "SOT-23-3");
	}
	ApplyRenames();

	auto configPath = filepath;
	configPath.replace_extension("conf");
	boardSettings.loadFromConfig(configPath);
	backgroundImage.loadFromConfig(configPath);
	pdfFile.loadFromConfig(configPath);
	pdfBridge.OpenDocument(pdfFile);

	CenterView();
	RestoreViewState();
	m_lastFileOpenWasInvalid = false;
	m_validBoard = true;
	m_error_msg.clear();
	return 0;
}
