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
#include "PDFBridge/PDFFile.h"
#include "utils.h"

#include <vector>

int BoardView::LoadFile(const filesystem::path &filepath) {
	if (!filepath.empty() && m_file) SaveViewState();
	CancelComponentPlacement();
	m_openAddComponentDialog = false;
	m_closeAddComponentDialog = true;
	m_undoRedoError.clear();
	m_lastFileOpenWasInvalid = true;
	m_validBoard             = false;
	m_componentsWithGeometryIssues.clear();
	m_componentRepairTarget.reset();
	m_openComponentRepair = false;
	if (!filepath.empty()) {
		// clean up the previous file.
		if (m_file && m_board) {
			m_pinHighlighted.clear();
			m_partHighlighted.clear();
			m_annotations.Close();
			m_boardState.Close();
			m_board->Nets().clear();
			m_board->Pins().clear();
			m_board->Components().clear();
			m_board->OutlinePoints().clear();
			m_board->OutlineSegments().clear();
			//	delete m_file;
			// delete m_board;
		}
		m_annotations.annotations.clear();
		m_boardState = BoardState{};
		boardSettings.loadFromConfig({});
		m_boardExportPath.clear();
		m_boardExportStatus.clear();
		m_boardExportConfirmOverwrite = false;
		delete m_file;
		m_file = nullptr;
		m_validBoard = false;
		m_error_msg.clear();
		pdfBridge.CloseDocument();

		SetLastFileOpenName(filepath.u8string());
		std::vector<char> buffer = file_as_buffer(filepath, m_error_msg);
		if (!buffer.empty()) {
			if (check_fileext(filepath, ".fz")) { // Since it is encrypted we cannot use the below logic. Trust the ext.
				FZFile *fzfile = new FZFile();
				fzfile->parse(buffer, config.FZKey);
				m_file = fzfile;
			} else if (check_fileext(filepath, ".cae")) { // Since it is encrypted we cannot use the below logic. Trust the ext.
				CAEFile *caefile = new CAEFile();
				caefile->parse(buffer, config.CAEKey);
				m_file = caefile;
			} else if (check_fileext(filepath, ".bom") || check_fileext(filepath, ".asc"))
				m_file = new ASCFile(buffer, filepath);
			else if (GenCADFile::verifyFormat(buffer))
				m_file = new GenCADFile(buffer);
			else if (ADFile::verifyFormat(buffer))
				m_file = new ADFile(buffer);
			else if (CADFile::verifyFormat(buffer))
				m_file = new CADFile(buffer);
			else if (check_fileext(filepath, ".cst"))
				m_file = new CSTFile(buffer);
			else if (BRDFile::verifyFormat(buffer))
				m_file = new BRDFile(buffer);
			else if (BRD2File::verifyFormat(buffer))
				m_file = new BRD2File(buffer);
			else if (BDVFile::verifyFormat(buffer))
				m_file = new BDVFile(buffer);
			else if (BVRFile::verifyFormat(buffer))
				m_file = new BVRFile(buffer);
			else if (BVR3File::verifyFormat(buffer))
				m_file = new BVR3File(buffer);
			else if (BRDAllegroFile::verifyFormat(buffer))
				m_file = new BRDAllegroFile(buffer);
			else if (XZZPCBFile::verifyFormat(buffer))
				m_file = new XZZPCBFile(buffer, config.XZZPCBKey);
			else
				m_error_msg = "Unrecognized file format.";

			if (m_file && m_file->valid) {
				LoadBoard(m_file);
				fhistory.Prepend_save(filepath.string());
				history_file_has_changed = 1; // used by main to know when to update the window title
				boardMinMaxDone          = false;
				m_rotation               = 0;
				m_current_side           = 0;
				EPCCheck(); // check to see we don't have a flipped board outline

				m_annotations.SetFilename(filepath.string());
				m_annotations.Load();

				m_boardState.SetFilename(filepath.string());
				m_boardState.Load();
				for (auto &net : m_board->Nets())
					if (net->original_name.empty()) net->original_name = net->name;
				for (auto &comp : m_board->Components()) {
					if (comp->original_name.empty()) comp->original_name = comp->name;
					auto size = m_boardState.componentSizes.find(comp->original_name);
					if (comp->pins.size() == 3 && size != m_boardState.componentSizes.end() &&
					    !size->second.outlineOnly && size->second.w == 70.f && size->second.h == 60.f &&
					    m_boardState.componentPackages.find(comp->original_name) == m_boardState.componentPackages.end())
						m_boardState.SetComponentPackage(comp->original_name, "SOT-23-3");
				}
				ApplyRenames();

				auto conffilepath = filepath;
				conffilepath.replace_extension("conf");
				boardSettings.loadFromConfig(conffilepath);
				backgroundImage.loadFromConfig(conffilepath);
				pdfFile.loadFromConfig(conffilepath);

				pdfBridge.OpenDocument(pdfFile);

				CenterView();
				RestoreViewState();
				m_lastFileOpenWasInvalid = false;
				m_validBoard             = true;
				m_error_msg.clear();
			}
		}
	} else {
		return 1;
	}

	return 0;
}
